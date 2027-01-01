#include "kadoka/training/weight_averaging.hpp"

#include <cmath>
#include <cstdio>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

using kadoka::training::ArtifactRole;
using kadoka::training::AveragingConfig;
using kadoka::training::AveragingMethod;
using kadoka::training::WeightAverager;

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
  "責務": "near: 2つの浮動小数が許容誤差内で等しいかを判定する",
  "引数": {
    "a": "比較する値",
    "b": "比較する値",
    "tolerance": "許容誤差"
  },
  "戻り値": "差が許容誤差以下なら true"
} */
bool near(double a, double b, double tolerance) {
    return std::fabs(a - b) <= tolerance;
}

/* {
  "責務": "throws_invalid: 関数が invalid_argument を送出するかを判定する",
  "引数": {
    "action": "実行する処理"
  },
  "戻り値": "invalid_argument なら true"
} */
template <typename Action> bool throws_invalid(Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return true;
    } catch (...) {
        return false;
    }
    return false;
}

/* {
  "責務": "ema_matches_recurrence: EMAが指数移動平均の漸化式どおりに更新されることを検査する",
  "処理": [
    "1: 1件目の重みがそのまま平均になることを確かめる",
    "2: 2件目で decay * 1件目 + (1 - decay) * 2件目 になることを確かめる"
  ],
  "引数": [],
  "戻り値": "すべて成立すれば true"
} */
bool ema_matches_recurrence() {
    WeightAverager averager(AveragingConfig{AveragingMethod::ema, 0.9, 2});
    averager.update({1.0, -2.0});
    if (!near(averager.averaged()[0], 1.0, 1e-12) || !near(averager.averaged()[1], -2.0, 1e-12))
        return false;
    averager.update({3.0, 4.0});
    return near(averager.averaged()[0], 0.9 * 1.0 + 0.1 * 3.0, 1e-12) &&
           near(averager.averaged()[1], 0.9 * -2.0 + 0.1 * 4.0, 1e-12) && averager.update_count() == 2;
}

/* {
  "責務": "swa_is_equal_mean: SWAが渡された重みの等重み平均になることを検査する",
  "引数": [],
  "戻り値": "平均と件数が一致すれば true"
} */
bool swa_is_equal_mean() {
    WeightAverager averager(AveragingConfig{AveragingMethod::swa, 0.0, 1});
    averager.update({1.0});
    averager.update({4.0});
    averager.update({7.0});
    return near(averager.averaged()[0], (1.0 + 4.0 + 7.0) / 3.0, 1e-12) && averager.update_count() == 3;
}

/* {
  "責務": "rejects_invalid_input: 構成と入力の不正が状態を変えずに拒否されることを検査する",
  "引数": [],
  "戻り値": "すべて invalid_argument で拒否され、既存の平均が変わらなければ true"
} */
bool rejects_invalid_input() {
    const bool bad_count = throws_invalid([] { WeightAverager a(AveragingConfig{AveragingMethod::swa, 0.0, 0}); });
    const bool bad_decay_zero = throws_invalid([] { WeightAverager a(AveragingConfig{AveragingMethod::ema, 0.0, 1}); });
    const bool bad_decay_one = throws_invalid([] { WeightAverager a(AveragingConfig{AveragingMethod::ema, 1.0, 1}); });
    const bool bad_decay_nan = throws_invalid(
        [] { WeightAverager a(AveragingConfig{AveragingMethod::ema, std::numeric_limits<double>::quiet_NaN(), 1}); });

    WeightAverager averager(AveragingConfig{AveragingMethod::ema, 0.5, 2});
    averager.update({2.0, 2.0});
    const bool bad_size = throws_invalid([&] { averager.update({1.0}); });
    const bool bad_value = throws_invalid([&] { averager.update({1.0, std::numeric_limits<double>::infinity()}); });
    const bool unchanged = averager.update_count() == 1 && near(averager.averaged()[0], 2.0, 1e-12);
    return bad_count && bad_decay_zero && bad_decay_one && bad_decay_nan && bad_size && bad_value && unchanged;
}

/* {
  "責務": "empty_average_is_rejected: 重みを1件も受け付けないうちは平均を読めないことを検査する",
  "引数": [],
  "戻り値": "logic_error なら true"
} */
bool empty_average_is_rejected() {
    WeightAverager averager(AveragingConfig{AveragingMethod::swa, 0.0, 1});
    try {
        (void)averager.averaged();
    } catch (const std::logic_error&) {
        return averager.update_count() == 0;
    }
    return false;
}

/* {
  "責務": "artifact_names_are_separate: 平均成果物が best や resume state と別名・別役割になることを検査する",
  "処理": [
    "1: EMAとSWAの名前が同じ step でも異なることを確かめる",
    "2: 平均成果物の名前が best- 接頭辞を使わないことを確かめる",
    "3: 推論用判定が平均成果物だけで真になることを確かめる"
  ],
  "引数": [],
  "戻り値": "すべて成立すれば true"
} */
bool artifact_names_are_separate() {
    const std::string ema = kadoka::training::averaged_checkpoint_filename(AveragingMethod::ema, 1, 4, 2);
    const std::string swa = kadoka::training::averaged_checkpoint_filename(AveragingMethod::swa, 1, 4, 2);
    return ema == "averaged-ema-e1-s4-2.ckpt" && swa == "averaged-swa-e1-s4-2.ckpt" && ema != swa &&
           !ema.starts_with("best-") && kadoka::training::is_inference_artifact(ArtifactRole::averaged_checkpoint) &&
           !kadoka::training::is_inference_artifact(ArtifactRole::resume_state) &&
           !kadoka::training::is_inference_artifact(ArtifactRole::best_checkpoint);
}

} /* namespace */

int main() {
    check(ema_matches_recurrence(), "EMA follows the exponential moving average recurrence");
    check(swa_is_equal_mean(), "SWA is the equal-weight mean of the updates");
    check(rejects_invalid_input(), "invalid config or input is rejected without changing the average");
    check(empty_average_is_rejected(), "averaged() before any update is rejected");
    check(artifact_names_are_separate(),
          "averaged artifacts are named and classified apart from best and resume state");

    if (g_failures != 0) {
        std::fprintf(stderr, "weight_averaging_test: %d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("weight_averaging_test: all checks passed\n");
    return 0;
}
