#include "kadoka/engine.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/rom/rom_benchmark.hpp"
#include "kadoka/rom/rom_engine.hpp"
#include "kadoka/rom/rom_features.hpp"
#include "kadoka/rom/rom_hud.hpp"
#include "kadoka/rom/rom_objective.hpp"
#include "kadoka/rom/rom_pure_reference.hpp"
#include "kadoka/rom/rom_selector.hpp"
#include "kadoka/rom/rom_telemetry.hpp"
#include "kadoka/specialty/objective.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::rom::analyze_candidate;
using kadoka::rom::analyze_contact;
using kadoka::rom::build_turn_context;
using kadoka::rom::RomCandidate;
using kadoka::rom::RomConfig;
using kadoka::rom::RomEngine;
using kadoka::rom::RomFeatures;
using kadoka::rom::RomObjective;
using kadoka::rom::RomTelemetryRecord;
using kadoka::rom::RomWeights;
using kadoka::rom::ThreatMode;
using kadoka::shogi::Color;
using kadoka::shogi::Move;
using kadoka::shogi::Position;

// 試験の件数（実行結果の表示に使う）
int g_checks = 0;

/*
{
  "責務": { "require": "条件が偽なら試験を失敗させる" },
  "処理": ["件数を1つ増やす", "条件が偽なら runtime_error を送出する"],
  "引数": { "condition": "確かめる条件", "message": "失敗理由" },
  "戻り値": {},
  "副作用": { "g_checks": "件数を書き換える" },
  "エラー": { "runtime_error": "条件が偽のとき" }
}
*/
void require(const bool condition, const std::string& message) {
    ++g_checks;
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": { "expect_throws": "関数が invalid_argument を送出することを確かめる" },
  "処理": ["関数を実行する", "invalid_argument が出なければ失敗にする"],
  "引数": { "action": "実行する関数", "message": "失敗理由" },
  "戻り値": {},
  "副作用": { "g_checks": "件数を書き換える" },
  "エラー": { "runtime_error": "送出されなかったとき" }
}
*/
template <typename Action> void expect_throws(Action action, const std::string& message) {
    ++g_checks;
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/*
{
  "責務": { "legal_move": "USI 文字列の指し手を局面の合法手として得る" },
  "処理": ["move_from_usi で合法手を探す", "見つからなければ失敗させる"],
  "引数": { "position": "局面", "usi": "USI の指し手" },
  "戻り値": { "move": "合法手" },
  "副作用": {},
  "エラー": { "runtime_error": "合法手が見つからないとき" }
}
*/
Move legal_move(const Position& position, const std::string& usi) {
    const auto move = kadoka::shogi::move_from_usi(position, usi);
    require(move.has_value(), "legal move not found: " + usi);
    return *move;
}

// 試験局面: 先手の飛車 2i が後手の角 2e を取れ、反撃者がいない（一方的な捕獲）
const char* const kFreeCaptureSfen = "4k4/9/9/9/7b1/9/9/9/4K2R1 b - 1";
// 試験局面: 後手の金 2e を取れるが、後手の飛車 2a に取り返される（殴り合い）
const char* const kRecaptureSfen = "4k2r1/9/9/9/7g1/9/9/9/4K2R1 b - 1";
// 試験局面: 先後の飛車が同じ筋で向かい合う（相互の接触）。2i から 3i へ逃げると接触が解ける
const char* const kMutualRookSfen = "4k2r1/9/9/9/9/9/9/9/4K2R1 b - 1";
// 試験局面: 角を取ると、後手の飛車 9a が 8a へ動いて金 8e を新たに狙う（別地点の反撃）
const char* const kCounterThreatSfen = "r3k4/9/9/9/1G5b1/9/9/9/4K2R1 b - 1";
// 試験局面: 後手の桂 8g への王手で、先手の玉 9i に逃げ場も取る手も無い（詰めろ）。2i3i の後に後手が 7e から 8g へ跳ねる
const char* const kMateThreatSfen = "4k4/9/9/9/2n6/9/9/NN7/KG5R1 b - 1";

// 試験局面: 9h に打った歩は後手の飛車 1h の利きに入り、唯一の移動先 9g も後手の金 9f の利きに入る
const char* const kDeadEndSfen = "4k4/9/9/9/9/g8/9/8r/4K4 b P 1";

/*
{
  "責務": { "StubEngine": "試験用の基準 Engine。どの局面でも評価 0 で合法手の先頭を返す" },
  "フィールド": {},
  "副作用": {},
  "エラー": {}
}
*/
class StubEngine final : public kadoka::shogi::Engine {
  public:
    /*
    {
      "責務": { "name": "試験用の名前を返す" },
      "引数": {},
      "戻り値": { "name": "stub" },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] std::string name() const override {
        return "stub";
    }

    /*
    {
      "責務": { "search": "合法手の先頭を評価 0 で返す" },
      "引数": { "position": "局面", "limits": "制限（使わない）" },
      "戻り値": { "result": "合法手の先頭と評価 0" },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] kadoka::shogi::SearchResult search(const Position& position,
                                                     const kadoka::shogi::SearchLimits&) override {
        const std::vector<Move> moves = kadoka::shogi::generate_legal_moves(position);
        kadoka::shogi::SearchResult result;
        result.best_move = moves.empty() ? Move{} : moves.front();
        result.score_cp = 0;
        result.nodes = 1;
        result.depth = 1;
        return result;
    }
};

/*
{
  "責務": { "test_contact": "相互の接触を手番側の視点で数える" },
  "処理": ["先後の飛車が向かい合う局面で、自駒と敵駒がそれぞれ1つ脅かされていることを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": { "g_checks": "件数を書き換える" },
  "エラー": { "runtime_error": "不一致のとき" }
}
*/
void test_contact() {
    const Position position = Position::from_sfen(kMutualRookSfen);
    const auto map = analyze_contact(position, Color::Black);
    require(map.own_threatened == 1, "own rook should be threatened");
    require(map.enemy_threatened == 1, "enemy rook should be threatened");
    require(map.mutual == 1 && map.contact() == 2, "mutual contact should be 1 and total 2");
}

/*
{
  "責務": { "test_safe_hit": "反撃不能な捕獲を一方的な利益として評価する" },
  "処理": ["2i から 2e への捕獲の特徴量を計算する", "取った価値 8 が一方的利益になり、SafeHit になることを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": { "g_checks": "件数を書き換える" },
  "エラー": { "runtime_error": "不一致のとき" }
}
*/
void test_safe_hit() {
    const Position position = Position::from_sfen(kFreeCaptureSfen);
    const RomFeatures features = analyze_candidate(position, legal_move(position, "2i2e"));
    require(features.captured_value == 8, "captured bishop value should be 8");
    require(features.retaliation_count == 0, "free capture must have no retaliation");
    require(features.safe_hit, "free capture must be a safe hit");
    require(std::fabs(features.one_sided_gain - 8.0) < 1e-9, "one-sided gain should equal the captured value");
    require(features.mode == ThreatMode::SafeHit, "free capture should be SafeHit");
}

/*
{
  "責務": { "test_recapture": "取り返される捕獲は一方的利益にならない" },
  "処理": ["2i から 2e への捕獲（金）の特徴量を計算する", "反撃があり SafeHit でないこと、利益が損になることを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": { "g_checks": "件数を書き換える" },
  "エラー": { "runtime_error": "不一致のとき" }
}
*/
void test_recapture() {
    const Position position = Position::from_sfen(kRecaptureSfen);
    const RomFeatures features = analyze_candidate(position, legal_move(position, "2i2e"));
    require(features.retaliation_count >= 1, "recapture must be counted as retaliation");
    require(!features.safe_hit, "recaptured piece must not be a safe hit");
    require(features.one_sided_gain < 0.0, "gold for rook exchange must be a one-sided loss");
    require(features.slugfest_risk > 0.0, "recapture must raise slugfest risk");
    require(features.mode == ThreatMode::Shed, "a capture with retaliation should be Shed");
}

/*
{
  "責務": { "test_disengagement": "相互の接触から逃げると接触の減少として評価される" },
  "処理": ["2i から 3i への移動の特徴量を計算する", "接触が 2 減り BreakContact になることを確かめる", "3i の飛車に安全な移動があることを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": { "g_checks": "件数を書き換える" },
  "エラー": { "runtime_error": "不一致のとき" }
}
*/
void test_disengagement() {
    const Position position = Position::from_sfen(kMutualRookSfen);
    const RomFeatures features = analyze_candidate(position, legal_move(position, "2i3i"));
    require(features.contact_before == 2, "contact before should be 2");
    require(features.contact_after == 0, "contact after should be 0");
    require(features.disengagement == 2, "disengagement gain should be 2");
    require(features.mode == ThreatMode::BreakContact, "two contacts released should be BreakContact");
    require(features.dead_end_risk == 0.0, "rook on 3i has safe moves");
}

/*
{
  "責務": { "test_escape_network": "2手先までの逃走網を数え、3i の飛車が2手まで逃げられることを確かめる" },
  "処理": [
    "2i から 3i への移動の逃走の深さを求める",
    "深さが 2 で、安全な1手目が3つ以上あり、2手目の経路があることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "g_checks": "件数を書き換える" },
  "エラー": { "runtime_error": "不一致のとき" }
}
*/
void test_escape_network() {
    const Position position = Position::from_sfen(kMutualRookSfen);
    const RomFeatures features = analyze_candidate(position, legal_move(position, "2i3i"));
    require(features.escape_depth == 2, "rook on 3i should have a two-step escape");
    require(features.safe_escape_count >= 3, "rook on 3i should have several safe first steps");
    require(features.escape_branching > 0, "two-step escape should have branches");
    require(features.escape_quality > 0.0 && features.escape_quality <= 1.0, "escape quality must be in (0,1]");
}

/*
{
  "責務": { "test_counter_threat": "捕獲の後に別地点の自駒を狙う応手を、一方的利益の損として評価する" },
  "処理": [
    "角を取る手の特徴量を計算する",
    "新たに狙われる金の価値 6 が別地点の反撃として数えられることを確かめる",
    "反撃があるため SafeHit にならず、一方的利益が 8 - 6 = 2 になることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "g_checks": "件数を書き換える" },
  "エラー": { "runtime_error": "不一致のとき" }
}
*/
void test_counter_threat() {
    const Position position = Position::from_sfen(kCounterThreatSfen);
    const RomFeatures features = analyze_candidate(position, legal_move(position, "2i2e"));
    require(features.retaliation_count == 0, "no piece can take the rook directly");
    require(features.counter_threat_value == 6, "the gold on 8e should be counted as a counter threat");
    require(!features.safe_hit, "a counter threat must prevent SafeHit");
    require(std::fabs(features.one_sided_gain - 2.0) < 1e-9, "one-sided gain should be 8 - 6");
    require(features.mode == ThreatMode::Shed, "a capture with a counter threat should be Shed");
}

/*
{
  "責務": { "test_mate_threat": "王手の後に玉の合法手が無くなる応手を詰めろとして数え、SafeHit から外すことを確かめる" },
  "処理": [
    "2i から 3i への移動の特徴量を計算する",
    "後手の 7e から 8g への王手で詰みになる応手があるため mate_threat になることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "g_checks": "件数を書き換える" },
  "エラー": { "runtime_error": "不一致のとき" }
}
*/
void test_mate_threat() {
    const Position position = Position::from_sfen(kMateThreatSfen);
    const RomFeatures features = analyze_candidate(position, legal_move(position, "2i3i"));
    require(features.mate_threat, "a check with no king escape must be a mate threat");
    require(!features.safe_hit, "a mate threat must prevent SafeHit");
    const Position free_position = Position::from_sfen(kFreeCaptureSfen);
    const RomFeatures quiet = analyze_candidate(free_position, legal_move(free_position, "2i2e"));
    require(!quiet.mate_threat, "a position without a checking reply must not be a mate threat");
}

/*
{
  "責務": { "test_invalid_candidates": "移動元が手番側の駒でない候補と、自駒の上への移動を拒否する" },
  "処理": [
    "空の移動元と敵の駒の移動元を与え invalid_argument を確かめる",
    "自分の玉の上への移動を与え invalid_argument を確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "g_checks": "件数を書き換える" },
  "エラー": { "runtime_error": "拒否されなかったとき" }
}
*/
void test_invalid_candidates() {
    const Position position = Position::from_sfen(kFreeCaptureSfen);
    const Move from_empty{kadoka::shogi::Square{5, 5}, kadoka::shogi::Square{5, 4}, kadoka::shogi::PieceType::None,
                          false};
    expect_throws([&] { return analyze_candidate(position, from_empty); }, "empty origin must be rejected");
    const Move from_enemy{kadoka::shogi::Square{5, 1}, kadoka::shogi::Square{5, 2}, kadoka::shogi::PieceType::None,
                          false};
    expect_throws([&] { return analyze_candidate(position, from_enemy); }, "enemy origin must be rejected");
    const Move onto_own_king{kadoka::shogi::Square{2, 9}, kadoka::shogi::Square{5, 9}, kadoka::shogi::PieceType::None,
                             false};
    expect_throws([&] { return analyze_candidate(position, onto_own_king); },
                  "a move onto an own piece must be rejected");
}

/*
{
  "責務": { "test_turn_context": "共有文脈を使う計算が、局面だけを渡す計算と同じ結果になることを確かめる" },
  "処理": [
    "局面から文脈を作り、合法手の数と接触が直接の計算と一致することを確かめる",
    "同じ候補を文脈経由と局面経由で計算し、特徴量が一致することを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "g_checks": "件数を書き換える" },
  "エラー": { "runtime_error": "不一致のとき" }
}
*/
void test_turn_context() {
    const Position position = Position::from_sfen(kCounterThreatSfen);
    const auto context = build_turn_context(position);
    require(context.moves.size() == kadoka::shogi::generate_legal_moves(position).size(),
            "context must hold every legal move");
    require(context.contact.contact() == analyze_contact(position, Color::Black).contact(),
            "context contact must match the direct count");
    const Move move = legal_move(position, "2i2e");
    const RomFeatures shared = analyze_candidate(context, move);
    const RomFeatures direct = analyze_candidate(position, move);
    require(shared.one_sided_gain == direct.one_sided_gain && shared.escape_depth == direct.escape_depth &&
                shared.slugfest_risk == direct.slugfest_risk && shared.mode == direct.mode,
            "shared context must give the same features");
}

/*
{
  "責務": { "test_objective": "RomObjective が範囲内の結果を返し、一方的捕獲を損な交換より高く評価する" },
  "処理": [
    "2 局面の2候補を評価する",
    "結果を検査し、一方的捕獲の方が高いことを確かめる",
    "内訳の項目数を確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "g_checks": "件数を書き換える" },
  "エラー": { "runtime_error": "不一致のとき" }
}
*/
void test_objective() {
    const RomObjective objective;
    const Position free_position = Position::from_sfen(kFreeCaptureSfen);
    const Position recapture_position = Position::from_sfen(kRecaptureSfen);
    // 状態を使わないため、ダミーの対局状態を用意する
    struct NoState final : kadoka::specialty::EpisodeState {
        void on_game_start(const Position&) override {}
        void on_transition(const Position&, Move, const Position&) override {}
    } state;

    const kadoka::specialty::CandidateContext free_context{
        &free_position, legal_move(free_position, "2i2e"), {}, std::nullopt};
    const kadoka::specialty::CandidateContext recapture_context{
        &recapture_position, legal_move(recapture_position, "2i2e"), {}, std::nullopt};
    const auto free_result = objective.evaluate(free_context, state);
    const auto recapture_result = objective.evaluate(recapture_context, state);
    kadoka::specialty::validate_objective_result(free_result);
    kadoka::specialty::validate_objective_result(recapture_result);
    require(free_result.score > recapture_result.score, "one-sided capture must outrank a recaptured one");
    require(free_result.metrics.size() == 21, "ROM objective should expose 21 metrics");
    require(free_result.confidence == 1.0, "ROM objective confidence should be 1");

    // 同じ入力には同じ結果を返す
    const auto again = objective.evaluate(free_context, state);
    require(again.score == free_result.score, "objective must be deterministic");

    expect_throws(
        [&] {
            return objective.evaluate(kadoka::specialty::CandidateContext{nullptr, Move{}, {}, std::nullopt}, state);
        },
        "null before must be rejected");
}

/*
{
  "責務": { "test_scores": "ROM スコアの範囲と重みの検査を確かめる" },
  "処理": ["既定の重みで [-1,1] に収まることを確かめる", "負の重みと非有限の重みを拒否することを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": { "g_checks": "件数を書き換える" },
  "エラー": { "runtime_error": "不一致のとき" }
}
*/
void test_scores() {
    const Position position = Position::from_sfen(kFreeCaptureSfen);
    const RomFeatures features = analyze_candidate(position, legal_move(position, "2i2e"));
    const double score = kadoka::rom::rom_score(features, RomWeights{});
    require(score >= -1.0 && score <= 1.0, "rom score must be within [-1,1]");
    require(score > 0.0, "free capture should have a positive rom score");
    expect_throws([&] { return kadoka::rom::rom_score(features, RomWeights{-0.1, 0.2, 0.1, 0.5, 0.5, 0.5}); },
                  "negative weight must be rejected");
    expect_throws(
        [&] {
            return kadoka::rom::rom_score(
                features, RomWeights{std::numeric_limits<double>::quiet_NaN(), 0.2, 0.1, 0.5, 0.5, 0.5});
        },
        "NaN weight must be rejected");
    require(kadoka::rom::threat_mode_name(ThreatMode::BreakContact) == "break_contact", "mode name mismatch");
}

/*
{
  "責務": { "test_selector": "Progress Floor と同点の決め方を確かめる" },
  "処理": [
    "下限の外の高得点を除外することを確かめる",
    "許容差が広ければ選べることを確かめる",
    "同点は添字の小さい方を選ぶ",
    "空と不正値の扱いを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "g_checks": "件数を書き換える" },
  "エラー": { "runtime_error": "不一致のとき" }
}
*/
void test_selector() {
    const std::vector<RomCandidate> tight{{0, 100, 0.2}, {1, 0, 0.9}};
    require(kadoka::rom::select_rom_index(tight, 50) == std::optional<std::size_t>{0},
            "floor should exclude the high rom score below the base floor");
    require(kadoka::rom::select_rom_index(tight, 100) == std::optional<std::size_t>{1},
            "wide floor should allow the high rom score");
    const std::vector<RomCandidate> tie{{2, 10, 0.5}, {1, 10, 0.5}};
    require(kadoka::rom::select_rom_index(tie, 0) == std::optional<std::size_t>{1}, "ties must pick the smaller index");
    require(!kadoka::rom::select_rom_index(std::vector<RomCandidate>{}, 0).has_value(),
            "empty input must give nullopt");
    expect_throws([&] { return kadoka::rom::select_rom_index(tight, -1); }, "negative epsilon must be rejected");
    const std::vector<RomCandidate> nan_candidates{{0, 0, std::numeric_limits<double>::quiet_NaN()}};
    expect_throws([&] { return kadoka::rom::select_rom_index(nan_candidates, 0); }, "NaN rom score must be rejected");
}

/*
{
  "責務": { "test_engine": "RomEngine が一方的な捕獲を選び、同じ入力に同じ結果を返すことを確かめる" },
  "処理": [
    "基準 Engine を評価 0 の試験用にして、2i から 2e への捕獲が選ばれることを確かめる",
    "2回の探索が一致することを確かめる",
    "null の基準 Engine を拒否する"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "g_checks": "件数を書き換える" },
  "エラー": { "runtime_error": "不一致のとき" }
}
*/
void test_engine() {
    RomEngine engine(std::make_unique<StubEngine>(), RomConfig{});
    const Position position = Position::from_sfen(kFreeCaptureSfen);
    const auto first = engine.search(position, kadoka::shogi::SearchLimits{});
    require(kadoka::shogi::move_to_usi(first.best_move) == "2i2e", "ROM should take the free bishop");
    require(engine.name() == "rom_escape_v0(stub)", "engine name mismatch");
    const auto second = engine.search(position, kadoka::shogi::SearchLimits{});
    require(kadoka::shogi::move_to_usi(second.best_move) == kadoka::shogi::move_to_usi(first.best_move),
            "search must be deterministic");
    require(first.info.find("mode=safe_hit") != std::string::npos, "info should name the threat mode");
    expect_throws([&] { RomEngine(nullptr, RomConfig{}); }, "null base engine must be rejected");
    expect_throws([&] { RomEngine(std::make_unique<StubEngine>(), RomConfig{-1, RomWeights{}, 30000}); },
                  "negative epsilon must be rejected");
}

/*
{
  "責務": { "test_all_candidates": "局面の全合法手（王手になる手を含む）で特徴量とスコアが例外なく範囲内に収まることを確かめる" },
  "処理": [
    "試験の各局面について全合法手の特徴量を計算する",
    "ROM スコアが [-1,1] に収まり、逃走の深さが 0 から 2 の範囲にあることを確かめる",
    "RomEngine が各局面で指し手を返すことを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "g_checks": "件数を書き換える" },
  "エラー": { "runtime_error": "不一致、または例外が出たとき" }
}
*/
void test_all_candidates() {
    const std::vector<std::string> sfens{kFreeCaptureSfen, kRecaptureSfen, kMutualRookSfen, kCounterThreatSfen,
                                         kMateThreatSfen};
    for (const std::string& sfen : sfens) {
        const Position position = Position::from_sfen(sfen);
        const auto moves = kadoka::shogi::generate_legal_moves(position);
        for (const Move& move : moves) {
            const RomFeatures features = analyze_candidate(position, move);
            const double score = kadoka::rom::rom_score(features, RomWeights{});
            require(score >= -1.0 && score <= 1.0, "every candidate must score within [-1,1]: " + sfen);
            require(features.escape_depth >= 0 && features.escape_depth <= 2, "escape depth must be 0 to 2");
        }
        RomEngine engine(std::make_unique<StubEngine>(), RomConfig{});
        const auto result = engine.search(position, kadoka::shogi::SearchLimits{});
        require(!kadoka::shogi::move_to_usi(result.best_move).empty(), "ROM must return a move: " + sfen);
    }
}

/*
{
  "責務": { "test_telemetry": "判断記録が JSON Lines の1行になり、ファイルへ追記できることを確かめる" },
  "処理": [
    "捕獲の判断記録を1行の JSON にし、schema と mode が入ることを確かめる",
    "同じ記録を2回追記し、ファイルが2行になることを確かめる",
    "試験用のファイルを削除する"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "rom_telemetry_test.jsonl": "試験の間だけ作り、終わりに削除する" },
  "エラー": { "runtime_error": "不一致のとき" }
}
*/
void test_telemetry() {
    const Position position = Position::from_sfen(kFreeCaptureSfen);
    RomTelemetryRecord record;
    record.sfen = kFreeCaptureSfen;
    record.move_usi = "2i2e";
    record.base_cp = 0;
    record.features = analyze_candidate(position, legal_move(position, "2i2e"));
    record.rom_score = kadoka::rom::rom_score(record.features, RomWeights{});
    const std::string line = kadoka::rom::telemetry_to_json_line(record);
    require(line.find("\"schema\":\"rom_telemetry_v1\"") != std::string::npos, "line must carry the schema name");
    require(line.find("\"mode\":\"safe_hit\"") != std::string::npos, "line must carry the threat mode");
    require(line.find('\n') == std::string::npos, "a telemetry record must be one line");

    const std::string path = "rom_telemetry_test.jsonl";
    std::remove(path.c_str());
    kadoka::rom::append_telemetry_line(path, record);
    kadoka::rom::append_telemetry_line(path, record);
    std::ifstream in(path);
    require(static_cast<bool>(in), "telemetry file must be readable after append");
    int lines = 0;
    for (std::string text; std::getline(in, text);)
        ++lines;
    in.close();
    std::remove(path.c_str());
    require(lines == 2, "two appends must give two lines");
}

/*
{
  "責務": { "test_benchmark": "Pressure と Disengagement の比較入口が局面ごとの行と平均を返すことを確かめる" },
  "処理": [
    "2局面を比べ、行が2つ・局面数が2になることを確かめる",
    "RomEngine が一方的な捕獲を選んだ行を確かめる",
    "局面が空なら平均が 0 になることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "g_checks": "件数を書き換える" },
  "エラー": { "runtime_error": "不一致のとき" }
}
*/
void test_benchmark() {
    StubEngine pressure;
    RomEngine disengagement(std::make_unique<StubEngine>(), RomConfig{});
    std::vector<kadoka::rom::BenchmarkRow> rows;
    const std::vector<std::string> sfens{kFreeCaptureSfen, kRecaptureSfen};
    const auto summary =
        kadoka::rom::run_pressure_vs_disengagement(sfens, pressure, disengagement, kadoka::shogi::SearchLimits{}, rows);
    require(summary.positions == 2 && rows.size() == 2, "benchmark must give one row per position");
    require(rows[0].disengagement_move == "2i2e", "ROM should take the free bishop in the benchmark");
    require(summary.differing <= 2, "differing positions cannot exceed the positions");
    require(summary.mean_slugfest_pressure >= 0.0 && summary.mean_slugfest_disengagement >= 0.0,
            "mean slugfest risk must be non-negative");

    std::vector<kadoka::rom::BenchmarkRow> none;
    const auto empty = kadoka::rom::run_pressure_vs_disengagement(std::vector<std::string>{}, pressure, disengagement,
                                                                  kadoka::shogi::SearchLimits{}, none);
    require(empty.positions == 0 && none.empty() && empty.mean_contact_pressure == 0.0,
            "an empty benchmark must give zeros");
}

} // namespace

/*
{
  "責務": { "test_side_mirror": "先後と盤面を反転した局面で、RomEngine が元の手を反転した同じ手を選ぶことを確かめる" },
  "処理": [
    "無償捕獲の局面を 180 度回転して先後を入れ替えた局面を用意する",
    "元の局面と反転した局面で RomEngine の指し手を求める",
    "元の局面は 2i2e、反転した局面は 8a8e（元の手の反転）になることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "g_checks": "件数を書き換える" },
  "エラー": { "runtime_error": "不一致のとき" }
}
*/
void test_side_mirror() {
    const char* const kMirrorSfen = "1r2k4/9/9/9/1B7/9/9/9/4K4 w - 1";
    RomEngine engine(std::make_unique<StubEngine>(), RomConfig{});
    const auto original = engine.search(Position::from_sfen(kFreeCaptureSfen), kadoka::shogi::SearchLimits{});
    const auto mirrored = engine.search(Position::from_sfen(kMirrorSfen), kadoka::shogi::SearchLimits{});
    require(kadoka::shogi::move_to_usi(original.best_move) == "2i2e", "original position must pick 2i2e");
    require(kadoka::shogi::move_to_usi(mirrored.best_move) == "8a8e",
            "the mirrored position must pick the mirrored move 8a8e");
}

/*
{
  "責務": { "test_terminal": "合法手が無い（詰み）局面では RomEngine が基準 Engine の結果をそのまま返すことを確かめる" },
  "処理": [
    "後手の玉が 1a で詰んでいる局面の合法手が空であることを確かめる",
    "基準 Engine の結果と RomEngine の結果の評価値と探索ノード数が一致することを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "g_checks": "件数を書き換える" },
  "エラー": { "runtime_error": "不一致のとき、または例外が出たとき" }
}
*/
void test_terminal() {
    const char* const kMateSfen = "8k/8G/9/9/9/9/9/9/K7R w - 1";
    const Position position = Position::from_sfen(kMateSfen);
    require(kadoka::shogi::generate_legal_moves(position).empty(), "the fixture must have no legal moves");
    StubEngine base;
    const auto expected = base.search(position, kadoka::shogi::SearchLimits{});
    RomEngine engine(std::make_unique<StubEngine>(), RomConfig{});
    const auto result = engine.search(position, kadoka::shogi::SearchLimits{});
    require(result.score_cp == expected.score_cp && result.nodes == expected.nodes,
            "a terminal position must return the base engine result");
}

/*
{
  "責務": {
    "test_dead_end": "逃げ場の無い駒が行き止まり危険 1.0 と corner_trap になることを確かめる"
  },
  "処理": [
    "打った歩の移動先が全て利きに入る局面を調べる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {
    "g_checks": "件数を書き換える"
  },
  "エラー": {
    "runtime_error": "不一致のとき"
  }
}
*/
void test_dead_end() {
    const Position position = Position::from_sfen(kDeadEndSfen);
    const RomFeatures features = analyze_candidate(position, legal_move(position, "P*9h"));
    require(features.dead_end_risk == 1.0, "a threatened piece without a safe move must have dead end risk 1");
    require(features.safe_escape_count == 0 && features.immediate_escape_count == 1, "one unsafe escape");
    const auto tags = kadoka::rom::turn_failure_tags(features, false);
    require(std::find(tags.begin(), tags.end(), "corner_trap") != tags.end(), "corner_trap tag");
}

/*
{
  "責務": {
    "test_failure_tags": "失敗の型の判定と telemetry への出力を確かめる"
  },
  "処理": [
    "1手の型と手をまたぐ型の成立と不成立を調べる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {
    "g_checks": "件数を書き換える"
  },
  "エラー": {
    "runtime_error": "不一致のとき"
  }
}
*/
void test_failure_tags() {
    RomFeatures features;
    require(kadoka::rom::turn_failure_tags(features, false).empty(), "no tag for a quiet move");
    require(kadoka::rom::turn_failure_tags(features, true) == std::vector<std::string>{"missed_safe_hit"},
            "missed safe hit");
    features.disengagement = 1;
    features.retaliation_count = 1;
    features.pursuit_cost = 0.2;
    require(kadoka::rom::turn_failure_tags(features, false) ==
                std::vector<std::string>({"false_distance", "chase_subsidy"}),
            "false distance and chase subsidy");

    RomTelemetryRecord record;
    record.features.mode = ThreatMode::Evade;
    record.features.one_sided_gain = -1.0;
    std::vector<RomTelemetryRecord> records(3, record);
    require(kadoka::rom::history_failure_tags(records) == std::vector<std::string>{"material_bleeding"},
            "three losing turns bleed material but are not yet a loop");
    records.push_back(record);
    require(kadoka::rom::history_failure_tags(records) ==
                std::vector<std::string>({"coward_loop", "material_bleeding"}),
            "four retreats without gain are a coward loop");
    record.failure_tags = {"corner_trap"};
    require(kadoka::rom::telemetry_to_json_line(record).find("\"failure_tags\":[\"corner_trap\"]") != std::string::npos,
            "failure tags must be written");
}

/*
{
  "責務": {
    "test_hud": "HUD の heatmap・経路・選択・テキストと JSON を確かめる"
  },
  "処理": [
    "一方的捕獲と別の手を候補にして HUD を作る"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {
    "g_checks": "件数を書き換える"
  },
  "エラー": {
    "runtime_error": "不一致のとき"
  }
}
*/
void test_hud() {
    const Position position = Position::from_sfen(kFreeCaptureSfen);
    const std::vector<kadoka::rom::RomHudInput> inputs{{legal_move(position, "5i4h"), 0},
                                                       {legal_move(position, "2i2e"), 0}};
    const auto hud = kadoka::rom::build_rom_hud(position, inputs, RomWeights{}, 100);
    require(hud.selected == std::optional<std::size_t>{1}, "the free capture must be selected");
    require(hud.heat[static_cast<std::size_t>((5 - 1) * 9 + 2 - 1)] == 2, "the enemy bishop 2e is under contact");
    const auto& row = hud.candidates[1];
    require(static_cast<int>(row.routes.size()) == row.features.immediate_escape_count,
            "routes must match the immediate escape count");
    require(std::count_if(row.routes.begin(), row.routes.end(), [](const auto& route) { return route.safe; }) ==
                row.features.safe_escape_count,
            "safe routes must match the safe escape count");
    require(kadoka::rom::rom_hud_to_text(hud).find("* 2i2e") != std::string::npos, "text marks the selection");
    const std::string json = kadoka::rom::rom_hud_to_json(hud);
    require(json.find("\"schema\":\"rom_hud_v1\"") != std::string::npos &&
                json.find("\"selected\":1") != std::string::npos,
            "json has the schema and the selection");
    const auto empty = kadoka::rom::build_rom_hud(position, {}, RomWeights{}, 100);
    require(!empty.selected.has_value() &&
                kadoka::rom::rom_hud_to_json(empty).find("\"selected\":null") != std::string::npos,
            "no candidate means no selection");
}

/*
{
  "責務": {
    "test_pure_reference": "Pure 参照実装の manifest・選択・統合版との突き合わせを確かめる"
  },
  "処理": [
    "各参照実装を一方的捕獲と相互の飛車の局面で調べる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {
    "g_checks": "件数を書き換える"
  },
  "エラー": {
    "runtime_error": "不一致のとき"
  }
}
*/
void test_pure_reference() {
    using kadoka::rom::PureRomId;
    const Position capture = Position::from_sfen(kFreeCaptureSfen);
    const Position rooks = Position::from_sfen(kMutualRookSfen);
    const auto hit = kadoka::rom::select_pure_rom_move(PureRomId::SafeHit, capture);
    require(hit.has_value() && kadoka::shogi::move_to_usi(hit->move) == "2i2e" && hit->value == 8.0,
            "pure safe hit takes the free bishop");
    require(kadoka::rom::pure_rom_value(PureRomId::DisengagementGain, rooks, legal_move(rooks, "2i3i")) == 2.0,
            "pure disengagement gain matches the integrated value");
    for (int raw = 0; raw <= static_cast<int>(PureRomId::SafeHit); ++raw) {
        const auto id = static_cast<PureRomId>(raw);
        require(kadoka::rom::pure_rom_manifest(id).machine_name.starts_with("pure_"), "manifest name");
        const auto first = kadoka::rom::select_pure_rom_move(id, rooks);
        const auto second = kadoka::rom::select_pure_rom_move(id, rooks);
        require(first.has_value() && second.has_value() && first->value == second->value &&
                    kadoka::shogi::move_to_usi(first->move) == kadoka::shogi::move_to_usi(second->move),
                "pure selection is deterministic");
    }
    expect_throws([] { static_cast<void>(kadoka::rom::pure_rom_manifest(static_cast<PureRomId>(99))); },
                  "unknown id must be rejected");
    const std::vector<int> base{0, -50, -500};
    const std::vector<double> scores{0.1, 0.5, 0.9};
    const std::vector<RomCandidate> candidates{{0, 0, 0.1}, {1, -50, 0.5}, {2, -500, 0.9}};
    require(kadoka::rom::pure_rom_selector_index(base, scores, 100) == kadoka::rom::select_rom_index(candidates, 100),
            "pure selector matches the integrated selector");
    const auto preset = kadoka::rom::pure_escape_config();
    require(kadoka::rom::pure_rom_selector_index(base, scores, preset.epsilon_cp) == std::optional<std::size_t>{2},
            "pure escape preset disables the floor");
}

int main() {
    try {
        test_contact();
        test_safe_hit();
        test_recapture();
        test_disengagement();
        test_escape_network();
        test_counter_threat();
        test_mate_threat();
        test_invalid_candidates();
        test_turn_context();
        test_objective();
        test_scores();
        test_selector();
        test_engine();
        test_all_candidates();
        test_telemetry();
        test_benchmark();
        test_side_mirror();
        test_terminal();
        test_dead_end();
        test_failure_tags();
        test_hud();
        test_pure_reference();
    } catch (const std::exception& error) {
        std::cerr << "rom test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "rom test passed: " << g_checks << " checks\n";
    return 0;
}
