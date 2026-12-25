#include "kadoka/ensemble/diversity_regularizer.hpp"

#include <cmath>
#include <stdexcept>
#include <string>

namespace kadoka::ensemble {
namespace {

/*
{
  "責務": {
    "require_finite_in_unit_range": "値が有限かつ0以上1以下であることを確かめ、外れていれば例外を送出する"
  },
  "処理": [
    "値が有限でなければ拒否する",
    "0未満または1を超えれば拒否する"
  ],
  "引数": {
    "value": "検査する値",
    "name": "エラー文に出す項目名"
  },
  "戻り値": {},
  "副作用": {
    "なし": "外部状態を使わない"
  },
  "エラー": {
    "invalid_argument": "値が有限でない、または0から1の範囲外"
  }
}
*/
void require_finite_in_unit_range(const double value, const std::string& name) {
    // 非有限値は範囲比較をすり抜けるため、先に拒否する
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument(name + " must be finite and within [0, 1]");
}

} // namespace

/*
{
  "責務": {
    "measure_disagreement": "メンバーごとのサンプル予測ラベルから、組ごとの予測不一致率と平均を純粋関数として計算する"
  },
  "処理": [
    "メンバー数が2以上で、全メンバーのサンプル数が等しく1以上であることを検証する",
    "組ごとに予測ラベルが異なるサンプルの数を数え、サンプル数で割って不一致率にする",
    "全組の不一致率の平均を求める"
  ],
  "引数": {
    "predictions": "predictions[member][sample] の予測ラベル。例として探索で選んだ指し手の番号を入れる"
  },
  "戻り値": {
    "report": "組ごとの不一致率と平均を含む集計結果"
  },
  "副作用": {
    "なし": "入力を変更せず、外部状態も使わない"
  },
  "エラー": {
    "invalid_argument": "メンバーが2人未満、サンプルが0、メンバー間でサンプル数が異なる"
  },
  "補足": [
    "予測の一致判定は同じラベル値かどうかだけで行い、分布の差は扱わない"
  ]
}
*/
DisagreementReport measure_disagreement(const std::vector<std::vector<std::uint32_t>>& predictions) {
    // 多様性は組の比較で測るため、メンバーは2人以上必要
    if (predictions.size() < 2)
        throw std::invalid_argument("at least two members are required");

    const std::size_t sample_count = predictions.front().size();
    if (sample_count == 0)
        throw std::invalid_argument("sample_count must be at least 1");

    // 全メンバーが同じサンプル集合について予測していることを確かめる
    for (const auto& member : predictions) {
        if (member.size() != sample_count)
            throw std::invalid_argument("all members must have the same sample_count");
    }

    DisagreementReport report;
    report.member_count = predictions.size();
    report.sample_count = sample_count;
    report.pairs.reserve(predictions.size() * (predictions.size() - 1) / 2);

    double rate_sum = 0.0;
    for (std::size_t left = 0; left < predictions.size(); ++left) {
        for (std::size_t right = left + 1; right < predictions.size(); ++right) {
            // 同じサンプルで予測ラベルが異なる件数を数える
            std::size_t mismatches = 0;
            for (std::size_t sample = 0; sample < sample_count; ++sample) {
                if (predictions[left][sample] != predictions[right][sample])
                    ++mismatches;
            }
            const double rate = static_cast<double>(mismatches) / static_cast<double>(sample_count);
            report.pairs.push_back(PairwiseDisagreement{left, right, rate});
            rate_sum += rate;
        }
    }

    // 組の数は2人以上で必ず1以上になる
    report.mean_disagreement = rate_sum / static_cast<double>(report.pairs.size());
    return report;
}

/*
{
  "責務": {
    "compute_diversity_regularized_loss": "精度の損失から多様性の報酬を引いた損失を純粋関数として計算する"
  },
  "処理": [
    "精度の損失が有限かつ0以上であることを検証する",
    "係数が有限かつ0以上1以下であることを検証する",
    "不一致率の平均が有限かつ0以上1以下であることを検証する",
    "loss = accuracy_loss - coefficient * mean_disagreement を計算する"
  ],
  "引数": {
    "accuracy_loss": "メンバーの予測と正解の差から得た精度の損失",
    "report": "measure_disagreement の結果",
    "options": "多様性報酬の係数"
  },
  "戻り値": {
    "loss": "内訳を含む正則化済みの損失"
  },
  "副作用": {
    "なし": "入力を変更せず、外部状態も使わない"
  },
  "エラー": {
    "invalid_argument": "精度の損失が負または有限でない、係数が範囲外、不一致率の平均が範囲外"
  },
  "補足": [
    "係数0のときは精度の損失をそのまま返す",
    "報酬の最大値は係数と不一致率の平均の積であり、係数が1以下・平均が1以下なので、報酬は1を超えない"
  ]
}
*/
RegularizedLoss compute_diversity_regularized_loss(const double accuracy_loss, const DisagreementReport& report,
                                                   const DiversityRegularizerOptions& options) {
    // 非有限値や負の損失は、符号の前提を崩すため拒否する
    if (!std::isfinite(accuracy_loss) || accuracy_loss < 0.0)
        throw std::invalid_argument("accuracy_loss must be finite and non-negative");

    require_finite_in_unit_range(options.coefficient, "coefficient");
    require_finite_in_unit_range(report.mean_disagreement, "mean_disagreement");

    RegularizedLoss result;
    result.accuracy_loss = accuracy_loss;
    result.mean_disagreement = report.mean_disagreement;
    result.coefficient = options.coefficient;
    // 多様性の報酬を精度の損失から引く。係数0では精度の損失と一致する
    result.loss = accuracy_loss - options.coefficient * report.mean_disagreement;
    return result;
}

} // namespace kadoka::ensemble
