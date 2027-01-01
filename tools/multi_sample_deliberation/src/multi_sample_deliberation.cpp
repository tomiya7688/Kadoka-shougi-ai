#include "kadoka/deliberation/multi_sample_deliberation.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <stdexcept>
#include <utility>

namespace kadoka::deliberation {
namespace {

/* {
  "責務": {
    "require_finite": "値が有限であることを確かめる"
  },
  "処理": [
    "NaN と無限大を拒否する"
  ],
  "引数": {
    "value": "検査する値",
    "message": "失敗時の理由"
  },
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "値が有限でなければ std::invalid_argument"
  ]
} */
void require_finite(const double value, const char* message) {
    if (!std::isfinite(value))
        throw std::invalid_argument(message);
}

/* {
  "責務": {
    "validate_options": "基準値が仕様の範囲内かを確かめる"
  },
  "処理": [
    "seed_limit が1以上かを確かめる",
    "rare_share_threshold が0以上1以下かを確かめる",
    "rare_margin_cp が0以上の有限値かを確かめる",
    "spread_scale_cp が正の有限値かを確かめる"
  ],
  "引数": {
    "options": "検査する基準値"
  },
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "範囲外なら std::invalid_argument"
  ]
} */
void validate_options(const DeliberationOptions& options) {
    if (options.seed_limit == 0)
        throw std::invalid_argument("seed_limit must be at least 1");
    if (!(options.rare_share_threshold >= 0.0 && options.rare_share_threshold <= 1.0))
        throw std::invalid_argument("rare_share_threshold must be within [0, 1]");
    require_finite(options.rare_margin_cp, "rare_margin_cp must be finite");
    if (options.rare_margin_cp < 0.0)
        throw std::invalid_argument("rare_margin_cp must not be negative");
    require_finite(options.spread_scale_cp, "spread_scale_cp must be finite");
    if (options.spread_scale_cp <= 0.0)
        throw std::invalid_argument("spread_scale_cp must be positive");
}

/* {
  "責務": {
    "MoveGroup": "同じ候補手を提案したサンプルの評価値を集める作業用の型"
  },
  "処理": [
    "評価値を提案順に保持する"
  ],
  "フィールド": {
    "values_cp": "同じ候補手のサンプル評価値（cp）"
  }
} */
struct MoveGroup {
    std::vector<double> values_cp;
};

} /* namespace */

/* {
  "責務": {
    "deliberate": "独立サンプルの候補手を集計し、一致度と分散を confidence とし、最終候補を再評価値で選ぶ。多数決だけでは選ばない"
  },
  "処理": [
    "入力と基準値を検証する",
    "候補手ごとに得票数・平均・母標準偏差を集計する",
    "候補手ごとに ReEvaluator で再評価する",
    "再評価値の降順、得票数の降順、候補手名の昇順で並べる",
    "先頭を選択手とし、一致度と分散から confidence を求める",
    "稀な代替と search seeds を抽出する"
  ],
  "引数": {
    "samples": "独立に生成したサンプルの一覧",
    "reevaluate": "候補手を再評価する関数",
    "options": "v1の基準値"
  },
  "戻り値": {
    "result": "選択手、confidence、候補の集計、稀な代替、search seeds"
  },
  "副作用": [],
  "エラー": [
    "サンプルが空の場合は std::invalid_argument",
    "候補手名が空、評価値や再評価値が有限でない場合は std::invalid_argument",
    "基準値が範囲外の場合は std::invalid_argument"
  ],
  "補足": "再評価関数が空の場合は std::invalid_argument とし、多数決だけでは選ばない"
} */
DeliberationResult deliberate(std::span<const TrajectorySample> samples, const ReEvaluator& reevaluate,
                              const DeliberationOptions& options) {
    if (samples.empty())
        throw std::invalid_argument("samples must not be empty");
    if (!reevaluate)
        throw std::invalid_argument("reevaluate is required");
    validate_options(options);

    /* 候補手名で集計する。std::map にして走査順を決定的にする。 */
    std::map<std::string, MoveGroup> groups;
    for (const TrajectorySample& sample : samples) {
        if (sample.move.empty())
            throw std::invalid_argument("sample move must not be empty");
        require_finite(sample.value_cp, "sample value_cp must be finite");
        groups[sample.move].values_cp.push_back(sample.value_cp);
    }

    const double total = static_cast<double>(samples.size());
    std::vector<CandidateSummary> candidates;
    candidates.reserve(groups.size());
    for (const auto& [move, group] : groups) {
        CandidateSummary summary;
        summary.move = move;
        summary.votes = group.values_cp.size();
        summary.vote_share = static_cast<double>(summary.votes) / total;

        /* 平均と母標準偏差を、提案順の固定順で計算する。 */
        double sum = 0.0;
        for (const double value : group.values_cp)
            sum += value;
        summary.mean_value_cp = sum / static_cast<double>(summary.votes);
        double squared = 0.0;
        for (const double value : group.values_cp) {
            const double diff = value - summary.mean_value_cp;
            squared += diff * diff;
        }
        summary.spread_cp = std::sqrt(squared / static_cast<double>(summary.votes));

        /* 最終候補は再評価値で決める。多数決の得票数はここでは使わない。 */
        summary.reevaluated_cp = reevaluate(move);
        require_finite(summary.reevaluated_cp, "reevaluated value must be finite");
        candidates.push_back(summary);
    }

    std::stable_sort(candidates.begin(), candidates.end(),
                     [](const CandidateSummary& lhs, const CandidateSummary& rhs) {
                         if (lhs.reevaluated_cp != rhs.reevaluated_cp)
                             return lhs.reevaluated_cp > rhs.reevaluated_cp;
                         if (lhs.votes != rhs.votes)
                             return lhs.votes > rhs.votes;
                         return lhs.move < rhs.move;
                     });

    DeliberationResult result;
    result.candidates = candidates;
    const CandidateSummary& selected = candidates.front();
    result.selected_move = selected.move;

    /* 一致度は選択手の得票率、分散は選択手のサンプル評価値のばらつきで測る。 */
    result.agreement_rate = selected.vote_share;
    result.spread_cp = selected.spread_cp;
    result.spread_confidence = 1.0 / (1.0 + selected.spread_cp / options.spread_scale_cp);
    result.confidence = (result.agreement_rate + result.spread_confidence) / 2.0;
    result.uncertainty = 1.0 - result.confidence;

    /* 得票率が低くても再評価値が選択手に近い候補を、稀な代替として残す。 */
    for (std::size_t index = 1; index < candidates.size(); ++index) {
        const CandidateSummary& candidate = candidates[index];
        const bool rare = candidate.vote_share < options.rare_share_threshold;
        const bool near = candidate.reevaluated_cp >= selected.reevaluated_cp - options.rare_margin_cp;
        if (rare && near)
            result.rare_alternatives.push_back(candidate.move);
    }

    /* 再評価値の上位を探索の種にする。 */
    const std::size_t seed_count = std::min(options.seed_limit, candidates.size());
    for (std::size_t index = 0; index < seed_count; ++index)
        result.search_seeds.push_back(candidates[index].move);

    return result;
}

/* {
  "責務": "独立サンプルの一覧を、呼び出し側が与えた SampleDrawer で生成する（#257）",
  "処理": [
    "sample_count と draw を検証する",
    "index 0 から順に draw を1回ずつ呼ぶ",
    "各サンプルの候補手と評価値を検証する"
  ],
  "引数": {
    "sample_count": "生成するサンプル数（1以上）",
    "draw": "サンプル1件を生成する関数（空不可）"
  },
  "戻り値": {
    "samples": "生成順に並んだサンプルの一覧"
  },
  "副作用": [],
  "エラー": [
    "sample_count が 0、draw が空、候補手が空、評価値が有限でない場合は std::invalid_argument"
  ],
  "補足": "サンプル間で状態を共有しない。独立性の保証は draw の実装に委ねる"
} */
std::vector<TrajectorySample> draw_independent_samples(const std::size_t sample_count, const SampleDrawer& draw) {
    if (sample_count == 0)
        throw std::invalid_argument("sample_count must be at least 1");
    if (!draw)
        throw std::invalid_argument("draw is required");

    std::vector<TrajectorySample> samples;
    samples.reserve(sample_count);
    for (std::size_t index = 0; index < sample_count; ++index) {
        TrajectorySample sample = draw(index);
        if (sample.move.empty())
            throw std::invalid_argument("drawn sample move must not be empty");
        require_finite(sample.value_cp, "drawn sample value_cp must be finite");
        samples.push_back(std::move(sample));
    }
    return samples;
}

} /* namespace kadoka::deliberation */
