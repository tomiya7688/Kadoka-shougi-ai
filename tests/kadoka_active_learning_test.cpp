#include "kadoka/reevaluation/active_learning.hpp"
#include "kadoka/reevaluation/shogi_relabel_bridge.hpp"
#include "kadoka/usi.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace kadoka::reevaluation;
namespace relabel = kadoka::relabel;

/* {
  "責務": "条件が偽なら失敗を送出する",
  "処理": ["1: 偽なら例外を送出する"],
  "引数": {"condition": "条件", "message": "失敗時の説明"},
  "戻り値": "なし"
} */
void require(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "関数がstd::invalid_argumentを送出することを確かめる",
  "処理": ["1: 呼び出して例外の型を確かめる"],
  "引数": {"fn": "検証する処理", "message": "失敗時の説明"},
  "戻り値": "なし"
} */
template <typename Fn> void expect_invalid(Fn fn, const char* message) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": "指定した着手または失敗を持つ評価を作る",
  "処理": ["1: IDと状態を設定し、着手があれば探索結果を入れる"],
  "引数": {"id": "評価器ID", "move": "USI表記。空なら失敗扱い"},
  "戻り値": "評価1件"
} */
relabel::RelabelEvaluation make_evaluation(const std::string& id, const std::string& move) {
    relabel::RelabelEvaluation evaluation;
    evaluation.participant.value = id;
    if (move.empty())
        return evaluation;
    const auto position = kadoka::shogi::Position::startpos();
    const auto parsed = kadoka::shogi::move_from_usi(position, move);
    require(parsed.has_value(), "test move must be legal");
    kadoka::shogi::SearchResult search;
    search.best_move = *parsed;
    evaluation.search_result = search;
    evaluation.status = relabel::RelabelEvaluationStatus::completed;
    return evaluation;
}

/* {
  "責務": "不一致・rating重み・難例選択を確かめる",
  "処理": ["1: 代表値と境界を確かめる", "2: 不正入力の拒否を確かめる"],
  "引数": {},
  "戻り値": "なし"
} */
void test_metrics() {
    require(action_disagreement(std::vector<std::string>{"a", "a"}) == 0.0, "unanimous must be 0");
    require(action_disagreement(std::vector<std::string>{"a", "b", "c"}) == 1.0, "all different must be 1");
    require(std::abs(action_disagreement(std::vector<std::string>{"a", "a", "b"}) - 2.0 / 3.0) < 1e-12,
            "two of three pairs differ");
    expect_invalid([] { (void)action_disagreement(std::vector<std::string>{"a"}); }, "single action");
    expect_invalid([] { (void)action_disagreement(std::vector<std::string>{"a", ""}); }, "empty action");

    require(source_rating_weight(1500.0, 1500.0) == 0.5, "equal rating must be 0.5");
    require(std::abs(source_rating_weight(1900.0, 1500.0) - 10.0 / 11.0) < 1e-12, "400 points above");
    expect_invalid([] { (void)source_rating_weight(std::nan(""), 0.0); }, "NaN rating");

    const ReevaluationEvidence evidence{0.5, 0.5, std::nullopt, 1};
    std::vector<ReevaluationRequest> requests{
        {{"tetris", "d", "r", "b"}, evidence, 0.5, {"e"}},
        {{"tetris", "d", "r", "c"}, evidence, 0.9, {"e"}},
        {{"tetris", "d", "r", "a"}, evidence, 0.5, {"e"}},
    };
    require(select_hard_examples(requests, 2) == std::vector<std::size_t>{1, 2}, "priority then key order");
    require(select_hard_examples(requests, 9).size() == 3, "count beyond size returns all");
    requests.push_back(requests.front());
    expect_invalid([&] { (void)select_hard_examples(requests, 1); }, "duplicate key");
}

/* {
  "責務": "得点差と想定局面のadapterを確かめる",
  "処理": ["1: 代表値と同点を確かめる", "2: 不正入力の拒否を確かめる"],
  "引数": {},
  "戻り値": "なし"
} */
void test_adapters() {
    const ScoreMarginConfidenceAdapter margin;
    require(margin.adapt({100.0, 70.0, -20.0}).confidence == 0.25, "margin ratio");
    require(margin.adapt({5.0, 5.0, 5.0}).confidence == 0.0, "tie must be 0");
    expect_invalid([&] { (void)margin.adapt({1.0, 2.0, 0.0}); }, "unordered scores");
    expect_invalid([&] { (void)margin.adapt({std::nan(""), 0.0, 0.0}); }, "NaN score");

    const DeterminizationConfidenceAdapter determinization;
    require(determinization.adapt({8, 7}).confidence == 0.8, "rule of succession");
    expect_invalid([&] { (void)determinization.adapt({0, 0}); }, "no samples");
    expect_invalid([&] { (void)determinization.adapt({1, 2}); }, "agreeing exceeds sampled");
}

/* {
  "責務": "relabel結果から共通の結果と不一致への変換を確かめる",
  "処理": ["1: 全成功・一部失敗・全失敗の状態を確かめる", "2: 不一致を確かめる"],
  "引数": {},
  "戻り値": "なし"
} */
void test_relabel_bridge() {
    relabel::RelabelRecord record;
    record.source.dataset_id = "d";
    record.source.dataset_revision = "r";
    record.source.sample_id = "s";
    record.evaluations = {make_evaluation("x", "7g7f"), make_evaluation("y", "2g2f")};
    auto result = to_reevaluation_result(record);
    require(result.key.game == "shogi" && result.key.sample_id == "s", "key must be copied");
    require(result.status == ReevaluationStatus::completed, "all completed");
    require(relabel_disagreement(record) == 1.0, "different moves");

    record.evaluations.push_back(make_evaluation("z", ""));
    result = to_reevaluation_result(record);
    require(result.status == ReevaluationStatus::partial && result.failed_evaluator_ids.size() == 1, "partial");

    record.evaluations = {make_evaluation("x", "7g7f"), make_evaluation("z", "")};
    require(!relabel_disagreement(record), "one success has no disagreement");

    record.evaluations = {make_evaluation("z", "")};
    result = to_reevaluation_result(record);
    require(result.status == ReevaluationStatus::failed && result.error, "no success");
}

} /* namespace */

/* {
  "責務": "全試験を実行する",
  "処理": ["1: 各試験を呼び、失敗を終了コード1にする"],
  "引数": {},
  "戻り値": "成功0、失敗1"
} */
int main() {
    try {
        test_metrics();
        test_adapters();
        test_relabel_bridge();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_active_learning_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
