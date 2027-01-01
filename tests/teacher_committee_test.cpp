#include "kadoka/teacher_committee/teacher_committee.hpp"

#include <cmath>
#include <functional>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::teacher_committee::aggregate_teacher_values;
using kadoka::teacher_committee::TeacherEvaluation;

/* {
  "責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する",
  "処理": [
    "1: 条件が偽なら例外を送出する"
  ],
  "引数": {
    "condition": "期待条件",
    "message": "失敗理由"
  },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待条件が偽ならruntime_error"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "near: 2つの浮動小数が許容誤差内で等しいかを判定する",
  "処理": [
    "1: 差の絶対値を許容誤差と比べる"
  ],
  "引数": {
    "lhs": "比較値",
    "rhs": "比較値"
  },
  "戻り値": "same: 許容誤差内ならtrue",
  "副作用": "なし",
  "エラー": "なし"
} */
bool near(const double lhs, const double rhs) {
    return std::abs(lhs - rhs) < 1e-9;
}

/* {
  "責務": "test_weighted_mean_and_variance: 重み付き平均と重み付き分散を期待値と比べる",
  "処理": [
    "1: 値100を重み1、値300を重み3で合議する",
    "2: 平均250と分散7500を確かめる"
  ],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致ならruntime_error"
} */
void test_weighted_mean_and_variance() {
    // 平均 (1*100 + 3*300) / 4 = 250。分散 (1*150^2 + 3*50^2) / 4 = 7500。
    const std::vector<TeacherEvaluation> teachers{{"alpha", 100.0, 1.0}, {"beta", 300.0, 3.0}};
    const auto result = aggregate_teacher_values(teachers);
    require(result.target.has_value() && near(*result.target, 250.0), "weighted mean must be 250");
    require(result.disagreement.has_value() && near(*result.disagreement, 7500.0), "weighted variance must be 7500");
    require(result.teacher_count == 2 && result.evaluated_count == 2 && result.missing_count == 0,
            "counts must be 2 teachers, 2 evaluated, 0 missing");
}

/* {
  "責務": "test_order_does_not_matter: 教師の入力順を変えても結果が変わらないことを確かめる",
  "処理": [
    "1: 同じ教師を逆順に渡す",
    "2: 目標と不一致度が一致するか確かめる"
  ],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致ならruntime_error"
} */
void test_order_does_not_matter() {
    const std::vector<TeacherEvaluation> forward{{"a", 1.0, 0.3}, {"b", 2.5, 1.7}, {"c", -4.0, 0.9}};
    const std::vector<TeacherEvaluation> reversed{forward.rbegin(), forward.rend()};
    const auto lhs = aggregate_teacher_values(forward);
    const auto rhs = aggregate_teacher_values(reversed);
    require(lhs.target == rhs.target, "target must not depend on input order");
    require(lhs.disagreement == rhs.disagreement, "disagreement must not depend on input order");
}

/* {
  "責務": "test_missing_values_are_excluded: 欠損の教師を重みに関係なく除外することを確かめる",
  "処理": [
    "1: 重みの大きい欠損教師を含めて合議する",
    "2: 目標と欠損数を確かめる"
  ],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致ならruntime_error"
} */
void test_missing_values_are_excluded() {
    const std::vector<TeacherEvaluation> teachers{{"a", 10.0, 1.0}, {"b", std::nullopt, 9.0}, {"c", 30.0, 1.0}};
    const auto result = aggregate_teacher_values(teachers);
    require(result.target.has_value() && near(*result.target, 20.0), "missing teacher must not affect the mean");
    require(result.disagreement.has_value() && near(*result.disagreement, 100.0),
            "variance must skip the missing teacher");
    require(result.evaluated_count == 2 && result.missing_count == 1, "missing count must be 1");
}

/* {
  "責務": "test_single_and_equal_values_have_no_disagreement: 1人または全員一致では不一致度が0になることを確かめる",
  "処理": [
    "1: 教師1人の場合を確かめる",
    "2: 全員同じ値の場合を確かめる"
  ],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致ならruntime_error"
} */
void test_single_and_equal_values_have_no_disagreement() {
    const auto single = aggregate_teacher_values(std::vector<TeacherEvaluation>{{"only", 42.0, 2.0}});
    require(single.target.has_value() && near(*single.target, 42.0), "single teacher target must equal its value");
    require(single.disagreement.has_value() && near(*single.disagreement, 0.0),
            "single teacher disagreement must be 0");

    const auto equal = aggregate_teacher_values(std::vector<TeacherEvaluation>{{"a", 5.0, 1.0}, {"b", 5.0, 4.0}});
    require(equal.disagreement.has_value() && near(*equal.disagreement, 0.0), "equal values must give disagreement 0");
}

/* {
  "責務": "test_zero_weight_teacher_does_not_count: 重み0の教師が目標と不一致度に寄与しないことを確かめる",
  "処理": [
    "1: 重み0の極端な値を加える",
    "2: 寄与しないことを確かめる"
  ],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致ならruntime_error"
} */
void test_zero_weight_teacher_does_not_count() {
    const std::vector<TeacherEvaluation> teachers{{"a", 10.0, 1.0}, {"b", 1000.0, 0.0}, {"c", 30.0, 1.0}};
    const auto result = aggregate_teacher_values(teachers);
    require(result.target.has_value() && near(*result.target, 20.0), "zero weight teacher must not move the target");
    require(result.disagreement.has_value() && near(*result.disagreement, 100.0),
            "zero weight teacher must not add variance");
    require(result.evaluated_count == 3, "zero weight teacher with a value must still be counted as evaluated");
}

/* {
  "責務": "test_no_positive_weight_value_gives_no_target: 値を持つ重み正の教師が無いとき、目標と不一致度を省略することを確かめる",
  "処理": [
    "1: 重み正の教師が欠損のみの場合を確かめる",
    "2: 目標と不一致度が省略されることを確かめる"
  ],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致ならruntime_error"
} */
void test_no_positive_weight_value_gives_no_target() {
    const std::vector<TeacherEvaluation> teachers{{"a", std::nullopt, 1.0}, {"b", 7.0, 0.0}};
    const auto result = aggregate_teacher_values(teachers);
    require(!result.target.has_value(), "target must be omitted when no usable teacher exists");
    require(!result.disagreement.has_value(), "disagreement must be omitted when no usable teacher exists");
    require(result.missing_count == 1 && result.evaluated_count == 1, "counts must be 1 missing and 1 evaluated");
}

/* {
  "責務": "expect_invalid: 関数が invalid_argument を送出することを確かめる",
  "処理": [
    "1: 関数を呼ぶ",
    "2: invalid_argument なら成功とする",
    "3: 送出しなければ失敗とする"
  ],
  "引数": {
    "label": "失敗時に表示する検査名",
    "call": "検査する呼び出し"
  },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "invalid_argument を送出しない場合はruntime_error"
} */
void expect_invalid(const std::string& label, const std::function<void()>& call) {
    try {
        call();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("expected invalid_argument: " + label);
}

/* {
  "責務": "run_aggregate: 教師一覧で合議を呼び、戻り値を捨てる（例外の検査専用）",
  "処理": [
    "1: 教師一覧で aggregate_teacher_values を呼ぶ",
    "2: 戻り値を明示的に捨てる"
  ],
  "引数": {
    "teachers": "検査する教師一覧"
  },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "aggregate_teacher_values が送出した例外をそのまま伝える"
} */
void run_aggregate(const std::vector<TeacherEvaluation>& teachers) {
    static_cast<void>(aggregate_teacher_values(teachers));
}

/* {
  "責務": "test_route_by_disagreement: 不一致度と閾値の比較で高信頼 target と hard position に振り分けることを確かめる",
  "処理": [
    "1: 全員一致は閾値0でも高信頼になることを確かめる",
    "2: 不一致度ちょうどの閾値は合意、わずかに小さい閾値は不一致になることを確かめる",
    "3: 教師目標が無い場合は閾値によらず NoTarget になることを確かめる"
  ],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致ならruntime_error"
} */
void test_route_by_disagreement() {
    using kadoka::teacher_committee::CommitteeRoute;
    using kadoka::teacher_committee::route_committee_result;

    // 値 10 と 30 を重み1で合議すると、目標 20、分散 100。
    const auto spread = aggregate_teacher_values(std::vector<TeacherEvaluation>{{"a", 10.0, 1.0}, {"b", 30.0, 1.0}});
    require(route_committee_result(spread, 100.0) == CommitteeRoute::HighConfidence,
            "disagreement equal to the threshold must count as agreement");
    require(route_committee_result(spread, 99.9) == CommitteeRoute::HardPosition,
            "disagreement above the threshold must be a hard position");

    const auto equal = aggregate_teacher_values(std::vector<TeacherEvaluation>{{"a", 5.0, 1.0}, {"b", 5.0, 4.0}});
    require(route_committee_result(equal, 0.0) == CommitteeRoute::HighConfidence,
            "full agreement must be high confidence even with threshold 0");

    const auto none = aggregate_teacher_values(std::vector<TeacherEvaluation>{{"a", std::nullopt, 1.0}});
    require(route_committee_result(none, 1e9) == CommitteeRoute::NoTarget, "result without target must not be routed");
}

/* {
  "責務": "test_route_rejects_bad_input: 閾値と結果の不整合を invalid_argument で拒否することを確かめる",
  "処理": [
    "1: 閾値が負・非有限の場合を確かめる",
    "2: 教師目標があるのに不一致度が無い結果を確かめる"
  ],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "拒否されなければruntime_error"
} */
void test_route_rejects_bad_input() {
    using kadoka::teacher_committee::route_committee_result;
    using kadoka::teacher_committee::TeacherCommitteeResult;

    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    const TeacherCommitteeResult consistent{10.0, 1.0, 1, 1, 0};
    expect_invalid("negative threshold", [=] { static_cast<void>(route_committee_result(consistent, -1.0)); });
    expect_invalid("NaN threshold", [=] { static_cast<void>(route_committee_result(consistent, nan)); });
    expect_invalid("infinite threshold", [=] { static_cast<void>(route_committee_result(consistent, inf)); });

    const TeacherCommitteeResult missing_disagreement{10.0, std::nullopt, 1, 1, 0};
    expect_invalid("target without disagreement",
                   [=] { static_cast<void>(route_committee_result(missing_disagreement, 1.0)); });
}

/* {
  "責務": "test_invalid_inputs_rejected: 不正な教師一覧と重みを invalid_argument で拒否することを確かめる",
  "処理": [
    "1: 空・重複ID・空ID・重みの負・非有限・合計0・値の非有限を順に与える",
    "2: すべて拒否されるか確かめる"
  ],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "拒否されなければruntime_error"
} */
void test_invalid_inputs_rejected() {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    expect_invalid("empty teacher list", [=] { run_aggregate(std::vector<TeacherEvaluation>{}); });
    expect_invalid("all weights zero",
                   [=] { run_aggregate(std::vector<TeacherEvaluation>{{"a", 1.0, 0.0}, {"b", 2.0, 0.0}}); });
    expect_invalid("negative weight",
                   [=] { run_aggregate(std::vector<TeacherEvaluation>{{"a", 1.0, -0.5}, {"b", 2.0, 2.0}}); });
    expect_invalid("NaN weight", [=] { run_aggregate(std::vector<TeacherEvaluation>{{"a", 1.0, nan}}); });
    expect_invalid("infinite weight", [=] { run_aggregate(std::vector<TeacherEvaluation>{{"a", 1.0, inf}}); });
    expect_invalid("infinite weight sum",
                   [=] { run_aggregate(std::vector<TeacherEvaluation>{{"a", 1.0, 1e308}, {"b", 2.0, 1e308}}); });
    expect_invalid("NaN value", [=] { run_aggregate(std::vector<TeacherEvaluation>{{"a", nan, 1.0}}); });
    expect_invalid("infinite value", [=] { run_aggregate(std::vector<TeacherEvaluation>{{"a", inf, 1.0}}); });
    expect_invalid("empty participant", [=] { run_aggregate(std::vector<TeacherEvaluation>{{"", 1.0, 1.0}}); });
    expect_invalid("duplicate participant",
                   [=] { run_aggregate(std::vector<TeacherEvaluation>{{"a", 1.0, 1.0}, {"a", 2.0, 1.0}}); });
}

} // namespace

int main() {
    try {
        test_weighted_mean_and_variance();
        test_order_does_not_matter();
        test_missing_values_are_excluded();
        test_single_and_equal_values_have_no_disagreement();
        test_zero_weight_teacher_does_not_count();
        test_no_positive_weight_value_gives_no_target();
        test_invalid_inputs_rejected();
        test_route_by_disagreement();
        test_route_rejects_bad_input();
    } catch (const std::exception& error) {
        std::cerr << "teacher_committee_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
