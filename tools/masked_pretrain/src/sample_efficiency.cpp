#include "kadoka/pretrain/sample_efficiency.hpp"

#include <cmath>
#include <stdexcept>
#include <string>

namespace kadoka::pretrain {
namespace {

/* {
  "責務": {"validate_curve": "学習曲線が要約・到達判定に使える形か検証する"},
  "処理": [
    "1: 点数が min_points 以上であることを確かめる",
    "2: サンプル数が狭義に増加し、スコアが有限であることを確かめる"
  ],
  "引数": {
    "curve": "検証する学習曲線",
    "min_points": "必要な最小点数",
    "name": "エラーに含める曲線の名前"
  },
  "戻り値": [],
  "エラー": {"invalid_argument": "点数が足りない、サンプル数が増加しない、またはスコアが有限でない場合"},
  "副作用": {"なし": "曲線を変更しない"}
} */
void validate_curve(std::span<const CurvePoint> curve, const std::size_t min_points, const std::string& name) {
    if (curve.size() < min_points)
        throw std::invalid_argument(name + " curve needs at least " + std::to_string(min_points) + " points");
    for (std::size_t i = 0; i < curve.size(); ++i) {
        if (!std::isfinite(curve[i].score))
            throw std::invalid_argument(name + " curve score must be finite");
        if (i > 0 && curve[i].samples <= curve[i - 1].samples)
            throw std::invalid_argument(name + " curve samples must strictly increase");
    }
}

} // namespace

/* {
  "責務": {"samples_to_reach": "学習曲線で、スコアが目標以上になった最初の点のサンプル数を求める"},
  "処理": [
    "1: 曲線が空でなく、サンプル数が狭義に増加し、スコアが有限であることを検証する",
    "2: 目標が有限であることを検証する",
    "3: 先頭から順に、スコアが target 以上の最初の点のサンプル数を返す。なければ無し"
  ],
  "引数": {
    "curve": "学習曲線。サンプル数の昇順に並んでいること",
    "target": "目標スコア。有限であること"
  },
  "戻り値": {"samples": "目標に初めて届いた点のサンプル数。届かなければ無し"},
  "エラー": {"invalid_argument": "曲線が空、サンプル数が増加しない、スコアや目標が有限でない場合"},
  "副作用": {"なし": "曲線を変更しない"}
} */
std::optional<std::uint64_t> samples_to_reach(std::span<const CurvePoint> curve, const double target) {
    validate_curve(curve, 1, "samples_to_reach");
    if (!std::isfinite(target))
        throw std::invalid_argument("samples_to_reach target must be finite");
    for (const CurvePoint& point : curve) {
        if (point.score >= target)
            return point.samples;
    }
    return std::nullopt;
}

/* {
  "責務": {"mean_score": "学習曲線を、サンプル数の軸で重み付けした平均スコアに要約する"},
  "処理": [
    "1: 曲線の検証（2点以上、サンプル数が狭義に増加、スコアが有限）を行う",
    "2: 隣り合う2点ごとに台形の面積（幅はサンプル数の差）を求め、合計する",
    "3: 合計を最後の点と最初の点のサンプル数の差で割って返す"
  ],
  "引数": {"curve": "学習曲線。サンプル数の昇順に並び、2点以上であること"},
  "戻り値": {"score": "サンプル数で重み付けした平均スコア"},
  "エラー": {"invalid_argument": "曲線が空または1点だけ、サンプル数が増加しない、スコアが有限でない場合"},
  "副作用": {"なし": "曲線を変更しない"}
} */
double mean_score(std::span<const CurvePoint> curve) {
    validate_curve(curve, 2, "mean_score");
    double area = 0.0;
    for (std::size_t i = 1; i < curve.size(); ++i) {
        const double width = static_cast<double>(curve[i].samples - curve[i - 1].samples);
        area += width * (curve[i].score + curve[i - 1].score) * 0.5;
    }
    const double span = static_cast<double>(curve.back().samples - curve.front().samples);
    return area / span;
}

/* {
  "責務": {"compare_pretraining": "scratch と pretrained の学習曲線から、サンプル効率と最終強さの差を求める"},
  "処理": [
    "1: 両方の曲線について samples_to_reach と mean_score を求める",
    "2: 両方が目標に届き、pretrained_samples が0より大きい時だけ sample_ratio を求める",
    "3: 平均スコアの差と最後のスコアの差を求める"
  ],
  "引数": {
    "scratch": "pretrained を使わず学習した曲線。2点以上であること",
    "pretrained": "事前学習を経て学習した曲線。2点以上であること",
    "target": "サンプル効率を測る目標スコア"
  },
  "戻り値": {"result": "比較結果"},
  "エラー": {"invalid_argument": "いずれかの曲線が不正、または目標が有限でない場合"},
  "副作用": {"なし": "入力を変更しない"}
} */
PretrainComparison compare_pretraining(std::span<const CurvePoint> scratch, std::span<const CurvePoint> pretrained,
                                       const double target) {
    PretrainComparison result;
    result.scratch_samples = samples_to_reach(scratch, target);
    result.pretrained_samples = samples_to_reach(pretrained, target);
    if (result.scratch_samples && result.pretrained_samples && *result.pretrained_samples > 0) {
        result.sample_ratio =
            static_cast<double>(*result.scratch_samples) / static_cast<double>(*result.pretrained_samples);
    }
    result.mean_score_gain = mean_score(pretrained) - mean_score(scratch);
    result.final_score_gain = pretrained.back().score - scratch.back().score;
    return result;
}

} // namespace kadoka::pretrain
