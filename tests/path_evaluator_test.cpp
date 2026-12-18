#include "kadoka/ai_package/path_evaluator.hpp"
#include "kadoka/ai_package/path_history.hpp"

#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace kadoka::shogi::ai_package;

namespace {

constexpr const char* kStartSfen = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";
constexpr const char* kAfterFirstMove = "lnsgkgsnl/1r5b1/ppppppppp/9/9/2P6/PP1PPPPPP/1B5R1/LNSGKGSNL w - 2";

/*
{
  "責務": "check: Release buildでも検証を省略せず失敗を報告する",
  "引数": "condition: 検証結果",
  "エラー": "falseならstd::runtime_error"
}
*/
void check(bool condition) {
    if (!condition) {
        throw std::runtime_error("path-evaluator check failed");
    }
}

/*
{
  "責務": "assert_invalid: 不正な入力がinvalid_argumentで拒否されることを確認する",
  "引数": "callback: 不正入力を実行する関数",
  "エラー": "拒否されなければstd::runtime_error"
}
*/
template <class Callback> void assert_invalid(Callback&& callback) {
    bool rejected = false;
    try {
        callback();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected);
}

/*
{
  "責務": "order_of: 順位付き結果から着手の並びを取り出す",
  "引数": "result: 評価結果",
  "戻り値": "USI着手の順序"
}
*/
std::vector<std::string> order_of(const EvaluationResult& result) {
    std::vector<std::string> order;
    for (const CandidateScore& entry : result.ranked) {
        order.push_back(entry.move_usi);
    }
    return order;
}

/*
{
  "責務": "test_fallback_on_empty_model: 空モデルでは入力順・評価値0の退避評価になることを確認する",
  "処理": "1: 空の表で評価する 2: 退避利用フラグと入力順を確認する",
  "エラー": "想定と違えば std::runtime_error"
}
*/
void test_fallback_on_empty_model() {
    FullMovePathHistory history(kStartSfen);
    const TableCandidateEvaluator evaluator(MoveScoreTable{});
    EvaluationRequest request{kStartSfen, &history, {"7g7f", "2g2f", "1g1f"}};
    const EvaluationResult result = evaluator.evaluate(request);
    check(result.used_fallback);
    check((order_of(result) == std::vector<std::string>{"7g7f", "2g2f", "1g1f"}));
    for (const CandidateScore& entry : result.ranked) {
        check(entry.score == 0.0);
    }
}

/*
{
  "責務": "test_table_ranking: 評価表の大きい順に候補が並ぶことを確認する",
  "処理": "1: 2手の評価値を持つ表で評価する 2: 高い評価値が先頭に来ることを確認する",
  "エラー": "想定と違えば std::runtime_error"
}
*/
void test_table_ranking() {
    FullMovePathHistory history(kStartSfen);
    const TableCandidateEvaluator evaluator(MoveScoreTable{{"7g7f", 0.5}, {"2g2f", 0.9}});
    EvaluationRequest request{kStartSfen, &history, {"7g7f", "2g2f", "1g1f"}};
    const EvaluationResult result = evaluator.evaluate(request);
    check(!result.used_fallback);
    check((order_of(result) == std::vector<std::string>{"2g2f", "7g7f", "1g1f"}));
    check(result.ranked[0].score == 0.9);
}

/*
{
  "責務": "test_stable_ties: 同点の候補は入力順を保つことを確認する",
  "処理": "1: 表に無い候補を同点0として並べる 2: 入力順が保たれることを確認する",
  "エラー": "想定と違えば std::runtime_error"
}
*/
void test_stable_ties() {
    FullMovePathHistory history(kStartSfen);
    const TableCandidateEvaluator evaluator(MoveScoreTable{{"7g7f", 0.1}});
    EvaluationRequest request{kStartSfen, &history, {"2g2f", "1g1f", "7g7f"}};
    const EvaluationResult result = evaluator.evaluate(request);
    check((order_of(result) == std::vector<std::string>{"7g7f", "2g2f", "1g1f"}));
}

/*
{
  "責務": "test_path_input_reaches_hook: 経路履歴が加点の差し込み口に渡ることを確認する",
  "処理": "1: 1手進めた履歴を用意する 2: 履歴の着手数を見る加点で順位が変わることを確認する",
  "エラー": "想定と違えば std::runtime_error"
}
*/
void test_path_input_reaches_hook() {
    FullMovePathHistory history(kStartSfen);
    history.record("7g7f", kAfterFirstMove);
    const auto hook = [](const PathHistory& path, std::string_view move_usi) {
        return (path.moves_usi().size() == 1 && move_usi == "2c2d") ? 1.0 : 0.0;
    };
    const TableCandidateEvaluator evaluator(MoveScoreTable{{"3c3d", 0.2}}, hook);
    EvaluationRequest request{kAfterFirstMove, &history, {"3c3d", "2c2d"}};
    const EvaluationResult result = evaluator.evaluate(request);
    check((order_of(result) == std::vector<std::string>{"2c2d", "3c3d"}));
    check(result.ranked[0].score == 1.0);
}

/*
{
  "責務": "test_fallback_ignores_hook: 退避評価では経路加点を使わないことを確認する",
  "処理": "1: 加点を持つ空の表で評価する 2: 評価値が0のまま入力順になることを確認する",
  "エラー": "想定と違えば std::runtime_error"
}
*/
void test_fallback_ignores_hook() {
    FullMovePathHistory history(kStartSfen);
    const auto hook = [](const PathHistory&, std::string_view) { return 5.0; };
    const TableCandidateEvaluator evaluator(MoveScoreTable{}, hook);
    EvaluationRequest request{kStartSfen, &history, {"1g1f", "2g2f"}};
    const EvaluationResult result = evaluator.evaluate(request);
    check(result.used_fallback);
    check((order_of(result) == std::vector<std::string>{"1g1f", "2g2f"}));
    check(result.ranked[0].score == 0.0);
}

/*
{
  "責務": "test_invalid_inputs_are_rejected: 局面・履歴・候補手の不整合を拒否することを確認する",
  "処理": "1: 履歴の無い入力 2: 局面と履歴の不一致 3: 違法な候補手 4: 重複した候補手 を拒否する",
  "エラー": "拒否されなければ std::runtime_error"
}
*/
void test_invalid_inputs_are_rejected() {
    FullMovePathHistory history(kStartSfen);
    const TableCandidateEvaluator evaluator(MoveScoreTable{{"7g7f", 0.1}});

    assert_invalid([&] { evaluator.evaluate(EvaluationRequest{kStartSfen, nullptr, {"7g7f"}}); });
    assert_invalid([&] { evaluator.evaluate(EvaluationRequest{kAfterFirstMove, &history, {"7g7f"}}); });
    assert_invalid([&] { evaluator.evaluate(EvaluationRequest{kStartSfen, &history, {"5e5d"}}); });
    assert_invalid([&] { evaluator.evaluate(EvaluationRequest{kStartSfen, &history, {"7g7f", "7g7f"}}); });
}

/*
{
  "責務": "test_recent_move_hook: 直近着手と同じ候補だけに設定の加点が付くことを確認する",
  "処理": "1: 2手進めた履歴で窓の内外の候補を比べる 2: 窓が0なら加点が無いことを確かめる",
  "エラー": "想定と違えば std::runtime_error"
}
*/
void test_recent_move_hook() {
    FullMovePathHistory history(kStartSfen);
    history.record("7g7f", kAfterFirstMove);
    const auto hook = make_recent_move_hook(RecentMoveHookSettings{1, -0.5});
    check(hook(history, "7g7f") == -0.5);
    check(hook(history, "2g2f") == 0.0);
    const auto disabled = make_recent_move_hook(RecentMoveHookSettings{0, -0.5});
    check(disabled(history, "7g7f") == 0.0);
}

/*
{
  "責務": "test_adoption_requires_path_gain: 経路寄与の改善・棋力の許容・既存制約をすべて満たす時だけ採用することを確認する",
  "処理": "1: 経路寄与だけ改善した候補を採用する 2: 勝率だけ改善した候補を採用しない 3: 制約違反を採用しない 4: 棋力低下が許容を超えると採用しない",
  "エラー": "想定と違えば std::runtime_error"
}
*/
void test_adoption_requires_path_gain() {
    const AdoptionMetrics baseline{0.5, 0.5, true};
    const AdoptionThresholds thresholds{0.01, 0.02}; // #57 仮値: 実測前の閾値
    check(is_adopted(baseline, AdoptionMetrics{0.6, 0.5, true}, thresholds));
    check(!is_adopted(baseline, AdoptionMetrics{0.5, 0.9, true}, thresholds));
    check(!is_adopted(baseline, AdoptionMetrics{0.6, 0.5, false}, thresholds));
    check(!is_adopted(baseline, AdoptionMetrics{0.6, 0.4, true}, thresholds));
}

} // namespace

int main() {
    test_fallback_on_empty_model();
    test_table_ranking();
    test_stable_ties();
    test_path_input_reaches_hook();
    test_fallback_ignores_hook();
    test_invalid_inputs_are_rejected();
    test_recent_move_hook();
    test_adoption_requires_path_gain();
    return 0;
}
