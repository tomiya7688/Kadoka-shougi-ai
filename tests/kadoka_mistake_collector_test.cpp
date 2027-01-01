#include "kadoka/mining/mistake_collector.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::mining::classify_mistake;
using kadoka::mining::collect_mistakes;
using kadoka::mining::JudgementCase;
using kadoka::mining::MistakeKind;
using kadoka::mining::MistakePriority;
using kadoka::mining::MistakeThresholds;
using kadoka::mining::SafetyVerdict;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [make_case: 出所と判定結果を指定して1件の判定を作る],
//   処理: [1: 出所の識別子を作る] [2: 判定と信頼度を設定する],
//   引数: [id: サンプルID] [predicted: 安全判定] [observed: 後続評価] [confidence: 後続評価の信頼度],
//   戻り値: [judgement: 判定1件]
// }
JudgementCase make_case(const std::string& id, const SafetyVerdict predicted, const SafetyVerdict observed,
                        const double confidence) {
    JudgementCase judgement;
    judgement.provenance = {"dataset-a", "rev-1", id};
    judgement.predicted = predicted;
    judgement.observed = observed;
    judgement.observed_confidence = confidence;
    return judgement;
}

// {
//   責務: [expect_invalid: 処理が不正入力として拒否されることを確認する],
//   処理: [1: 処理を実行する] [2: invalid_argumentが送出されることを確認する],
//   引数: [action: 検査する処理] [message: 失敗理由],
//   戻り値: [],
//   エラー: [拒否されない場合はruntime_error]
// }
template <typename Action> void expect_invalid(const Action& action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [test_classification: 一致と2種類の不一致を正しく分類することを検証する],
//   処理: [1: 4通りの組み合わせを分類する] [2: 期待する種類と比べる],
//   引数: [],
//   戻り値: []
// }
void test_classification() {
    require(classify_mistake(SafetyVerdict::safe, SafetyVerdict::safe) == MistakeKind::none, "agreement");
    require(classify_mistake(SafetyVerdict::unsafe, SafetyVerdict::unsafe) == MistakeKind::none, "agreement");
    require(classify_mistake(SafetyVerdict::safe, SafetyVerdict::unsafe) == MistakeKind::false_negative,
            "safe judged but unsafe observed is a false negative");
    require(classify_mistake(SafetyVerdict::unsafe, SafetyVerdict::safe) == MistakeKind::false_positive,
            "unsafe judged but safe observed is a false positive");
}

// {
//   責務: [test_confidence_threshold_skips_low_confidence: 信頼度の閾値未満は収集せず件数に数えることを検証する],
//   処理: [1: 閾値の上下に信頼度を置く] [2: 収集件数と見送り件数を確認する],
//   引数: [],
//   戻り値: []
// }
void test_confidence_threshold_skips_low_confidence() {
    const std::vector<JudgementCase> cases{
        make_case("a", SafetyVerdict::safe, SafetyVerdict::unsafe, 0.59),
        make_case("b", SafetyVerdict::safe, SafetyVerdict::unsafe, 0.60),
    };
    const auto result = collect_mistakes(cases, MistakeThresholds{0.6, 0.9});
    require(result.skipped_low_confidence == 1, "confidence below the threshold must be skipped");
    require(result.mistakes.size() == 1, "confidence at the threshold must be collected");
    require(result.mistakes[0].provenance.sample_id == "b", "the collected sample must be b");
}

// {
//   責務: [test_false_negative_priority: 高信頼の false negative を高優先度にすることを検証する],
//   処理: [1: 高信頼と中信頼の false negative と false positive を置く] [2: 優先度を確認する],
//   引数: [],
//   戻り値: []
// }
void test_false_negative_priority() {
    const std::vector<JudgementCase> cases{
        make_case("fn-high", SafetyVerdict::safe, SafetyVerdict::unsafe, 0.95),
        make_case("fn-normal", SafetyVerdict::safe, SafetyVerdict::unsafe, 0.7),
        make_case("fp-high", SafetyVerdict::unsafe, SafetyVerdict::safe, 0.95),
    };
    const auto result = collect_mistakes(cases, MistakeThresholds{0.6, 0.9});
    require(result.mistakes.size() == 3, "all three disagreements must be collected");
    for (const auto& mistake : result.mistakes) {
        const auto& id = mistake.provenance.sample_id;
        if (id == "fn-high")
            require(mistake.priority == MistakePriority::high, "high-confidence false negative must be high");
        else
            require(mistake.priority == MistakePriority::normal, id + " must be normal priority");
    }
}

// {
//   責務: [test_counts_and_order: 一致数と出所の整列を検証し、入力順に依存しないことを確認する],
//   処理: [1: 同じ判定を逆順で与える] [2: 一致数と結果の並びを比べる],
//   引数: [],
//   戻り値: []
// }
void test_counts_and_order() {
    std::vector<JudgementCase> cases{
        make_case("c", SafetyVerdict::safe, SafetyVerdict::unsafe, 0.8),
        make_case("a", SafetyVerdict::safe, SafetyVerdict::safe, 0.8),
        make_case("b", SafetyVerdict::unsafe, SafetyVerdict::safe, 0.8),
    };
    const auto first = collect_mistakes(cases, MistakeThresholds{});
    std::reverse(cases.begin(), cases.end());
    const auto second = collect_mistakes(cases, MistakeThresholds{});
    require(first.agreed == 1 && second.agreed == 1, "agreement must be counted once");
    require(first.mistakes.size() == 2, "two disagreements expected");
    require(first.mistakes[0].provenance.sample_id == "b" && first.mistakes[1].provenance.sample_id == "c",
            "mistakes must be sorted by provenance");
    require(first.mistakes.size() == second.mistakes.size(), "order of input must not matter");
    for (std::size_t i = 0; i < first.mistakes.size(); ++i)
        require(first.mistakes[i].provenance.sample_id == second.mistakes[i].provenance.sample_id,
                "sorted order must not depend on input order");
}

// {
//   責務: [test_invalid_inputs_are_rejected: 不正な閾値・信頼度・出所を拒否することを検証する],
//   処理: [1: 閾値の範囲と大小関係を拒否する] [2: 信頼度の非有限値を拒否する] [3: 空と重複の出所を拒否する],
//   引数: [],
//   戻り値: []
// }
void test_invalid_inputs_are_rejected() {
    const std::vector<JudgementCase> cases{make_case("a", SafetyVerdict::safe, SafetyVerdict::unsafe, 0.8)};
    expect_invalid([&] { collect_mistakes(cases, MistakeThresholds{-0.1, 0.9}); }, "negative threshold");
    expect_invalid([&] { collect_mistakes(cases, MistakeThresholds{0.9, 0.6}); }, "high below minimum");

    auto nan_case = make_case("n", SafetyVerdict::safe, SafetyVerdict::unsafe, 0.0);
    nan_case.observed_confidence = std::numeric_limits<double>::quiet_NaN();
    const std::vector<JudgementCase> nan_cases{nan_case};
    expect_invalid([&] { collect_mistakes(nan_cases, MistakeThresholds{}); }, "NaN confidence");

    auto empty_id = make_case("", SafetyVerdict::safe, SafetyVerdict::unsafe, 0.8);
    const std::vector<JudgementCase> empty_cases{empty_id};
    expect_invalid([&] { collect_mistakes(empty_cases, MistakeThresholds{}); }, "empty sample_id");

    const std::vector<JudgementCase> duplicate{make_case("d", SafetyVerdict::safe, SafetyVerdict::unsafe, 0.8),
                                               make_case("d", SafetyVerdict::unsafe, SafetyVerdict::safe, 0.8)};
    expect_invalid([&] { collect_mistakes(duplicate, MistakeThresholds{}); }, "duplicate provenance");
}

// {
//   責務: [test_threshold_boundaries: 両閾値のちょうどの値を境界として扱うことを検証する],
//   処理: [1: min_confidenceとhigh_priority_confidenceのちょうどの値を置く] [2: 境界の直下のFNを通常優先度にする] [3: 収集件数と優先度を確認する],
//   引数: [],
//   戻り値: []
// }
void test_threshold_boundaries() {
    const std::vector<JudgementCase> cases{
        make_case("fn-at-high", SafetyVerdict::safe, SafetyVerdict::unsafe, 0.9),
        make_case("fn-below-high", SafetyVerdict::safe, SafetyVerdict::unsafe, 0.89),
        make_case("fp-at-high", SafetyVerdict::unsafe, SafetyVerdict::safe, 0.9),
    };
    const auto result = collect_mistakes(cases, MistakeThresholds{0.6, 0.9});
    require(result.mistakes.size() == 3, "confidence at or above min_confidence must be collected");
    require(result.skipped_low_confidence == 0, "no sample is below min_confidence");
    for (const auto& mistake : result.mistakes) {
        const auto& id = mistake.provenance.sample_id;
        if (id == "fn-at-high")
            require(mistake.priority == MistakePriority::high,
                    "false negative at high_priority_confidence must be high");
        else
            require(mistake.priority == MistakePriority::normal, id + " must be normal priority");
    }
}

// {
//   責務: [test_observed_confidence_range: 信頼度と閾値の範囲外・非有限値を拒否することを検証する],
//   処理: [1: 信頼度が範囲外の値を拒否する] [2: 閾値が非有限・範囲外の値を拒否する],
//   引数: [],
//   戻り値: []
// }
void test_observed_confidence_range() {
    const auto inf = std::numeric_limits<double>::infinity();
    for (const double value : {-0.1, 1.5, inf}) {
        const std::vector<JudgementCase> cases{make_case("r", SafetyVerdict::safe, SafetyVerdict::unsafe, value)};
        expect_invalid([&] { collect_mistakes(cases, MistakeThresholds{}); },
                       "confidence outside [0, 1] must be rejected");
    }

    const std::vector<JudgementCase> cases{make_case("t", SafetyVerdict::safe, SafetyVerdict::unsafe, 0.8)};
    expect_invalid([&] { collect_mistakes(cases, MistakeThresholds{std::numeric_limits<double>::quiet_NaN(), 0.9}); },
                   "NaN min_confidence must be rejected");
    expect_invalid([&] { collect_mistakes(cases, MistakeThresholds{0.6, inf}); },
                   "infinite high_priority_confidence must be rejected");
    expect_invalid([&] { collect_mistakes(cases, MistakeThresholds{0.6, 1.1}); },
                   "high_priority_confidence above 1 must be rejected");
}

// {
//   責務: [test_provenance_fields_are_required: 出所の3つの識別子がどれも空では拒否されることを検証する],
//   処理: [1: dataset_idを空にして拒否を確認する] [2: dataset_revisionを空にして拒否を確認する],
//   引数: [],
//   戻り値: []
// }
void test_provenance_fields_are_required() {
    auto empty_dataset = make_case("p", SafetyVerdict::safe, SafetyVerdict::unsafe, 0.8);
    empty_dataset.provenance.dataset_id = "";
    const std::vector<JudgementCase> dataset_cases{empty_dataset};
    expect_invalid([&] { collect_mistakes(dataset_cases, MistakeThresholds{}); }, "empty dataset_id must be rejected");

    auto empty_revision = make_case("q", SafetyVerdict::safe, SafetyVerdict::unsafe, 0.8);
    empty_revision.provenance.dataset_revision = "";
    const std::vector<JudgementCase> revision_cases{empty_revision};
    expect_invalid([&] { collect_mistakes(revision_cases, MistakeThresholds{}); },
                   "empty dataset_revision must be rejected");
}

// {
//   責務: [test_same_sample_id_in_other_dataset_is_not_duplicate: 出所の組が異なれば同じsample_idでも重複にしないことを検証する],
//   処理: [1: 同じsample_idで版とデータセットを変えた2件を置く] [2: 両方が収集され出所の順に並ぶことを確認する],
//   引数: [],
//   戻り値: []
// }
void test_same_sample_id_in_other_dataset_is_not_duplicate() {
    auto other_revision = make_case("s", SafetyVerdict::safe, SafetyVerdict::unsafe, 0.8);
    other_revision.provenance.dataset_revision = "rev-2";
    auto other_dataset = make_case("s", SafetyVerdict::unsafe, SafetyVerdict::safe, 0.8);
    other_dataset.provenance.dataset_id = "dataset-0";
    const std::vector<JudgementCase> cases{make_case("s", SafetyVerdict::safe, SafetyVerdict::unsafe, 0.8),
                                           other_revision, other_dataset};
    const auto result = collect_mistakes(cases, MistakeThresholds{});
    require(result.mistakes.size() == 3, "samples with different provenance must all be collected");
    require(result.mistakes[0].provenance.dataset_id == "dataset-0", "sort must start from dataset_id");
    require(result.mistakes[1].provenance.dataset_revision == "rev-1", "sort must order by dataset_revision next");
    require(result.mistakes[2].provenance.dataset_revision == "rev-2", "sort must order by dataset_revision last");
}

} // namespace

int main() {
    try {
        test_classification();
        test_confidence_threshold_skips_low_confidence();
        test_false_negative_priority();
        test_counts_and_order();
        test_invalid_inputs_are_rejected();
        test_threshold_boundaries();
        test_observed_confidence_range();
        test_provenance_fields_are_required();
        test_same_sample_id_in_other_dataset_is_not_duplicate();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_mistake_collector_test: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
