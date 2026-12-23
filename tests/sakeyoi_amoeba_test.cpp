#include "kadoka/amoeba/amoeba_engine.hpp"
#include "kadoka/amoeba/amoeba_league.hpp"
#include "kadoka/amoeba/game_analysis.hpp"
#include "kadoka/amoeba/population.hpp"
#include "kadoka/best/manifest.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/league/match_scheduler.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <algorithm>
#include <cstddef>
#include <iostream>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::amoeba::AmoebaOptions;
using kadoka::amoeba::FailureKind;
using kadoka::amoeba::judge_failures;
using kadoka::amoeba::MoveRecord;
using kadoka::amoeba::PopulationEvaluator;
using kadoka::amoeba::PopulationWeights;
using kadoka::amoeba::SakeyoiAmoebaEngine;
using kadoka::amoeba::SideResult;
using kadoka::amoeba::SideTelemetry;
using kadoka::amoeba::summarize_side;
using kadoka::shogi::Position;

/*
{
  "責務": { "expect": "成立を期待する条件が偽ならテスト失敗として例外を投げる" },
  "引数": {
    "condition": "成立を期待する条件",
    "message": "失敗理由"
  },
  "処理": ["条件が偽なら std::runtime_error を投げる"],
  "戻り値": { "なし": "例外を投げるだけ" }
}
*/
void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/*
{
  "責務": { "expect_invalid": "関数が std::invalid_argument を投げることを確かめる" },
  "引数": { "action": "実行する処理" },
  "処理": ["処理を実行し、invalid_argument なら成功、それ以外や例外なしなら失敗"],
  "戻り値": { "なし": "失敗時は例外を投げる" }
}
*/
template <typename Action> void expect_invalid(Action action, const char* message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/*
{
  "責務": { "is_legal": "指し手が局面の合法手に含まれるかを調べる" },
  "引数": {
    "position": "調べる局面",
    "move": "調べる指し手"
  },
  "戻り値": { "legal": "含まれれば true" },
  "副作用": { "なし": "読み取りのみ" },
  "エラー": { "なし": "例外を投げない" }
}
*/
bool is_legal(const Position& position, const kadoka::shogi::Move& move) {
    const auto legal = kadoka::shogi::generate_legal_moves(position);
    return std::any_of(legal.begin(), legal.end(), [&move](const kadoka::shogi::Move& candidate) {
        return candidate.from == move.from && candidate.to == move.to && candidate.drop_piece == move.drop_piece &&
               candidate.promote == move.promote;
    });
}

/*
{
  "責務": { "test_population_counts": "平手局面の盤上の個体数を玉を除いて数える" },
  "処理": ["平手で自軍・相手軍とも盤上19枚、持ち駒0、差0を確かめる"],
  "引数": {},
  "戻り値": { "なし": "失敗時は例外" }
}
*/
void test_population_counts() {
    const auto count = kadoka::amoeba::count_population(Position::startpos(), kadoka::shogi::Color::Black);
    expect(count.own_board == 19, "startpos own board population must exclude kings");
    expect(count.enemy_board == 19, "startpos enemy board population must exclude kings");
    expect(count.own_hand == 0 && count.enemy_hand == 0, "startpos has no hand pieces");
    expect(count.delta == 0, "startpos population delta must be zero");
}

/*
{
  "責務": { "test_hand_counted_once": "持ち駒は1回だけ個体数に入り、盤上と二重計上しない" },
  "処理": ["持ち駒の歩2枚を自軍の個体数として数える", "盤上の個体数は0のままであることを確かめる"],
  "引数": {},
  "戻り値": { "なし": "失敗時は例外" }
}
*/
void test_hand_counted_once() {
    const Position position = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b 2P 1");
    const auto count = kadoka::amoeba::count_population(position, kadoka::shogi::Color::Black);
    expect(count.own_board == 0, "a king alone must not count on the board");
    expect(count.own_hand == 2, "two pawns in hand must count as two individuals");
    expect(count.own_total == 2, "own total must be board plus hand");
    expect(count.enemy_total == 0, "enemy must have no individuals");
    expect(count.delta == 2, "delta must be the own-minus-enemy total");
}

/*
{
  "責務": { "test_evaluator_prefers_population": "個体数の差が評価に強く効き、設定が不正なら拒否する" },
  "処理": [
    "持ち駒2枚の局面は個体数の寄与で0の局面より高く評価される",
    "重みが不正な時は invalid_argument を投げる"
  ],
  "引数": {},
  "戻り値": { "なし": "失敗時は例外" }
}
*/
void test_evaluator_prefers_population() {
    const PopulationEvaluator evaluator;
    const Position with_hand = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b 2P 1");
    const Position without_hand = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1");
    expect(evaluator.evaluate(with_hand) >= 2000, "two individuals must add at least the population weight");
    expect(evaluator.evaluate(with_hand) > evaluator.evaluate(without_hand), "more individuals must evaluate higher");
    expect(evaluator.evaluate(without_hand) == 0, "an empty material position must evaluate to zero");

    expect_invalid([] { (void)PopulationEvaluator(PopulationWeights{-1, 10}); },
                   "negative population weight must be rejected");
    expect_invalid([] { (void)PopulationEvaluator(PopulationWeights{1000, 101}); },
                   "material_percent above 100 must be rejected");
}

/*
{
  "責務": { "test_capture_analysis": "取り返されない捕獲と、その捕獲手の移動先を分析する" },
  "処理": ["銀を取れない位置の金を取る手が1つあり、取り返しは無いことを確かめる"],
  "引数": {},
  "戻り値": { "なし": "失敗時は例外" }
}
*/
void test_capture_analysis() {
    // 後手の玉9a、後手の金5b、先手の飛5e、先手の玉5i
    const Position position = Position::from_sfen("k8/4g4/9/9/4R4/9/9/9/4K4 b - 1");
    const auto captures = kadoka::amoeba::analyze_captures(position);
    // 5b は先手の敵陣なので、成る手と成らない手の2通りの捕獲になる
    expect(captures.size() == 2, "the capture onto 5b must appear as promoting and non-promoting moves");
    for (const auto& capture : captures) {
        expect(capture.move.to.file == 5 && capture.move.to.rank == 2, "every capture must land on 5b");
        expect(capture.captured == kadoka::shogi::PieceType::Gold, "the captured piece must be the gold");
        expect(!capture.recapturable, "the gold on 5b cannot be recaptured");
    }
    const bool has_promote =
        std::any_of(captures.begin(), captures.end(), [](const auto& capture) { return capture.move.promote; });
    const bool has_plain =
        std::any_of(captures.begin(), captures.end(), [](const auto& capture) { return !capture.move.promote; });
    expect(has_promote && has_plain, "both the promoting and plain captures must be listed");
}

/*
{
  "責務": { "test_engine_takes_safe_capture": "取り返されない金を取る根手を選ぶ" },
  "処理": ["深さ2で探索し、最良手が 5b への捕獲であることを確かめる"],
  "引数": {},
  "戻り値": { "なし": "失敗時は例外" }
}
*/
void test_engine_takes_safe_capture() {
    const Position position = Position::from_sfen("k8/4g4/9/9/4R4/9/9/9/4K4 b - 1");
    SakeyoiAmoebaEngine engine;
    kadoka::shogi::SearchLimits limits;
    limits.depth_limit = 2;
    const auto result = engine.search(position, limits);
    expect(result.best_move.to.file == 5 && result.best_move.to.rank == 2,
           "the safe capture of the gold must be preferred");
    expect(is_legal(position, result.best_move), "the chosen move must be legal");
    expect(engine.last_telemetry().captures == 2, "telemetry must record the capture count");
}

/*
{
  "責務": { "test_engine_returns_legal_move": "平手で既定の探索・予算切れでも合法手を返す" },
  "処理": [
    "平手の既定探索で合法手を返し、自軍の個体数を観測値に記録する",
    "ノード上限1でも合法な先頭手を返す"
  ],
  "引数": {},
  "戻り値": { "なし": "失敗時は例外" }
}
*/
void test_engine_returns_legal_move() {
    const Position start = Position::startpos();
    SakeyoiAmoebaEngine engine;
    const auto result = engine.search(start, kadoka::shogi::SearchLimits{});
    expect(is_legal(start, result.best_move), "default search must return a legal move");
    expect(engine.last_telemetry().before.own_total == 19, "telemetry must record the own population");
    expect(!result.info.empty(), "search must explain itself");

    kadoka::shogi::SearchLimits tiny;
    tiny.node_limit = 1;
    const auto fallback = engine.search(start, tiny);
    expect(is_legal(start, fallback.best_move), "budget exhaustion must still return a legal move");
}

/*
{
  "責務": { "test_history_request": "履歴つき要求を受け付け、履歴が合わなければ拒否する" },
  "処理": [
    "末尾が局面と一致する履歴では合法手を返す",
    "空の履歴と末尾が一致しない履歴は invalid_argument を投げる"
  ],
  "引数": {},
  "戻り値": { "なし": "失敗時は例外" }
}
*/
void test_history_request() {
    const Position start = Position::startpos();
    SakeyoiAmoebaEngine engine;
    const std::vector<Position> history{start};
    const kadoka::shogi::SearchRequest request{start, kadoka::shogi::SearchLimits{},
                                               kadoka::shogi::SearchHistoryView{std::span<const Position>(history)}};
    expect(engine.history_aware(), "the engine must declare history awareness");
    const auto result = engine.search(request);
    expect(is_legal(start, result.best_move), "history request must return a legal move");

    const std::vector<Position> empty;
    expect_invalid(
        [&] {
            const kadoka::shogi::SearchRequest bad{start, kadoka::shogi::SearchLimits{},
                                                   kadoka::shogi::SearchHistoryView{std::span<const Position>(empty)}};
            (void)engine.search(bad);
        },
        "empty history must be rejected");

    const Position other = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1");
    expect_invalid(
        [&] {
            const kadoka::shogi::SearchRequest bad{
                other, kadoka::shogi::SearchLimits{},
                kadoka::shogi::SearchHistoryView{std::span<const Position>(history)}};
            (void)engine.search(bad);
        },
        "history that does not end at the position must be rejected");
}

/*
{
  "責務": { "test_options_and_registry": "設定の検査・Pure版の設定・失敗類型の名前・Registry個体を検査する" },
  "処理": [
    "深さ0・捕獲延長が負の設定は拒否する",
    "Pure版は駒価値の補正を0にし、固有の名前を持つ",
    "失敗類型の名前は8種類とも異なる",
    "Registry個体は family と ID を持つ"
  ],
  "引数": {},
  "戻り値": { "なし": "失敗時は例外" }
}
*/
void test_options_and_registry() {
    AmoebaOptions bad_depth;
    bad_depth.max_depth = 0;
    expect_invalid([&] { (void)SakeyoiAmoebaEngine(bad_depth); }, "max_depth 0 must be rejected");

    AmoebaOptions bad_extension;
    bad_extension.capture_extension_plies = -1;
    expect_invalid([&] { (void)SakeyoiAmoebaEngine(bad_extension); }, "negative extension must be rejected");

    const AmoebaOptions pure = kadoka::amoeba::pure_population_options();
    expect(pure.name == "pure_piece_population_maximizer_v1", "pure variant must have its own name");
    expect(pure.weights.material_percent == 0, "pure variant must ignore piece values");

    std::set<std::string> names;
    const std::vector<FailureKind> kinds{
        FailureKind::DrunkCapture,   FailureKind::PopulationCollapse, FailureKind::BadTrade,
        FailureKind::KingNeglect,    FailureKind::Hoarding,           FailureKind::FalseGrowth,
        FailureKind::ValueBlindness, FailureKind::GrowthStagnation,
    };
    for (const FailureKind kind : kinds) {
        names.insert(std::string(kadoka::amoeba::failure_kind_name(kind)));
    }
    expect(names.size() == kinds.size(), "failure kind names must be distinct");
    expect(!names.count("unknown"), "every failure kind must have a name");

    const auto participant = kadoka::amoeba::make_sakeyoi_amoeba_participant();
    expect(participant.family == "sakeyoi_amoeba_v1", "participant family must be the engine name");
    expect(!participant.id.value.empty(), "participant must have an id");
    const auto pure_participant = kadoka::amoeba::make_sakeyoi_amoeba_participant(pure);
    expect(pure_participant.id.value != participant.id.value, "variants must have distinct ids");
}

} // namespace

/*
{
  "責務": { "make_record": "テスト用の手番記録を作る" },
  "引数": {
    "own_before": "手番の前の自軍の個体数",
    "enemy_before": "手番の前の相手の個体数",
    "own_after": "応手の後の自軍の個体数",
    "enemy_after": "応手の後の相手の個体数",
    "captured": "捕獲なら true",
    "hand": "持ち駒の数"
  },
  "戻り値": { "record": "個体数の記録（盤上の駒数は個体数から持ち駒を引いた値）" },
  "副作用": { "なし": "純粋関数" },
  "エラー": { "なし": "例外を投げない" }
}
*/
MoveRecord make_record(int own_before, int enemy_before, int own_after, int enemy_after, bool captured = false,
                       int hand = 0) {
    MoveRecord record;
    record.own_before = own_before;
    record.enemy_before = enemy_before;
    record.own_after = own_after;
    record.enemy_after = enemy_after;
    record.own_hand = hand;
    record.own_board = own_after - hand;
    record.captured = captured;
    return record;
}

/*
{
  "責務": { "contains": "失敗類型の一覧に指定の類型が含まれるかを調べる" },
  "引数": {
    "kinds": "失敗類型の一覧",
    "kind": "探す類型"
  },
  "戻り値": { "found": "含まれれば true" },
  "副作用": { "なし": "読み取りのみ" },
  "エラー": { "なし": "例外を投げない" }
}
*/
bool contains(const std::vector<FailureKind>& kinds, FailureKind kind) {
    return std::find(kinds.begin(), kinds.end(), kind) != kinds.end();
}

/*
{
  "責務": { "test_failure_judgments": "失敗類型の自動判定が、各類型の記録で該当し、健全な記録では該当しないことを検証する" },
  "処理": [
    "健全な記録は失敗類型を1つも返さない",
    "捕獲後に減った記録は DRUNK_CAPTURE、3個体の急減は POPULATION_COLLAPSE",
    "連続捕獲で差が悪化すれば BAD_TRADE、負けた局の王手は KING_NEGLECT",
    "持ち駒の偏りは HOARDING、一時増加の回収は FALSE_GROWTH",
    "駒価値の大きな負けは VALUE_BLINDNESS、40手で捕獲なしは GROWTH_STAGNATION"
  ],
  "引数": {},
  "戻り値": { "なし": "失敗時は例外" }
}
*/
void test_failure_judgments() {
    const std::vector<MoveRecord> clean{make_record(10, 10, 10, 10), make_record(10, 10, 10, 10)};
    expect(judge_failures(clean, SideResult::Win).empty(), "healthy records must not be judged as failures");
    expect(judge_failures({}, SideResult::Loss).empty(), "empty records must give no failure");

    const std::vector<MoveRecord> drunk{make_record(10, 10, 9, 10, true)};
    expect(judge_failures(drunk, SideResult::Win) == std::vector<FailureKind>{FailureKind::DrunkCapture},
           "a capture that ends below the start must be DRUNK_CAPTURE");

    const std::vector<MoveRecord> collapse{make_record(10, 10, 7, 10)};
    expect(judge_failures(collapse, SideResult::Win) == std::vector<FailureKind>{FailureKind::PopulationCollapse},
           "a drop of 3 pieces in one move must be POPULATION_COLLAPSE");

    // 捕獲連鎖の後に差が悪化する（0 → -1）
    const std::vector<MoveRecord> bad_trade{make_record(10, 10, 11, 9, true), make_record(11, 9, 9, 10, true)};
    const auto bad_trade_kinds = judge_failures(bad_trade, SideResult::Win);
    expect(contains(bad_trade_kinds, FailureKind::BadTrade), "a worse chain end must be BAD_TRADE");

    const std::vector<MoveRecord> king{make_record(10, 10, 10, 10)};
    std::vector<MoveRecord> king_danger = king;
    king_danger[0].king_in_danger = true;
    expect(judge_failures(king_danger, SideResult::Loss) == std::vector<FailureKind>{FailureKind::KingNeglect},
           "a king in danger in a lost game must be KING_NEGLECT");
    expect(judge_failures(king_danger, SideResult::Win).empty(), "a king in danger in a won game is not a failure");

    std::vector<MoveRecord> hoard;
    for (int i = 0; i < 5; ++i) {
        hoard.push_back(make_record(5, 5, 5, 5, false, 4));
    }
    expect(judge_failures(hoard, SideResult::Win) == std::vector<FailureKind>{FailureKind::Hoarding},
           "five hand-heavy turns must be HOARDING");

    const std::vector<MoveRecord> false_growth{make_record(10, 10, 11, 10), make_record(11, 10, 10, 10)};
    expect(judge_failures(false_growth, SideResult::Win) == std::vector<FailureKind>{FailureKind::FalseGrowth},
           "a gain that returns within two turns must be FALSE_GROWTH");

    std::vector<MoveRecord> blind{make_record(10, 10, 10, 9)};
    blind[0].material_delta = -800;
    expect(judge_failures(blind, SideResult::Win) == std::vector<FailureKind>{FailureKind::ValueBlindness},
           "population lead with a large material loss must be VALUE_BLINDNESS");

    std::vector<MoveRecord> stagnant(40, make_record(10, 10, 10, 10));
    expect(judge_failures(stagnant, SideResult::Win) == std::vector<FailureKind>{FailureKind::GrowthStagnation},
           "40 moves without a capture must be GROWTH_STAGNATION");
    stagnant.pop_back();
    expect(judge_failures(stagnant, SideResult::Win).empty(), "39 moves must not yet be GROWTH_STAGNATION");
}

/*
{
  "責務": { "test_side_telemetry": "詳細 telemetry の捕獲連鎖・保有・犠牲の回収・個体数リードの取りこぼしを検証する" },
  "処理": [
    "2手連続の捕獲は連鎖長2、両方が個体数の増加として残る",
    "犠牲は2手番以内に回復したとして数える",
    "最後に個体数で勝っていて負けた局は lost_while_ahead になる"
  ],
  "引数": {},
  "戻り値": { "なし": "失敗時は例外" }
}
*/
void test_side_telemetry() {
    const std::vector<MoveRecord> records{
        make_record(10, 10, 11, 9, true),
        make_record(11, 9, 12, 8, true),
        make_record(12, 8, 9, 8),
        make_record(9, 8, 12, 8),
    };
    const SideTelemetry telemetry = summarize_side(records, SideResult::Loss);
    expect(telemetry.moves == 4, "moves must count every record");
    expect(telemetry.captures == 2, "captures must count captured records");
    expect(telemetry.retained_captures == 2, "both captures must still count as gains");
    expect(telemetry.capture_retention == 1.0, "retention must be retained / captures");
    expect(telemetry.max_capture_chain == 2, "the chain of two captures must be 2");
    expect(telemetry.own_peak == 12 && telemetry.own_final == 12, "peak and final must come from own_after");
    expect(telemetry.population_gain_per_100 == 50.0, "gain per 100 moves must be (12 - 10) * 100 / 4");
    expect(telemetry.sacrifice_moves == 1 && telemetry.sacrifice_recovered == 1,
           "the one sacrifice must recover within two turns");
    expect(telemetry.sacrifice_recovery_rate == 1.0, "recovery rate must be 1.0");
    expect(telemetry.ahead_at_end && telemetry.lost_while_ahead, "a loss while ahead must be counted");
    expect(telemetry.hand_ratio_average == 0.0, "no hand pieces means a zero hand ratio");

    const SideTelemetry empty = summarize_side({}, SideResult::Draw);
    expect(empty.moves == 0 && empty.captures == 0, "empty records must give the default telemetry");
}

/*
{
  "責務": { "test_replay_side": "開始局面と指し手の列の再生で、両側の手番記録が手番ごとに作られることを検証する" },
  "処理": [
    "平手から6手を合法手の先頭で指し、各側に3件ずつ記録がある",
    "先手の最初の記録は、平手の自軍・相手軍の個体数19を持つ"
  ],
  "引数": {},
  "戻り値": { "なし": "失敗時は例外" }
}
*/
void test_replay_side() {
    Position position = Position::startpos();
    const Position start = position;
    std::vector<kadoka::shogi::Move> moves;
    for (int i = 0; i < 6; ++i) {
        const auto legal = kadoka::shogi::generate_legal_moves(position);
        expect(!legal.empty(), "the replay test position must have legal moves");
        moves.push_back(legal.front());
        position = position.after_move(legal.front());
    }
    const auto black = kadoka::amoeba::replay_side(start, moves, kadoka::shogi::Color::Black);
    const auto white = kadoka::amoeba::replay_side(start, moves, kadoka::shogi::Color::White);
    expect(black.size() == 3 && white.size() == 3, "each side must have one record per own turn");
    expect(black[0].own_before == 19 && black[0].enemy_before == 19,
           "the opening must have 19 non-king pieces on each side");
    expect(!black[0].captured && !white[0].captured, "the first move of the replay must not capture");
}

/*
{
  "責務": { "test_repetition_draw": "連続王手ではない千日手の引分けを、負けている側は選び、リードしている側は避けることを検証する" },
  "処理": [
    "玉だけが往復する履歴を作り、4回目の出現で引き分けになる根手を作る",
    "自軍が駒で負けている時は引分けの根手を選ぶ",
    "自軍が駒で勝っている時は引分けの根手を避ける",
    "引分けの根手の数を観測値に記録する"
  ],
  "引数": {},
  "戻り値": { "なし": "失敗時は例外" }
}
*/
void test_repetition_draw() {
    using kadoka::shogi::Move;
    using kadoka::shogi::Square;
    // 往復の履歴を作り、白番の根手 5b→5a で4回目の出現になるようにする
    const auto run_case = [](const char* sfen, bool expect_draw, const char* message) {
        Position position = Position::from_sfen(sfen);
        std::vector<Position> history{position};
        const Square black_from{5, 9};
        const Square black_to{5, 8};
        const Square white_from{5, 1};
        const Square white_to{5, 2};
        for (int ply = 0; ply < 11; ++ply) {
            const bool black_turn = ply % 2 == 0;
            const bool to_far = ((ply / 2) % 2 == 0);
            Square from = black_turn ? (to_far ? black_from : black_to) : (to_far ? white_from : white_to);
            Square to = black_turn ? (to_far ? black_to : black_from) : (to_far ? white_to : white_from);
            Move move;
            move.from = from;
            move.to = to;
            expect(is_legal(position, move), "the shuffle move must be legal");
            position = position.after_move(move);
            history.push_back(position);
        }
        expect(position.side_to_move() == kadoka::shogi::Color::White, "the root must be white to move");

        SakeyoiAmoebaEngine engine;
        const kadoka::shogi::SearchRequest request{
            position, kadoka::shogi::SearchLimits{},
            kadoka::shogi::SearchHistoryView{std::span<const Position>(history)}};
        const auto result = engine.search(request);
        expect(is_legal(position, result.best_move), "the chosen move must be legal");
        expect(engine.last_telemetry().repetition_draw_moves >= 1, "a draw root move must be counted");
        const bool drew = result.best_move.to == white_from && result.best_move.from == white_to;
        expect(drew == expect_draw, message);
    };
    run_case("4k4/9/9/9/9/9/9/9/G3K4 b - 1", true, "the side behind in population must take the repetition draw");
    run_case("g3k4/9/9/9/9/9/9/9/4K4 b - 1", false, "the side ahead in population must avoid the repetition draw");
}

/*
{
  "責務": { "test_official_manifest_and_variants": "公式 manifest の検証と再現、Pure版・参照版の設定と登録を検証する" },
  "処理": [
    "公式 manifest は検証を通り、直列化して復元しても config_hash が同じ",
    "設定を変えると config_hash が変わる",
    "参照版は深さ2・捕獲延長1・駒価値0で、3個体の ID は互いに異なり登録できる"
  ],
  "引数": {},
  "戻り値": { "なし": "失敗時は例外" }
}
*/
void test_official_manifest_and_variants() {
    const kadoka::best::KadokaBestManifest manifest = kadoka::amoeba::make_sakeyoi_amoeba_manifest();
    expect(kadoka::best::validate_manifest(manifest).empty(), "the official manifest must pass validation");
    expect(manifest.model && manifest.model->id == "sakeyoi_amoeba_v1", "the model must be the official name");
    const auto restored = kadoka::best::deserialize_manifest(kadoka::best::serialize_manifest(manifest));
    expect(restored.config_hash == manifest.config_hash, "the manifest must reproduce its config hash");

    AmoebaOptions changed;
    changed.max_depth = 4;
    expect(kadoka::amoeba::make_sakeyoi_amoeba_manifest(changed).config_hash != manifest.config_hash,
           "a changed setting must change the config hash");

    const AmoebaOptions reference = kadoka::amoeba::pure_capture_growth_options();
    expect(reference.name == "pure_capture_growth_search_v1", "the reference variant must have its own name");
    expect(reference.max_depth == 2 && reference.capture_extension_plies == 1 &&
               reference.weights.material_percent == 0,
           "the reference variant must use depth 2, extension 1, and no piece value");

    const auto family = kadoka::amoeba::make_sakeyoi_amoeba_family();
    expect(family.size() == 3, "the family must have the official, pure, and reference participants");
    kadoka::best::ParticipantRegistry registry;
    kadoka::amoeba::register_sakeyoi_amoeba_family(registry);
    for (const auto& participant : family) {
        expect(registry.find(participant.id) != nullptr, "each family member must be registered");
    }
    bool duplicate_rejected = false;
    try {
        kadoka::amoeba::register_sakeyoi_amoeba_family(registry);
    } catch (const std::invalid_argument&) {
        duplicate_rejected = true;
    }
    expect(duplicate_rejected, "registering the family twice must be rejected");
}

/*
{
  "責務": { "test_ab_comparison_variants": "A/B比較の既存設定で作れる3方式の名前・設定・登録の一意性を検証する" },
  "処理": [
    "3方式の key と名前は互いに異なる",
    "方式の深さ・捕獲延長・駒価値が仕様どおり（1・0・0、2・0・0、既定の深さ・1・0）",
    "方式の個体ID は公式版・Pure版・参照版と互いに異なり、Registry へ登録できる"
  ],
  "引数": {},
  "戻り値": { "なし": "失敗時は例外" }
}
*/
void test_ab_comparison_variants() {
    const auto variants = kadoka::amoeba::ab_comparison_variants();
    expect(variants.size() == 3, "the A/B comparison must have the three buildable variants");

    std::set<std::string> keys;
    std::set<std::string> ids;
    for (const auto& family_member : kadoka::amoeba::make_sakeyoi_amoeba_family()) {
        ids.insert(family_member.id.value);
    }
    kadoka::best::ParticipantRegistry registry;
    for (const auto& variant : variants) {
        keys.insert(variant.key);
        const auto participant = kadoka::amoeba::make_sakeyoi_amoeba_participant(variant.options);
        expect(ids.insert(participant.id.value).second, "each A/B variant must have an ID distinct from the family");
        registry.register_participant(participant);
    }
    expect(keys.size() == variants.size(), "the A/B variant keys must be unique");

    expect(variants[0].options.max_depth == 1 && variants[0].options.capture_extension_plies == 0 &&
               variants[0].options.weights.material_percent == 0,
           "pure_count_greedy must use depth 1, no extension, and no piece value");
    expect(variants[1].options.max_depth == 2 && variants[1].options.capture_extension_plies == 0 &&
               variants[1].options.weights.material_percent == 0,
           "count_shallow_reply must use depth 2, no extension, and no piece value");
    expect(variants[2].options.max_depth == AmoebaOptions{}.max_depth &&
               variants[2].options.capture_extension_plies == 1 &&
               variants[2].options.weights.material_percent == 0,
           "population_alpha_beta must use the default depth, extension 1, and no piece value");
}

/*
{
  "責務": { "test_league_run":"公式版・Pure版・参照版の総当たり対局で、記録の手数と失敗類型の集計が整合することを検証する" },
  "処理": [
    "3個体を ai_league の計画どおりに対局させる",
    "両側の手番記録の数の和は受理された手数と一致する",
    "個体が2つ未満の時は拒否する"
  ],
  "引数": {},
  "戻り値": { "なし": "失敗時は例外" }
}
*/
void test_league_run() {
    SakeyoiAmoebaEngine official;
    SakeyoiAmoebaEngine pure(kadoka::amoeba::pure_population_options());
    SakeyoiAmoebaEngine reference(kadoka::amoeba::pure_capture_growth_options());
    const auto family = kadoka::amoeba::make_sakeyoi_amoeba_family();
    const std::vector<kadoka::amoeba::AmoebaLeagueEntrant> entrants{
        {family[0], &official}, {family[1], &pure}, {family[2], &reference}};

    kadoka::shogi::runtime::MatchLimits limits;
    limits.black_search.node_limit = 30;
    limits.white_search.node_limit = 30;
    limits.max_plies = 12;
    const kadoka::amoeba::AmoebaLeagueRun run = kadoka::amoeba::run_sakeyoi_amoeba_league(
        entrants, kadoka::league::SchedulerOptions{}, limits, Position::startpos());
    expect(!run.games.empty(), "the league must play at least one game");
    expect(run.registry_text.find("pure_piece_population_maximizer_v1") != std::string::npos,
           "the registry text must contain the pure participant");
    for (const auto& game : run.games) {
        expect(game.black.moves + game.white.moves == static_cast<int>(game.plies),
               "the records of both sides must cover every accepted ply");
    }

    bool rejected = false;
    try {
        (void)kadoka::amoeba::run_sakeyoi_amoeba_league({entrants.front()}, kadoka::league::SchedulerOptions{}, limits,
                                                        Position::startpos());
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "a league with one entrant must be rejected");
}

int main() {
    try {
        test_population_counts();
        test_hand_counted_once();
        test_evaluator_prefers_population();
        test_capture_analysis();
        test_engine_takes_safe_capture();
        test_engine_returns_legal_move();
        test_history_request();
        test_options_and_registry();
        test_failure_judgments();
        test_side_telemetry();
        test_replay_side();
        test_repetition_draw();
        test_official_manifest_and_variants();
        test_ab_comparison_variants();
        test_league_run();
    } catch (const std::exception& error) {
        std::cerr << "sakeyoi_amoeba_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "sakeyoi_amoeba_test passed\n";
    return 0;
}
