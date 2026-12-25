#include "kadoka/training/averaging_comparison.hpp"

#include <cmath>
#include <cstdio>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

using kadoka::training::best_candidate;
using kadoka::training::CandidateKind;
using kadoka::training::CandidateMetrics;
using kadoka::training::ComparedMetric;
using kadoka::training::missing_metrics;

namespace {

/* 失敗した検査の件数。check が加算し、main の戻り値に使う。 */
int g_failures = 0;

/* {
  "責務": "check: 条件を1件検査し、失敗なら説明を表示して件数を増やす",
  "引数": {
    "ok": "検査する条件の結果",
    "what": "検査内容の説明"
  },
  "戻り値": []
} */
void check(bool ok, const std::string& what) {
    if (!ok) {
        ++g_failures;
        std::fprintf(stderr, "FAILED: %s\n", what.c_str());
    }
}

/* {
  "責務": "全指標が設定された候補を作る。種類以外の値は引数で変えられる",
  "引数": {
    "kind": "候補の種類",
    "loss": "検証損失",
    "rating": "league rating",
    "regression": "旧世代への回帰量",
    "calibration": "校正誤差"
  },
  "戻り値": "全指標を設定した候補の評価値"
} */
CandidateMetrics complete(CandidateKind kind, double loss, double rating, double regression, double calibration) {
    CandidateMetrics m{};
    m.kind = kind;
    m.validation_loss = loss;
    m.league_rating = rating;
    m.old_generation_regression = regression;
    m.policy_entropy = 1.0;
    m.calibration_error = calibration;
    return m;
}

/* {
  "責務": "関数が invalid_argument を投げるかを判定する",
  "引数": {
    "fn": "実行する処理"
  },
  "戻り値": "invalid_argument が投げられたら true"
} */
template <typename Fn> bool throws_invalid_argument(Fn fn) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/* {
  "責務": "完全な候補は欠損なし、未設定の指標はその名前で報告されることを検査する",
  "引数": [],
  "戻り値": "すべて成立すれば true"
} */
bool missing_metrics_are_reported() {
    const CandidateMetrics full = complete(CandidateKind::swa, 1.0, 1.0, 1.0, 1.0);
    if (!missing_metrics(full).empty())
        return false;
    CandidateMetrics partial = full;
    partial.policy_entropy.reset();
    partial.league_rating.reset();
    const std::vector<std::string> missing = missing_metrics(partial);
    return missing.size() == 2 && missing[0] == "league_rating" && missing[1] == "policy_entropy";
}

/* {
  "責務": "各指標の向きに従って最良の候補が選ばれることを検査する",
  "引数": [],
  "戻り値": "すべて成立すれば true"
} */
bool best_follows_metric_direction() {
    const std::vector<CandidateMetrics> candidates = {
        complete(CandidateKind::latest, 0.50, 1200.0, 0.10, 0.08),
        complete(CandidateKind::swa, 0.40, 1100.0, 0.20, 0.09),
        complete(CandidateKind::ema, 0.45, 1300.0, 0.05, 0.12),
        complete(CandidateKind::best, 0.55, 1250.0, 0.30, 0.07),
    };
    return best_candidate(candidates, ComparedMetric::validation_loss) == CandidateKind::swa &&
           best_candidate(candidates, ComparedMetric::league_rating) == CandidateKind::ema &&
           best_candidate(candidates, ComparedMetric::old_generation_regression) == CandidateKind::ema &&
           best_candidate(candidates, ComparedMetric::calibration_error) == CandidateKind::best;
}

/* {
  "責務": "同順位・対象なし・一部の候補だけが指標を持つ場合の扱いを検査する",
  "引数": [],
  "戻り値": "すべて成立すれば true"
} */
bool ties_and_missing_values_yield_no_winner() {
    const std::vector<CandidateMetrics> tied = {
        complete(CandidateKind::latest, 0.5, 1.0, 0.1, 0.1),
        complete(CandidateKind::swa, 0.5, 2.0, 0.2, 0.2),
    };
    if (best_candidate(tied, ComparedMetric::validation_loss).has_value())
        return false;

    std::vector<CandidateMetrics> none = {CandidateMetrics{CandidateKind::ema, {}, {}, {}, {}, {}}};
    if (best_candidate(none, ComparedMetric::league_rating).has_value())
        return false;
    if (best_candidate({}, ComparedMetric::league_rating).has_value())
        return false;

    /* 同値の2候補のうち、より良い候補が後から現れた場合は同順位にならない。 */
    const std::vector<CandidateMetrics> later_better = {
        complete(CandidateKind::latest, 0.5, 1.0, 0.1, 0.1),
        complete(CandidateKind::swa, 0.5, 2.0, 0.2, 0.2),
        complete(CandidateKind::ema, 0.3, 2.0, 0.2, 0.2),
    };
    return best_candidate(later_better, ComparedMetric::validation_loss) == CandidateKind::ema;
}

/* {
  "責務": "非有限値・候補の種類の重複が拒否されることを検査する",
  "引数": [],
  "戻り値": "すべて成立すれば true"
} */
bool rejects_invalid_input() {
    CandidateMetrics bad = complete(CandidateKind::swa, 1.0, 1.0, 1.0, 1.0);
    bad.validation_loss = std::numeric_limits<double>::quiet_NaN();
    if (!throws_invalid_argument([&] { (void)missing_metrics(bad); }))
        return false;

    CandidateMetrics inf = complete(CandidateKind::ema, 1.0, 1.0, 1.0, 1.0);
    inf.calibration_error = std::numeric_limits<double>::infinity();
    if (!throws_invalid_argument([&] { (void)best_candidate({inf}, ComparedMetric::calibration_error); }))
        return false;

    const std::vector<CandidateMetrics> duplicated = {
        complete(CandidateKind::latest, 1.0, 1.0, 1.0, 1.0),
        complete(CandidateKind::latest, 0.5, 2.0, 0.5, 0.5),
    };
    return throws_invalid_argument([&] { (void)best_candidate(duplicated, ComparedMetric::validation_loss); });
}

} /* namespace */

int main() {
    check(missing_metrics_are_reported(), "missing metrics are listed by name and complete candidates report none");
    check(best_follows_metric_direction(), "the best candidate follows each metric's direction");
    check(ties_and_missing_values_yield_no_winner(),
          "ties, absent values and empty input yield no winner; a later better value is not a tie");
    check(rejects_invalid_input(), "non-finite values and duplicate candidate kinds are rejected");

    if (g_failures != 0) {
        std::fprintf(stderr, "averaging_comparison_test: %d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("averaging_comparison_test: all checks passed\n");
    return 0;
}
