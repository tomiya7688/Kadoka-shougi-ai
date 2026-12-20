#include "kadoka/amoeba/amoeba_engine.hpp"
#include "kadoka/amoeba/population.hpp"
#include "kadoka/movegen.hpp"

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
using kadoka::amoeba::PopulationEvaluator;
using kadoka::amoeba::PopulationWeights;
using kadoka::amoeba::SakeyoiAmoebaEngine;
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
    } catch (const std::exception& error) {
        std::cerr << "sakeyoi_amoeba_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "sakeyoi_amoeba_test passed\n";
    return 0;
}
