#include "kadoka/dynamic_machine/board_delta.hpp"
#include "kadoka/dynamic_machine/detail_report.hpp"
#include "kadoka/dynamic_machine/dynamic_distance.hpp"
#include "kadoka/dynamic_machine/dynamic_machine.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <iostream>
#include <limits>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using kadoka::dynamic_machine::BoardDeltaEvaluator;
using kadoka::dynamic_machine::DeltaComponent;
using kadoka::dynamic_machine::DynamicChoice;
using kadoka::dynamic_machine::DynamicMachine;
using kadoka::dynamic_machine::DynamicMachineOptions;
using kadoka::dynamic_machine::DynamicSignature;
using kadoka::dynamic_machine::kDeltaComponentCount;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::Square;

/*
{
  "責務": { "require": "Releaseでも回帰条件を評価し、失敗理由を報告する" },
  "処理": ["条件が偽なら例外を送出する"],
  "引数": {
    "condition": "期待条件",
    "message": "失敗理由"
  },
  "戻り値": [],
  "エラー": { "std::runtime_error": "期待条件が偽のとき" }
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": { "throws_invalid_argument": "関数が std::invalid_argument を送出するかを調べる" },
  "処理": ["関数を実行し、std::invalid_argument を受けたら true を返す", "例外が無い、または別の例外なら false を返す"],
  "引数": { "fn": "調べる処理" },
  "戻り値": { "thrown": "std::invalid_argument が送出されたとき true" },
  "補足": ["他の例外は捕まえず、そのまま外へ伝える"]
}
*/
template <typename Fn> bool throws_invalid_argument(Fn&& fn) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/*
{
  "責務": { "swap_side": "盤面と持駒を変えず、手番だけを反対の色にした局面を作る" },
  "処理": ["SFEN の手番欄を入れ替える", "入れ替えた SFEN から局面を作る"],
  "引数": { "position": "元の局面" },
  "戻り値": { "swapped": "手番だけが異なる局面" },
  "エラー": { "std::runtime_error": "SFEN の形式が想定外のとき" }
}
*/
Position swap_side(const Position& position) {
    std::istringstream input(position.to_sfen());
    std::vector<std::string> fields;
    std::string field;
    while (input >> field)
        fields.push_back(field);
    require(fields.size() == 4, "SFEN must have four fields");
    fields[1] = fields[1] == "b" ? "w" : "b";
    std::string sfen;
    for (std::size_t index = 0; index < fields.size(); ++index) {
        if (index != 0)
            sfen += ' ';
        sfen += fields[index];
    }
    return Position::from_sfen(sfen);
}

/*
{
  "責務": { "find_move": "移動元・行先・成りで指定した合法手を探す" },
  "処理": ["合法手を順に見て条件に一致する手を返す"],
  "引数": {
    "moves": "合法手の列",
    "from_file": "移動元の筋",
    "from_rank": "移動元の段",
    "to_file": "行先の筋",
    "to_rank": "行先の段",
    "promote": "成りかどうか"
  },
  "戻り値": { "move": "一致した手" },
  "エラー": { "std::runtime_error": "一致する手が無いとき" }
}
*/
Move find_move(const std::vector<Move>& moves, std::uint8_t from_file, std::uint8_t from_rank, std::uint8_t to_file,
               std::uint8_t to_rank, bool promote) {
    for (const auto& move : moves) {
        if (move.from && move.from->file == from_file && move.from->rank == from_rank && move.to.file == to_file &&
            move.to.rank == to_rank && move.promote == promote)
            return move;
    }
    throw std::runtime_error("expected legal move was not generated");
}

/*
{
  "責務": { "same_move": "2つの指し手が移動元・行先・打つ駒・成りで同じかを判定する" },
  "処理": ["各フィールドを比べる"],
  "引数": {
    "lhs": "比較する手",
    "rhs": "比較する手"
  },
  "戻り値": { "same": "同じならtrue" }
}
*/
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

// 白の歩が1枚、黒の飛車と玉、白の玉がいる局面。黒の飛車が白の歩を取れる。
const char* kCaptureSfen = "4k4/9/9/9/4p4/9/4R4/9/4K4 b - 1";
// 黒の歩が2段目で成れる局面。
const char* kPromotionSfen = "8k/9/4P4/9/9/9/9/9/4K4 b - 1";
// 先手の飛車（9五）が白玉（5一）に王手する手は、9一（一段目の横利き）と5五（5筋の縦利き）。9一は成る手と成らない手の2手を数える。
const char* kCheckSfen = "4k4/9/9/9/R8/9/9/9/8K b - 1";
// 黒の玉が詰まされている局面（合法手が無い）。
const char* kMateSfen = "4k4/9/9/9/9/9/9/3grg3/4K4 b - 1";

/*
{
  "責務": { "test_start_position_features": "平手の初期局面の特徴量（合法手数・攻撃の辺）を検証する" },
  "処理": [
    "両色の合法手数が30であることを確かめる",
    "初期局面には攻撃の辺が無いことを確かめる",
    "同一局面の BoardDelta が0であることを確かめる"
  ],
  "引数": {},
  "戻り値": []
}
*/
void test_start_position_features() {
    const Position start = Position::startpos();
    const auto features = kadoka::dynamic_machine::extract_features(start);
    require(features.legal_moves[0] == 30, "black should have 30 legal moves in the start position");
    require(features.legal_moves[1] == 30, "white should have 30 legal moves in the start position");
    require(features.attack_edges == 0, "the start position must have no attack edges");

    const BoardDeltaEvaluator evaluator;
    const DynamicSignature same = evaluator.evaluate(start, start);
    require(same.total == 0.0, "identical positions must have zero BoardDelta");
}

/*
{
  "責務": { "test_side_flip_has_no_delta": "手番だけが異なる局面の変化量が0になることを検証する" },
  "処理": ["初期局面と手番を反転した局面の BoardDelta を計算する", "全成分が0であることを確かめる"],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "0でないとき" }
}
*/
void test_side_flip_has_no_delta() {
    const Position start = Position::startpos();
    const Position flipped = swap_side(start);
    const BoardDeltaEvaluator evaluator;
    const DynamicSignature signature = evaluator.evaluate(start, flipped);
    require(signature.total == 0.0, "side-to-move flip alone must not create board delta");
    for (const double raw : signature.raw)
        require(raw == 0.0, "every component must be zero for a side-to-move flip");
}

/*
{
  "責務": { "test_capture_components": "取る手と静かな手で成分の値が想定どおりになることを検証する" },
  "処理": ["取る手は盤面の占有2升と材料差2を持つ", "静かな手は占有2升で材料差0を持つ"],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "想定と異なるとき" }
}
*/
void test_capture_components() {
    const Position position = Position::from_sfen(kCaptureSfen);
    const auto moves = kadoka::shogi::generate_legal_moves(position);
    const Move capture = find_move(moves, 5, 7, 5, 5, false);
    const Move quiet = find_move(moves, 5, 7, 1, 7, false);

    const BoardDeltaEvaluator evaluator;
    const auto index = [](DeltaComponent component) { return static_cast<std::size_t>(component); };

    const DynamicSignature captured = evaluator.evaluate(position, position.after_move(capture));
    // 白の歩が盤上から消え（盤上の価値-1）、黒の持駒に入る（持駒の価値+1）ので材料差は2になる。
    require(captured.raw[index(DeltaComponent::Material)] == 2.0, "capture must change material by 2 (board and hand)");
    // 移動元と取った升の2升だけが変わる。
    require(captured.raw[index(DeltaComponent::PiecePlacement)] == 2.0, "capture must change exactly two squares");
    require(captured.total > 0.0, "capture must have positive board delta");

    const DynamicSignature moved = evaluator.evaluate(position, position.after_move(quiet));
    require(moved.raw[index(DeltaComponent::Material)] == 0.0, "quiet move must not change material");
    require(moved.raw[index(DeltaComponent::PiecePlacement)] == 2.0, "quiet rook move must change exactly two squares");
}

/*
{
  "責務": { "test_attack_edges_fixture": "攻撃の辺（敵駒を取れる移動元と行先の組）が手で数えた値と一致することを検証する" },
  "処理": [
    "黒の飛車が白の歩を取れるので、攻撃の辺は1本であることを確かめる",
    "取る手の後は黒の飛車が白の玉を取れる辺1本になることを確かめる",
    "接触成分が攻撃の辺の差の絶対値であることを確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "想定と異なるとき" }
}
*/
void test_attack_edges_fixture() {
    const Position position = Position::from_sfen(kCaptureSfen);
    const auto before = kadoka::dynamic_machine::extract_features(position);
    require(before.attack_edges == 1, "the fixture must have exactly one attack edge (rook on 5g to pawn on 5e)");

    const auto moves = kadoka::shogi::generate_legal_moves(position);
    const Move capture = find_move(moves, 5, 7, 5, 5, false);
    const auto after = kadoka::dynamic_machine::extract_features(position.after_move(capture));
    require(after.attack_edges == 1, "after the capture the rook must attack only the white king on 5a");

    const BoardDeltaEvaluator evaluator;
    const DynamicSignature signature = evaluator.evaluate(position, position.after_move(capture));
    require(signature.raw[static_cast<std::size_t>(DeltaComponent::Contact)] > 0.0,
            "replacing one attack edge with another must be a contact change even if the count is equal");
}

/*
{
  "責務": { "test_check_threat": "王手になる手の集合の変化が脅威の成分に入ることを検証する" },
  "処理": [
    "初期局面では両色とも王手になる手が無いことを確かめる",
    "飛車の王手局面で先手の王手手数が3（9一の成/不成と5五）であることを確かめる",
    "飛車を5五へ動かした後は白玉が王手を受けているため王手手数が0になり、脅威の成分が消えた王手3手分以上になることを確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "想定と異なるとき" }
}
*/
void test_check_threat() {
    const auto start = kadoka::dynamic_machine::extract_features(Position::startpos());
    require(start.checking_moves[0] == 0 && start.checking_moves[1] == 0,
            "the start position must have no checking moves for either side");

    const Position position = Position::from_sfen(kCheckSfen);
    const auto before = kadoka::dynamic_machine::extract_features(position);
    require(before.checking_moves[0] == 3,
            "black must have three checking moves (rook 9五 to 9一 promoted or not, and 5五)");
    require(before.checking_moves[1] == 0, "white has no pieces other than the king and cannot check");

    const auto moves = kadoka::shogi::generate_legal_moves(position);
    const Move check = find_move(moves, 9, 5, 5, 5, false);
    const Position after_position = position.after_move(check);
    const auto after = kadoka::dynamic_machine::extract_features(after_position);
    require(after.checking_moves[0] == 0,
            "after the rook reaches 5五 white is already in check, so black must count no checking moves");

    const BoardDeltaEvaluator evaluator;
    const DynamicSignature signature = evaluator.evaluate(position, after_position);
    require(signature.raw[static_cast<std::size_t>(DeltaComponent::Threat)] >= 3.0,
            "threat component must include the three checking moves that disappeared");
}

/*
{
  "責務": { "test_promotion_component": "成りで成り駒数の差分が1になることを検証する" },
  "処理": ["成る手を探す", "成りの成分が1であることを確かめる"],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "想定と異なるとき" }
}
*/
void test_promotion_component() {
    const Position position = Position::from_sfen(kPromotionSfen);
    const auto moves = kadoka::shogi::generate_legal_moves(position);
    const Move promote = find_move(moves, 5, 3, 5, 2, true);
    const BoardDeltaEvaluator evaluator;
    const DynamicSignature signature = evaluator.evaluate(position, position.after_move(promote));
    require(signature.raw[static_cast<std::size_t>(DeltaComponent::Promotion)] == 1.0,
            "promotion must add exactly one promoted piece");
}

/*
{
  "責務": { "test_adapter_matches_feature_path": "Position から直接求めた BoardDelta が特徴量経由の結果と一致することを検証する（Core からの入力 adapter の接続確認）" },
  "処理": ["全合法手について、局面どうしの評価と特徴量どうしの評価を比べる"],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "一致しないとき" }
}
*/
void test_adapter_matches_feature_path() {
    const Position position = Position::from_sfen(kCaptureSfen);
    const BoardDeltaEvaluator evaluator;
    const auto before = kadoka::dynamic_machine::extract_features(position);
    for (const auto& move : kadoka::shogi::generate_legal_moves(position)) {
        const Position after = position.after_move(move);
        const double direct = evaluator.evaluate(position, after).total;
        const double via_features = evaluator.evaluate(before, kadoka::dynamic_machine::extract_features(after)).total;
        require(direct == via_features, "position and feature paths must give the same BoardDelta");
    }
}

/*
{
  "責務": { "test_choice_is_argmax_and_deterministic": "公式Pureの選択が最大値の手で、繰り返しても同じ手になることを検証する" },
  "処理": [
    "全合法手の BoardDelta を計算する",
    "選ばれた手の値が最大であることを確かめる",
    "2回選んで同じ手になることを確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "不一致のとき" }
}
*/
void test_choice_is_argmax_and_deterministic() {
    const Position position = Position::from_sfen(kCaptureSfen);
    const auto moves = kadoka::shogi::generate_legal_moves(position);
    const BoardDeltaEvaluator evaluator;
    double best = -1.0;
    for (const auto& move : moves) {
        const double total = evaluator.evaluate(position, position.after_move(move)).total;
        if (total > best)
            best = total;
    }

    DynamicMachine machine;
    require(machine.name() == "pure_dynamic_position_v1", "Pure identity must be pure_dynamic_position_v1");
    const DynamicChoice first = machine.choose(position);
    const DynamicChoice second = machine.choose(position);
    require(first.signature.total == best, "selected move must have the maximum BoardDelta");
    require(same_move(first.move, second.move), "selection must be deterministic");
    require(first.candidates == moves.size(), "candidate count must match legal move count");
    require(first.guarded == moves.size(), "Pure must keep every legal move as a candidate");
}

/*
{
  "責務": { "tie_key": "指し手を同点の並べ替えに使う鍵に変換する（選択器の鍵と同じ順序を試験側で再現する）" },
  "処理": ["移動元の有無・筋・段、行先の筋・段、打つ駒、成りを順に並べる"],
  "引数": { "move": "変換する指し手" },
  "戻り値": { "key": "比較に使う整数の列" }
}
*/
std::array<int, 7> tie_key(const Move& move) {
    const bool has_from = move.from.has_value();
    return std::array<int, 7>{
        has_from ? 1 : 0,
        has_from ? static_cast<int>(move.from->file) : 0,
        has_from ? static_cast<int>(move.from->rank) : 0,
        static_cast<int>(move.to.file),
        static_cast<int>(move.to.rank),
        static_cast<int>(move.drop_piece),
        move.promote ? 1 : 0,
    };
}

/*
{
  "責務": { "test_tie_break_uses_move_key": "BoardDelta の最大値が同点の手のとき、手の鍵が最小の手を選ぶことを検証する" },
  "処理": [
    "筋の左右対称な局面（玉と歩のみ）で全合法手の BoardDelta を求め、最大値と同点の手を集める",
    "同点が2手以上あることを確かめる（左右対称の手は同じ変化量になり、5i4h と 5i6h が同点で最大になる）",
    "同点の手の中で手の鍵が最小の手を求め、choose の結果と一致することを確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "同点が無い、または選択が鍵の最小と一致しないとき" }
}
*/
void test_tie_break_uses_move_key() {
    const Position position = Position::from_sfen("4k4/9/p1p3p1p/9/9/9/P1P3P1P/9/4K4 b - 1");
    const auto moves = kadoka::shogi::generate_legal_moves(position);
    const BoardDeltaEvaluator evaluator;
    std::vector<double> totals;
    totals.reserve(moves.size());
    double best = -1.0;
    for (const auto& move : moves) {
        const double total = evaluator.evaluate(position, position.after_move(move)).total;
        totals.push_back(total);
        if (total > best)
            best = total;
    }

    std::vector<Move> tied;
    for (std::size_t index = 0; index < moves.size(); ++index) {
        if (totals[index] == best)
            tied.push_back(moves[index]);
    }
    require(tied.size() >= 2, "the start position must have at least two moves with the maximum BoardDelta");

    const Move* expected = &tied.front();
    for (const auto& move : tied) {
        if (tie_key(move) < tie_key(*expected))
            expected = &move;
    }

    const DynamicChoice choice = DynamicMachine{}.choose(position);
    require(choice.signature.total == best, "selected move must have the maximum BoardDelta");
    require(same_move(choice.move, *expected), "a tie must select the move with the smallest move key");
}

/*
{
  "責務": { "test_search_result_matches_choice": "Engine の search が選択結果と同じ手と候補数を返すことを検証する" },
  "処理": ["search と choose の結果を比べる", "探索深さが1であることを確かめる"],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "不一致のとき" }
}
*/
void test_search_result_matches_choice() {
    const Position position = Position::from_sfen(kCaptureSfen);
    DynamicMachine machine;
    const auto result = machine.search(position, kadoka::shogi::SearchLimits{});
    const DynamicChoice choice = machine.choose(position);
    require(same_move(result.best_move, choice.move), "search must return the chosen move");
    require(result.nodes == choice.candidates, "search nodes must equal the candidate count");
    require(result.depth == 1, "the official selector is a one-ply search");
}

/*
{
  "責務": { "test_empty_candidates_throw": "合法手が無い局面で例外を送出することを検証する" },
  "処理": ["詰みの局面に合法手が無いことを確かめる", "選択が invalid_argument を送出することを確かめる"],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "例外が出なかったとき" }
}
*/
void test_empty_candidates_throw() {
    const Position mate = Position::from_sfen(kMateSfen);
    require(kadoka::shogi::generate_legal_moves(mate).empty(), "fixture must have no legal moves");
    DynamicMachine machine;
    bool thrown = false;
    try {
        (void)machine.choose(mate);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "choosing without legal moves must throw std::invalid_argument");
}

/*
{
  "責務": { "test_search_without_legal_moves": "合法手が無い局面で search が例外を出さず、空の手と投了を返すことを検証する" },
  "処理": [
    "詰みの局面に合法手が無いことを確かめる",
    "search が例外を出さずに結果を返すことを確かめる",
    "投了であり、評価した局面数が0であることを確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "結果が想定と異なるとき（例外が出た場合は失敗として報告される）" }
}
*/
void test_search_without_legal_moves() {
    const Position mate = Position::from_sfen(kMateSfen);
    require(kadoka::shogi::generate_legal_moves(mate).empty(), "fixture must have no legal moves");
    DynamicMachine machine;
    const auto result = machine.search(mate, kadoka::shogi::SearchLimits{});
    require(result.action == kadoka::shogi::EngineAction::Resign, "search without legal moves must resign");
    require(result.nodes == 0, "no child position is evaluated without legal moves");
    require(result.depth == 0, "no search depth is completed without legal moves");
}

/*
{
  "責務": { "test_strength_guard_restricts_candidates": "強さガードが最良材料差の手だけに絞ることを検証する" },
  "処理": ["epsilon=0 では唯一の取る手だけが残ることを確かめる", "十分大きい epsilon では全手が残ることを確かめる"],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "不一致のとき" }
}
*/
void test_strength_guard_restricts_candidates() {
    const Position position = Position::from_sfen(kCaptureSfen);
    const auto moves = kadoka::shogi::generate_legal_moves(position);
    const Move capture = find_move(moves, 5, 7, 5, 5, false);

    DynamicMachineOptions strict;
    strict.strength_guard_epsilon = 0.0;
    DynamicMachine guarded(strict);
    require(guarded.name() == "pure_dynamic_position_guard_v1", "guard variant must have its own identity");
    const DynamicChoice choice = guarded.choose(position);
    require(choice.guarded == 1, "epsilon 0 must keep only the move with the best material");
    require(same_move(choice.move, capture), "guarded choice must be the capture");
    // 味方の飛車10と持駒の歩1で11。取らない手は飛車10と相手の歩1の差で9になる。
    require(choice.material_after == 11, "capture must leave the mover with rook plus captured pawn");

    DynamicMachineOptions loose;
    loose.strength_guard_epsilon = 1000.0;
    DynamicMachine relaxed(loose);
    require(relaxed.choose(position).guarded == moves.size(), "large epsilon must keep every candidate");
}

/*
{
  "責務": { "test_reference_names": "Pure/Reference の6識別名が Issue の列挙どおり、互いに異なり、公式Pureの名前を含むことを検証する" },
  "処理": [
    "6つの識別名が Issue の文字列と順序どおりであることを確かめる",
    "識別名が重複しないことを確かめる",
    "公式Pureの識別名が一覧に含まれることを確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "不一致・重複のとき" }
}
*/
void test_reference_names() {
    using kadoka::dynamic_machine::kReferenceNames;
    const std::array<std::string_view, 6> expected{
        "pure_board_state_delta_v1", "pure_control_map_delta_v1",  "pure_contact_graph_delta_v1",
        "pure_dynamic_position_v1",  "pure_latent_state_delta_v1", "pure_dynamic_cascade_v1",
    };
    require(kReferenceNames == expected, "reference names must match the Issue list in order");

    const std::set<std::string_view> unique(kReferenceNames.begin(), kReferenceNames.end());
    require(unique.size() == kReferenceNames.size(), "reference names must be unique");
    require(unique.count(kadoka::dynamic_machine::kPureName) == 1, "the official Pure name must be in the list");
}

/*
{
  "責務": { "test_invalid_options_throw": "不正な設定を拒否することを検証する" },
  "処理": ["負の epsilon を拒否する", "負の重みと非有限の重みを拒否する", "負の閾値を拒否する"],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "拒否しなかったとき" }
}
*/
void test_invalid_options_throw() {
    bool thrown = false;
    DynamicMachineOptions negative;
    negative.strength_guard_epsilon = -1.0;
    try {
        DynamicMachine machine(negative);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "negative epsilon must be rejected");

    thrown = false;
    try {
        std::array<double, kDeltaComponentCount> weights = BoardDeltaEvaluator::default_weights();
        weights[0] = -0.5;
        BoardDeltaEvaluator evaluator(weights);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "negative weight must be rejected");

    thrown = false;
    try {
        std::array<double, kDeltaComponentCount> weights = BoardDeltaEvaluator::default_weights();
        weights[1] = std::numeric_limits<double>::quiet_NaN();
        BoardDeltaEvaluator evaluator(weights);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "non-finite weight must be rejected");

    thrown = false;
    try {
        (void)kadoka::dynamic_machine::dataset_tags(DynamicSignature{}, -1.0);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "negative tag threshold must be rejected");
}

/*
{
  "責務": { "test_dataset_tags": "変化量からデータタグが想定どおり付くことを検証する" },
  "処理": ["同一局面はタグなしを確かめる", "取る手は高遷移と支配的な成分（材料または占有）を持つことを確かめる"],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "不一致のとき" }
}
*/
void test_dataset_tags() {
    const Position position = Position::from_sfen(kCaptureSfen);
    const BoardDeltaEvaluator evaluator;
    const auto same = kadoka::dynamic_machine::dataset_tags(evaluator.evaluate(position, position), 0.0);
    require(same.empty(), "identical positions must get no tags");

    const auto moves = kadoka::shogi::generate_legal_moves(position);
    const Move capture = find_move(moves, 5, 7, 5, 5, false);
    const DynamicSignature signature = evaluator.evaluate(position, position.after_move(capture));
    const auto tags = kadoka::dynamic_machine::dataset_tags(signature, 0.0);
    require(!tags.empty() && tags.front() == "high_transition", "high_transition must come first");

    // 支配的な成分は、重み付き合計の半分以上を1成分が占めたときだけ付く（合成した内訳で確かめる）。
    DynamicSignature material_only;
    material_only.weighted[static_cast<std::size_t>(DeltaComponent::Material)] = 2.0;
    material_only.total = 2.0;
    const auto dominant = kadoka::dynamic_machine::dataset_tags(material_only, 0.0);
    bool has_dominant = false;
    for (const auto& tag : dominant) {
        if (tag == "dominant:material")
            has_dominant = true;
    }
    require(has_dominant, "a component with half of the total must be tagged as dominant");

    const auto none = kadoka::dynamic_machine::dataset_tags(signature, signature.total + 1.0);
    for (const auto& tag : none)
        require(tag != "high_transition", "high_transition must depend on the threshold");
}

/*
{
  "責務": { "test_component_helpers": "成分名と升の添字の対応を検証する" },
  "処理": ["先頭と末尾の升の添字を確かめる", "成分名が空でなく unknown でないことを確かめる"],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "不一致のとき" }
}
*/
void test_component_helpers() {
    using kadoka::dynamic_machine::component_name;
    using kadoka::dynamic_machine::square_index;
    require(square_index(Square{1, 1}) == 0, "square 1a must map to index 0");
    require(square_index(Square{9, 9}) == 80, "square 9i must map to index 80");
    for (std::size_t index = 0; index < kDeltaComponentCount; ++index) {
        require(!component_name(static_cast<DeltaComponent>(index)).empty(), "every component must have a name");
        require(component_name(static_cast<DeltaComponent>(index)) != "unknown", "every component must be named");
    }
}

/*
{
  "責務": { "test_distance_fixtures": "重み付き L1 と L2 の距離を手計算の値と照らし合わせる" },
  "処理": [
    "L1: |1-0|*1 + |1-1|*2 + |0-2|*0.5 = 2 を確かめる",
    "L2: 1*1^2 + 2*0^2 + 0.5*2^2 = 3 の平方根を確かめる",
    "対称性: 入れ替えても同じ値になることを確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "手計算の値と一致しないとき" }
}
*/
void test_distance_fixtures() {
    const std::array<double, 3> before{0.0, 1.0, 2.0};
    const std::array<double, 3> after{1.0, 1.0, 0.0};
    const std::array<double, 3> weights{1.0, 2.0, 0.5};
    require(std::abs(kadoka::dynamic_machine::weighted_l1_distance(before, after, weights) - 2.0) < 1e-12,
            "weighted L1 must match the hand calculation");
    require(std::abs(kadoka::dynamic_machine::weighted_l2_distance(before, after, weights) - std::sqrt(3.0)) < 1e-12,
            "weighted L2 must match the hand calculation");
    require(kadoka::dynamic_machine::weighted_l1_distance(after, before, weights) ==
                kadoka::dynamic_machine::weighted_l1_distance(before, after, weights),
            "weighted L1 must be symmetric");
}

/*
{
  "責務": { "test_cosine_change": "コサインの変化量の境界（同一、直交、反対、ゼロベクトル）を確かめる" },
  "処理": [
    "同一なら 0、直交なら 1、反対なら 2 を確かめる",
    "両方ゼロなら 0、片方だけゼロなら 1 を確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "期待する境界値と一致しないとき" }
}
*/
void test_cosine_change() {
    using kadoka::dynamic_machine::cosine_change_distance;
    const std::array<double, 2> x{1.0, 0.0};
    const std::array<double, 2> y{0.0, 1.0};
    const std::array<double, 2> minus_x{-1.0, 0.0};
    const std::array<double, 2> zero{0.0, 0.0};
    require(std::abs(cosine_change_distance(x, x)) < 1e-12, "identical vectors must have zero change");
    require(std::abs(cosine_change_distance(x, y) - 1.0) < 1e-12, "orthogonal vectors must have change 1");
    require(std::abs(cosine_change_distance(x, minus_x) - 2.0) < 1e-12, "opposite vectors must have change 2");
    require(cosine_change_distance(zero, zero) == 0.0, "two zero vectors must have zero change");
    require(cosine_change_distance(zero, x) == 1.0, "a zero vector against a non-zero vector must have change 1");
}

/*
{
  "責務": { "test_latent_distance": "埋め込みの L2 距離と、次元・空の検査を確かめる" },
  "処理": [
    "{3,4} と {0,0} の距離が 5 になることを確かめる",
    "次元の不一致と空の入力が例外になることを確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "期待する値・例外と一致しないとき" }
}
*/
void test_latent_distance() {
    using kadoka::dynamic_machine::latent_distance;
    const std::array<double, 2> a{3.0, 4.0};
    const std::array<double, 2> origin{0.0, 0.0};
    const std::array<double, 3> three{0.0, 0.0, 0.0};
    const std::array<double, 0> empty{};
    require(std::abs(latent_distance(origin, a) - 5.0) < 1e-12, "latent distance must be the Euclidean norm");
    require(throws_invalid_argument([&] { (void)latent_distance(origin, three); }), "mismatched dimensions must throw");
    require(throws_invalid_argument([&] { (void)latent_distance(empty, empty); }), "empty embeddings must throw");
}

/*
{
  "責務": { "test_dynamic_cascade": "割引和の値、gamma = 0 の退化、範囲外の gamma の拒否を確かめる" },
  "処理": [
    "1 + 0.5*2 + 0.25*4 = 3 を確かめる",
    "gamma = 0 なら即時の値だけになることを確かめる",
    "応手が空なら即時の値と同じになることを確かめる",
    "gamma が範囲外なら例外になることを確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "期待する値・例外と一致しないとき" }
}
*/
void test_dynamic_cascade() {
    using kadoka::dynamic_machine::dynamic_cascade;
    using kadoka::dynamic_machine::kDefaultCascadeGamma;
    const std::array<double, 2> replies{2.0, 4.0};
    const std::array<double, 0> none{};
    require(std::abs(dynamic_cascade(1.0, replies, 0.5) - 3.0) < 1e-12, "cascade must match the hand calculation");
    require(dynamic_cascade(1.0, replies, 0.0) == 1.0, "gamma 0 must keep only the immediate delta");
    require(dynamic_cascade(1.0, none, kDefaultCascadeGamma) == 1.0, "no replies must keep only the immediate delta");
    require(throws_invalid_argument([&] { (void)dynamic_cascade(1.0, replies, -0.1); }), "negative gamma must throw");
    require(throws_invalid_argument([&] { (void)dynamic_cascade(1.0, replies, 1.5); }), "gamma above 1 must throw");
}

/*
{
  "責務": { "test_dominant_share": "寄与の偏りの割合（一様、一極集中、全て0）を確かめる" },
  "処理": [
    "{1,1,2} の最大成分の割合が 0.5 になることを確かめる",
    "全て0なら 0 になることを確かめる",
    "負の寄与が例外になることを確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "期待する値・例外と一致しないとき" }
}
*/
void test_dominant_share() {
    using kadoka::dynamic_machine::dominant_share;
    const std::array<double, 3> mixed{1.0, 1.0, 2.0};
    const std::array<double, 2> zeros{0.0, 0.0};
    const std::array<double, 2> negative{1.0, -1.0};
    require(std::abs(dominant_share(mixed) - 0.5) < 1e-12, "dominant share must be the largest part of the sum");
    require(dominant_share(zeros) == 0.0, "all-zero contributions must have share 0");
    require(throws_invalid_argument([&] { (void)dominant_share(negative); }), "negative contributions must throw");
}

/*
{
  "責務": { "test_distance_invalid_inputs": "重みと値の不正（長さ不一致、負の重み、NaN）を例外で拒否することを確かめる" },
  "処理": [
    "重みの長さの不一致を拒否する",
    "負の重みを拒否する",
    "NaN の値を拒否する"
  ],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "例外が送出されないとき" }
}
*/
void test_distance_invalid_inputs() {
    using kadoka::dynamic_machine::weighted_l1_distance;
    const std::array<double, 2> a{0.0, 1.0};
    const std::array<double, 2> b{1.0, 0.0};
    const std::array<double, 1> short_weights{1.0};
    const std::array<double, 2> negative_weights{1.0, -1.0};
    const std::array<double, 2> nan_values{std::numeric_limits<double>::quiet_NaN(), 0.0};
    const std::array<double, 2> ones{1.0, 1.0};
    require(throws_invalid_argument([&] { (void)weighted_l1_distance(a, b, short_weights); }),
            "weight length mismatch must throw");
    require(throws_invalid_argument([&] { (void)weighted_l1_distance(a, b, negative_weights); }),
            "negative weight must throw");
    require(throws_invalid_argument([&] { (void)weighted_l1_distance(nan_values, b, ones); }), "NaN value must throw");
}

/*
{
  "責務": { "test_reference_presets": "識別名ごとの設定が、有効な成分だけで手を選ぶことを検証する" },
  "処理": [
    "実装がある5識別名の name と、有効な成分以外の重みが0であることを確かめる",
    "各 preset の選択が最大の順位の値を持つことと、潜在距離と未知の名前の拒否を確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "想定と異なるとき" }
}
*/
void test_reference_presets() {
    using kadoka::dynamic_machine::reference_options;
    const Position position = Position::from_sfen(kCaptureSfen);
    const auto moves = kadoka::shogi::generate_legal_moves(position);
    for (const auto name : kadoka::dynamic_machine::kReferenceNames) {
        if (name == kadoka::dynamic_machine::kPureLatentStateDeltaName ||
            name == kadoka::dynamic_machine::kPureDynamicCascadeName)
            continue;
        const DynamicMachineOptions options = reference_options(name);
        const DynamicMachine machine(options);
        require(machine.name() == name, "preset name must match the identity");
        const DynamicChoice choice = machine.choose(position);
        for (const auto& move : moves) {
            require(options.evaluator.evaluate(position, position.after_move(move)).total <= choice.signature.total,
                    "preset choice must be the argmax of its own delta");
        }
    }
    const auto control = reference_options(kadoka::dynamic_machine::kPureControlMapDeltaName).evaluator.weights();
    for (std::size_t index = 0; index < kDeltaComponentCount; ++index) {
        require(control[index] == (index == static_cast<std::size_t>(DeltaComponent::Control) ? 1.0 : 0.0),
                "control preset must enable only the control component");
    }
    for (const auto name : {std::string_view{"unknown"}}) {
        bool thrown = false;
        try {
            static_cast<void>(reference_options(name));
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        require(thrown, "unimplemented or unknown reference names must be rejected");
    }
}

/*
{
  "責務": { "test_dynamic_cascade_selector": "2手先読みの preset が、応手の最大変化量を割り引いて足した値で手を選ぶことを検証する" },
  "処理": [
    "各手の即時の変化量と、相手の最大変化量の応手を独立に計算する",
    "選んだ値がその最大と一致し、評価した局面数が候補数より多いことを確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "想定と異なるとき" }
}
*/
void test_dynamic_cascade_selector() {
    const Position position = Position::from_sfen(kCaptureSfen);
    const DynamicMachine machine(
        kadoka::dynamic_machine::reference_options(kadoka::dynamic_machine::kPureDynamicCascadeName));
    require(machine.name() == kadoka::dynamic_machine::kPureDynamicCascadeName, "cascade identity name");
    const DynamicChoice choice = machine.choose(position);

    const BoardDeltaEvaluator evaluator;
    double best = -1.0;
    for (const auto& move : kadoka::shogi::generate_legal_moves(position)) {
        const Position after = position.after_move(move);
        double reply = 0.0;
        for (const auto& answer : kadoka::shogi::generate_legal_moves(after)) {
            const double total = evaluator.evaluate(after, after.after_move(answer)).total;
            if (total > reply)
                reply = total;
        }
        const double score =
            evaluator.evaluate(position, after).total + kadoka::dynamic_machine::kDefaultCascadeGamma * reply;
        if (score > best)
            best = score;
    }
    require(choice.cascade_score == best, "cascade choice must maximize immediate plus discounted reply delta");
    require(choice.evaluated > choice.candidates, "cascade must evaluate reply positions");
}

/*
{
  "責務": { "test_injected_guard_evaluator": "強さガードが差し替えた Eval で候補を絞ることと、不整合な設定の拒否を検証する" },
  "処理": [
    "特定の1手だけを高く評価する Eval を渡し、その手が選ばれることを確かめる",
    "epsilon なしの Eval、手数と識別名の不整合、非有限の評価値を拒否することを確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "エラー": { "std::runtime_error": "想定と異なるとき" }
}
*/
void test_injected_guard_evaluator() {
    const Position position = Position::from_sfen(kCaptureSfen);
    const Move wanted = kadoka::shogi::generate_legal_moves(position).back();
    const std::string wanted_sfen = position.after_move(wanted).to_sfen();

    DynamicMachineOptions options;
    options.strength_guard_epsilon = 0.0;
    options.guard_evaluator = [&wanted_sfen](const Position& after, kadoka::shogi::Color) {
        return after.to_sfen() == wanted_sfen ? 1.0 : 0.0;
    };
    const DynamicChoice choice = DynamicMachine(options).choose(position);
    require(same_move(choice.move, wanted) && choice.guarded == 1, "guard must use the injected evaluator");

    const auto rejects = [&position](const DynamicMachineOptions& invalid) {
        try {
            static_cast<void>(DynamicMachine(invalid).choose(position));
        } catch (const std::invalid_argument&) {
            return true;
        } catch (const std::runtime_error&) {
            return true;
        }
        return false;
    };
    DynamicMachineOptions no_epsilon = options;
    no_epsilon.strength_guard_epsilon.reset();
    require(rejects(no_epsilon), "guard evaluator without epsilon must be rejected");
    DynamicMachineOptions deep;
    deep.cascade_depth = 2;
    require(rejects(deep), "official identity must stay one ply");
    DynamicMachineOptions nan = options;
    nan.guard_evaluator = [](const Position&, kadoka::shogi::Color) {
        return std::numeric_limits<double>::quiet_NaN();
    };
    require(rejects(nan), "non-finite guard score must be rejected");
}

/*
{
  "責務": { "run_all": "各テストを実行し、失敗を報告する" },
  "処理": ["テストを順に実行して結果を表示する", "失敗が1件でもあれば非0を返す"],
  "引数": {},
  "戻り値": { "exit_code": "全件成功なら0" }
}
*/
/*
{
  "責務": { "test_reachable_squares_match_attack": "利きの列挙が Core の攻撃判定と一致することを確かめる" },
  "引数": {},
  "戻り値": []
}
*/
void test_reachable_squares_match_attack() {
    for (const char* sfen : {"lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1",
                             "4k4/1+R5+B1/9/2+P1+N4/4l4/2+L1+S4/9/1+r5+b1/4K4 b - 1"}) {
        const Position position = Position::from_sfen(sfen);
        std::array<std::array<bool, 81>, 2> mine{};
        for (std::uint8_t file = 1; file <= 9; ++file) {
            for (std::uint8_t rank = 1; rank <= 9; ++rank) {
                const Square from{file, rank};
                for (const auto& to : kadoka::dynamic_machine::reachable_squares(position, from))
                    mine[static_cast<std::size_t>(position.at(from).color)][kadoka::dynamic_machine::square_index(to)] =
                        true;
            }
        }
        const auto features = kadoka::dynamic_machine::extract_features(position);
        require(mine == features.control, "reachable squares must agree with Core attack detection");
    }
}

/*
{
  "責務": { "test_relation_kinds": "pin・skewer・開き・詰み・歩の構造が要素になることを確かめる" },
  "引数": {},
  "戻り値": []
}
*/
void test_relation_kinds() {
    using kadoka::dynamic_machine::RelationKind;
    const auto count = [](const std::vector<std::uint32_t>& list, RelationKind kind) {
        int total = 0;
        for (const auto item : list)
            total += kadoka::dynamic_machine::relation_kind(item) == kind ? 1 : 0;
        return total;
    };
    const auto features = [](const char* sfen) {
        return kadoka::dynamic_machine::extract_features(Position::from_sfen(sfen)).relations;
    };
    // 香の先に銀、その奥に玉（pin）。飛車に替えると skewer。手前が味方の歩なら開き。
    require(count(features("4k4/9/4s4/9/9/9/9/9/K3L4 b - 1").contact, RelationKind::Pin) == 1, "pin");
    require(count(features("4p4/9/4r4/9/9/9/9/9/K3L3k b - 1").contact, RelationKind::Skewer) == 1, "skewer");
    require(count(features("4k4/9/4s4/9/9/9/4P4/9/K3L4 b - 1").contact, RelationKind::Discovered) >= 1,
            "discovered line");
    // 頭金の詰み。
    require(count(features("4k4/9/4P4/9/9/9/9/9/4K4 b G 1").threat, RelationKind::Mate) == 1, "mate threat");
    const auto start = features("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1");
    require(count(start.structure, RelationKind::Pawn) == 18, "pawn structure");
    require(count(start.structure, RelationKind::OpenFile) == 0, "no open files at the start");
    require(count(start.structure, RelationKind::Shelter) == 6, "three shelter pawns for each king");
}

/*
{
  "責務": { "test_promotion_reuse_and_tags": "成る手で PromotionDelta を再利用し、遷移タグを付けることを確かめる" },
  "引数": {},
  "戻り値": []
}
*/
void test_promotion_reuse_and_tags() {
    const Position position = Position::from_sfen(kPromotionSfen);
    const Move promote = find_move(kadoka::shogi::generate_legal_moves(position), 5, 3, 5, 2, true);
    const BoardDeltaEvaluator evaluator;
    const auto before = kadoka::dynamic_machine::extract_features(position);
    const auto after = kadoka::dynamic_machine::extract_features(position.after_move(promote));
    const auto plain = evaluator.evaluate(before, after);
    const auto reused = evaluator.evaluate_move(position, promote, before, after);
    require(reused.promotion_activity > 0.0, "PromotionDelta must be reused for promotions");
    require(reused.total > plain.total, "promotion activity must add to BoardDelta");

    const auto tags = kadoka::dynamic_machine::transition_tags(position, promote);
    require(std::find(tags.begin(), tags.end(), "promotion") != tags.end(), "promotion tag");
}

/*
{
  "責務": { "test_components_latent_and_report": "成分指定の部品・潜在距離 preset・表示用 JSON を確かめる" },
  "引数": {},
  "戻り値": []
}
*/
void test_components_latent_and_report() {
    using kadoka::dynamic_machine::options_from_components;
    const Position position = Position::from_sfen(kCaptureSfen);
    const std::array<std::string_view, 2> names{"material", "legal_tree"};
    const DynamicMachine custom(options_from_components(names, "weighted_l2"));
    require(custom.name() == kadoka::dynamic_machine::kCustomName, "custom identity");
    const DynamicChoice choice = custom.choose(position);
    const auto& raw = choice.signature;
    const double material = raw.weighted[static_cast<std::size_t>(DeltaComponent::Material)];
    const double legal = raw.weighted[static_cast<std::size_t>(DeltaComponent::LegalMoveSet)];
    require(std::abs(raw.total - std::sqrt(material * material + legal * legal)) < 1e-12, "weighted L2");
    require(choice.ranking.size() == choice.candidates && same_move(choice.ranking.front().move, choice.move),
            "ranking must start with the chosen move");
    const std::array<std::string_view, 2> duplicated{"material", "material"};
    require(throws_invalid_argument([&] { static_cast<void>(options_from_components(duplicated)); }),
            "duplicated component");
    require(throws_invalid_argument([&] { static_cast<void>(options_from_components(names, "cosine")); }),
            "unknown distance");

    auto latent = kadoka::dynamic_machine::reference_options(kadoka::dynamic_machine::kPureLatentStateDeltaName);
    require(throws_invalid_argument([&] { static_cast<void>(DynamicMachine(latent)); }), "encoder is required");
    const Move wanted = kadoka::shogi::generate_legal_moves(position).back();
    const std::string sfen = position.after_move(wanted).to_sfen();
    latent.latent_encoder = [sfen](const Position& target) {
        return std::vector<double>{target.to_sfen() == sfen ? 3.0 : 0.0};
    };
    const DynamicChoice far = DynamicMachine(latent).choose(position);
    require(same_move(far.move, wanted) && far.latent == 3.0, "latent preset must pick the farthest position");

    const std::string json = kadoka::dynamic_machine::detail_report_json(position, far);
    for (const char* key :
         {"\"ranking\"", "\"signature\"", "\"control\"", "\"contact_graph\"", "\"latent_distance\":3", "\"cascade\""})
        require(json.find(key) != std::string::npos, std::string("report key ") + key);
}

int run_all() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests{
        {"start_position_features", test_start_position_features},
        {"side_flip_has_no_delta", test_side_flip_has_no_delta},
        {"capture_components", test_capture_components},
        {"attack_edges_fixture", test_attack_edges_fixture},
        {"check_threat", test_check_threat},
        {"promotion_component", test_promotion_component},
        {"adapter_matches_feature_path", test_adapter_matches_feature_path},
        {"choice_is_argmax_and_deterministic", test_choice_is_argmax_and_deterministic},
        {"tie_break_uses_move_key", test_tie_break_uses_move_key},
        {"search_result_matches_choice", test_search_result_matches_choice},
        {"empty_candidates_throw", test_empty_candidates_throw},
        {"search_without_legal_moves", test_search_without_legal_moves},
        {"strength_guard_restricts_candidates", test_strength_guard_restricts_candidates},
        {"reference_names", test_reference_names},
        {"reference_presets", test_reference_presets},
        {"dynamic_cascade_selector", test_dynamic_cascade_selector},
        {"injected_guard_evaluator", test_injected_guard_evaluator},
        {"invalid_options_throw", test_invalid_options_throw},
        {"dataset_tags", test_dataset_tags},
        {"component_helpers", test_component_helpers},
        {"distance_fixtures", test_distance_fixtures},
        {"cosine_change", test_cosine_change},
        {"latent_distance", test_latent_distance},
        {"dynamic_cascade", test_dynamic_cascade},
        {"dominant_share", test_dominant_share},
        {"distance_invalid_inputs", test_distance_invalid_inputs},
        {"reachable_squares_match_attack", test_reachable_squares_match_attack},
        {"relation_kinds", test_relation_kinds},
        {"promotion_reuse_and_tags", test_promotion_reuse_and_tags},
        {"components_latent_and_report", test_components_latent_and_report},
    };

    int failures = 0;
    for (const auto& [name, test] : tests) {
        try {
            test();
            std::cout << "PASS " << name << '\n';
        } catch (const std::exception& error) {
            ++failures;
            std::cout << "FAIL " << name << ": " << error.what() << '\n';
        }
    }
    std::cout << (tests.size() - static_cast<std::size_t>(failures)) << "/" << tests.size() << " passed\n";
    return failures == 0 ? 0 : 1;
}

} // namespace

int main() {
    return run_all();
}
