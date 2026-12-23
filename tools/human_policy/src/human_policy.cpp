#include "kadoka/training/human_policy.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::training {

namespace {

/* 確率分布の合計が1からずれてよい許容誤差 */
constexpr double kDistributionTolerance = 1e-6;

/* 交差エントロピーで確率を丸める下限（未出現の手が無限大の損失にならないため）。仮の値: #361 */
constexpr double kMinProbability = 1e-12;

/*
{
  "責務": {
    "validate_distribution": "着手確率分布が空でなく、各値が有限で0以上、合計が1であることを検査する"
  },
  "処理": [
    "空でないことを確認する",
    "各値が有限かつ0以上であることを確認する",
    "合計が1の許容誤差内であることを確認する"
  ],
  "引数": {
    "probs": "検査する確率分布"
  },
  "戻り値": {},
  "エラー": {
    "std::invalid_argument": "空、値が不正、または合計が1でない"
  }
}
*/
void validate_distribution(const std::vector<double>& probs) {
    if (probs.empty())
        throw std::invalid_argument("probability distribution is empty");
    double sum = 0.0;
    for (const double p : probs) {
        if (!std::isfinite(p) || p < 0.0)
            throw std::invalid_argument("probability must be finite and non-negative");
        sum += p;
    }
    if (std::fabs(sum - 1.0) > kDistributionTolerance)
        throw std::invalid_argument("probabilities must sum to 1");
}

} /* namespace */

/*
{
  "責務": {
    "validate_strength_boundaries": "棋力段階の境界値が、要素数・有限性・狭義の昇順を満たすことを検査する"
  },
  "処理": [
    "要素数が kShougiManLevelCount - 1 であることを確認する",
    "各値が有限であることを確認する",
    "前の値より大きいことを確認する"
  ],
  "引数": {
    "boundaries": "段階の境界値（昇順の3つの値）"
  },
  "戻り値": {},
  "エラー": {
    "std::invalid_argument": "要素数が違う、値が有限でない、または昇順でない"
  }
}
*/
void validate_strength_boundaries(const std::vector<double>& boundaries) {
    if (boundaries.size() != kShougiManLevelCount - 1)
        throw std::invalid_argument("strength boundaries must have kShougiManLevelCount - 1 values");
    for (std::size_t i = 0; i < boundaries.size(); ++i) {
        if (!std::isfinite(boundaries[i]))
            throw std::invalid_argument("strength boundary must be finite");
        /* 前の境界値より大きい必要がある */
        if (i > 0 && boundaries[i] <= boundaries[i - 1])
            throw std::invalid_argument("strength boundaries must be strictly ascending");
    }
}

/*
{
  "責務": {
    "assign_strength_level": "ソース内レーティングを、境界値に基づいて棋力段階へ振り分ける"
  },
  "処理": [
    "境界値を検査する",
    "レーティングが有限か確認し、有限でなければ振り分けない",
    "境界値より小さい所から順に段階を決める（境界値と等しい値は上の段階へ入る）"
  ],
  "引数": {
    "rating": "ソース内レーティング",
    "boundaries": "段階の境界値"
  },
  "戻り値": {
    "level": "棋力段階（1始まり）。レーティングが有限でなければ std::nullopt"
  },
  "エラー": {
    "std::invalid_argument": "境界値が不正"
  }
}
*/
std::optional<int> assign_strength_level(const double rating, const std::vector<double>& boundaries) {
    validate_strength_boundaries(boundaries);
    /* 有限でないレーティングは振り分けない */
    if (!std::isfinite(rating))
        return std::nullopt;
    for (std::size_t i = 0; i < boundaries.size(); ++i) {
        if (rating < boundaries[i])
            return static_cast<int>(i) + 1;
    }
    return static_cast<int>(boundaries.size()) + 1;
}

/*
{
  "責務": {
    "classify_game": "棋譜1局を、人間同士で両者が同じ棋力段階に入る対局だけ採用する"
  },
  "処理": [
    "境界値を検査する",
    "AI・bot の対局を除外する",
    "人間だと確認できていない対局を除外する",
    "どちらかのレーティングが未取得なら除外する",
    "両者の段階が異なれば除外する（段階をまたぐ対局はどの段階の学習にも使わない）",
    "一致した段階を採用する"
  ],
  "引数": {
    "record": "判定する棋譜1局",
    "boundaries": "段階の境界値"
  },
  "戻り値": {
    "classification": "振り分け結果（段階と理由）"
  },
  "エラー": {
    "std::invalid_argument": "境界値が不正"
  }
}
*/
GameClassification classify_game(const HumanGameRecord& record, const std::vector<double>& boundaries) {
    validate_strength_boundaries(boundaries);
    if (record.is_ai_or_bot)
        return {std::nullopt, "ai_or_bot"};
    if (!record.human_verified)
        return {std::nullopt, "not_verified"};
    if (!record.rating_sente.has_value() || !record.rating_gote.has_value())
        return {std::nullopt, "unrated"};

    const std::optional<int> sente = assign_strength_level(*record.rating_sente, boundaries);
    const std::optional<int> gote = assign_strength_level(*record.rating_gote, boundaries);
    if (!sente.has_value() || !gote.has_value())
        return {std::nullopt, "unrated"};
    if (*sente != *gote)
        return {std::nullopt, "mixed_levels"};
    return {sente, "included"};
}

/*
{
  "責務": {
    "normalize_distribution": "非負の重みを、合計1の着手確率分布へ正規化する"
  },
  "処理": [
    "空でなく、全ての重みが有限かつ0以上であることを確認する",
    "合計が有限で正であることを確認する",
    "各重みを合計で割る"
  ],
  "引数": {
    "weights": "着手ごとの非負の重み"
  },
  "戻り値": {
    "probs": "合計1の確率分布"
  },
  "エラー": {
    "std::invalid_argument": "空、負の値・有限でない値を含む、または合計が0"
  }
}
*/
std::vector<double> normalize_distribution(const std::vector<double>& weights) {
    if (weights.empty())
        throw std::invalid_argument("weights are empty");
    double sum = 0.0;
    for (const double w : weights) {
        if (!std::isfinite(w) || w < 0.0)
            throw std::invalid_argument("weight must be finite and non-negative");
        sum += w;
    }
    if (!std::isfinite(sum) || sum <= 0.0)
        throw std::invalid_argument("weights must have a positive finite sum");
    std::vector<double> probs;
    probs.reserve(weights.size());
    for (const double w : weights)
        probs.push_back(w / sum);
    return probs;
}

/*
{
  "責務": {
    "apply_temperature": "確率分布に温度を掛け、温度が低いほど高い確率の手へ寄せた分布を返す"
  },
  "処理": [
    "分布と温度を検査する",
    "確率が正の要素について log(p) / temperature を求める",
    "最大値を引いてから指数を取り、正規化する（確率0の要素は0のまま）"
  ],
  "引数": {
    "probs": "合計1の確率分布",
    "temperature": "温度。1で元の分布と同じ"
  },
  "戻り値": {
    "probs": "温度を掛けた後の合計1の確率分布"
  },
  "エラー": {
    "std::invalid_argument": "温度が正の有限値でない、または分布が不正"
  }
}
*/
std::vector<double> apply_temperature(const std::vector<double>& probs, const double temperature) {
    validate_distribution(probs);
    if (!std::isfinite(temperature) || temperature <= 0.0)
        throw std::invalid_argument("temperature must be a positive finite value");

    /* log(p) を温度で割った値。確率0の要素は log が定義できないので扱わない */
    std::vector<double> scaled(probs.size(), 0.0);
    double max_scaled = -std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < probs.size(); ++i) {
        if (probs[i] > 0.0) {
            scaled[i] = std::log(probs[i]) / temperature;
            max_scaled = std::max(max_scaled, scaled[i]);
        }
    }
    std::vector<double> weights(probs.size(), 0.0);
    for (std::size_t i = 0; i < probs.size(); ++i) {
        if (probs[i] > 0.0)
            weights[i] = std::exp(scaled[i] - max_scaled);
    }
    return normalize_distribution(weights);
}

/*
{
  "責務": {
    "cross_entropy_loss": "実際に指された手に対する交差エントロピー -log(p) を求める"
  },
  "処理": [
    "分布と着手番号を検査する",
    "その手の確率を下限で丸める（0で無限大にしない）",
    "負の対数を返す"
  ],
  "引数": {
    "probs": "合計1の確率分布",
    "actual_index": "実際に指された手の番号"
  },
  "戻り値": {
    "loss": "交差エントロピー（0以上の有限値）"
  },
  "エラー": {
    "std::out_of_range": "actual_index が分布の要素数以上"
  }
}
*/
double cross_entropy_loss(const std::vector<double>& probs, const std::size_t actual_index) {
    validate_distribution(probs);
    if (actual_index >= probs.size())
        throw std::out_of_range("actual_index is out of range");
    return -std::log(std::max(probs[actual_index], kMinProbability));
}

/*
{
  "責務": {
    "rank_moves": "確率の高い順に着手番号を並べる"
  },
  "処理": [
    "分布を検査する",
    "確率の降順に並べる（同じ確率の手は番号の昇順。結果を決定的にする）"
  ],
  "引数": {
    "probs": "合計1の確率分布"
  },
  "戻り値": {
    "ranking": "着手番号の並び（先頭が最も確率の高い手）"
  },
  "エラー": {
    "std::invalid_argument": "分布が空、または不正"
  }
}
*/
std::vector<std::size_t> rank_moves(const std::vector<double>& probs) {
    validate_distribution(probs);
    std::vector<std::size_t> ranking(probs.size());
    std::iota(ranking.begin(), ranking.end(), std::size_t{0});
    /* stable_sort なので、同じ確率の手は元の番号順のまま並ぶ */
    std::stable_sort(ranking.begin(), ranking.end(),
                     [&probs](const std::size_t a, const std::size_t b) { return probs[a] > probs[b]; });
    return ranking;
}

/*
{
  "責務": {
    "top_k_contains": "実際に指された手が、確率の上位 k 手に入っているかを判定する"
  },
  "処理": [
    "k が1以上であることを確認する",
    "分布と着手番号を検査する",
    "rank_moves で並べ、先頭 k 手に actual_index があるかを調べる"
  ],
  "引数": {
    "probs": "合計1の確率分布",
    "actual_index": "実際に指された手の番号",
    "k": "上位の手数"
  },
  "戻り値": {
    "contained": "上位 k 手に含まれていれば true"
  },
  "エラー": {
    "std::invalid_argument": "k が0、または分布が不正",
    "std::out_of_range": "actual_index が分布の要素数以上"
  }
}
*/
bool top_k_contains(const std::vector<double>& probs, const std::size_t actual_index, const std::size_t k) {
    if (k == 0)
        throw std::invalid_argument("k must be at least 1");
    validate_distribution(probs);
    if (actual_index >= probs.size())
        throw std::out_of_range("actual_index is out of range");
    const std::vector<std::size_t> ranking = rank_moves(probs);
    const std::size_t limit = std::min(k, ranking.size());
    for (std::size_t i = 0; i < limit; ++i) {
        if (ranking[i] == actual_index)
            return true;
    }
    return false;
}

/*
{
  "責務": {
    "select_argmax": "確率が最も高い手を選ぶ（研究用 preset の argmax）"
  },
  "処理": [
    "rank_moves の先頭を返す（同点なら着手番号の小さい手）"
  ],
  "引数": {
    "probs": "合計1の確率分布"
  },
  "戻り値": {
    "move_index": "選んだ着手番号"
  },
  "エラー": {
    "std::invalid_argument": "分布が空、または不正"
  }
}
*/
std::size_t select_argmax(const std::vector<double>& probs) {
    return rank_moves(probs).front();
}

/*
{
  "責務": {
    "select_top_k_sample": "確率の上位 k 手の中から、確率に比例して1手を選ぶ（研究用 preset の top-k sampling）"
  },
  "処理": [
    "random_unit が 0 以上 1 未満であることを確認する",
    "上位 k 手を取り出し、それらの合計で目標値を決める",
    "累積確率が目標値を初めて超えた手を選ぶ"
  ],
  "引数": {
    "probs": "合計1の確率分布",
    "k": "候補にする上位の手数",
    "random_unit": "0以上1未満の一様乱数。呼び出し側が与えるので結果を再現できる"
  },
  "戻り値": {
    "move_index": "選んだ着手番号"
  },
  "エラー": {
    "std::invalid_argument": "k が0、random_unit が範囲外、または分布が不正"
  },
  "補足": [
    "乱数は人間棋譜から学習した分布を再現するための sampling に使う。一様乱数で手を選ぶ方式ではない"
  ]
}
*/
std::size_t select_top_k_sample(const std::vector<double>& probs, const std::size_t k, const double random_unit) {
    if (k == 0)
        throw std::invalid_argument("k must be at least 1");
    if (!(random_unit >= 0.0 && random_unit < 1.0))
        throw std::invalid_argument("random_unit must be in [0, 1)");
    const std::vector<std::size_t> ranking = rank_moves(probs);
    const std::size_t limit = std::min(k, ranking.size());

    /* 上位 k 手の合計。最大の確率は正なので合計も正になる */
    double total = 0.0;
    for (std::size_t i = 0; i < limit; ++i)
        total += probs[ranking[i]];

    /* 累積確率が目標値を初めて超えた手を選ぶ */
    const double target = random_unit * total;
    double cumulative = 0.0;
    for (std::size_t i = 0; i < limit; ++i) {
        cumulative += probs[ranking[i]];
        if (target < cumulative)
            return ranking[i];
    }
    /* 浮動小数点の誤差で届かなかった時は、最後の候補を選ぶ */
    return ranking[limit - 1];
}

/*
{
  "責務": {
    "add_policy_observation": "held-out 局面1件の着手分布と実際の人間の手を、評価集計へ加える"
  },
  "処理": [
    "分布と着手番号を検査する",
    "実際の手が順位表の何番目かで、Top-1 / Top-3 / Top-5 の的中を判定する",
    "交差エントロピーを加算する",
    "件数を1増やす"
  ],
  "引数": {
    "metrics": "加算先の集計",
    "probs": "合計1の確率分布",
    "actual_index": "実際に指された手の番号"
  },
  "戻り値": {},
  "副作用": {
    "metrics": "件数・的中数・交差エントロピー合計を更新する"
  },
  "エラー": {
    "std::invalid_argument": "分布が不正",
    "std::out_of_range": "actual_index が分布の要素数以上"
  }
}
*/
void add_policy_observation(PolicyMetrics& metrics, const std::vector<double>& probs, const std::size_t actual_index) {
    validate_distribution(probs);
    if (actual_index >= probs.size())
        throw std::out_of_range("actual_index is out of range");

    const std::vector<std::size_t> ranking = rank_moves(probs);
    const auto found = std::find(ranking.begin(), ranking.end(), actual_index);
    const std::size_t position = static_cast<std::size_t>(found - ranking.begin());
    if (position < 1)
        ++metrics.top1_hits;
    if (position < 3)
        ++metrics.top3_hits;
    if (position < 5)
        ++metrics.top5_hits;

    metrics.cross_entropy_sum += cross_entropy_loss(probs, actual_index);
    ++metrics.sample_count;
}

/*
{
  "責務": {
    "top1_accuracy": "Top-1 の的中率を返す"
  },
  "処理": [
    "件数が0なら 0.0 を返す",
    "的中数を件数で割る"
  ],
  "引数": {
    "metrics": "集計"
  },
  "戻り値": {
    "rate": "的中率"
  }
}
*/
double top1_accuracy(const PolicyMetrics& metrics) {
    if (metrics.sample_count == 0)
        return 0.0;
    return static_cast<double>(metrics.top1_hits) / static_cast<double>(metrics.sample_count);
}

/*
{
  "責務": {
    "top3_recall": "Top-3 の再現率を返す"
  },
  "処理": [
    "件数が0なら 0.0 を返す",
    "上位3手の的中数を件数で割る"
  ],
  "引数": {
    "metrics": "集計"
  },
  "戻り値": {
    "rate": "再現率"
  }
}
*/
double top3_recall(const PolicyMetrics& metrics) {
    if (metrics.sample_count == 0)
        return 0.0;
    return static_cast<double>(metrics.top3_hits) / static_cast<double>(metrics.sample_count);
}

/*
{
  "責務": {
    "top5_recall": "Top-5 の再現率を返す"
  },
  "処理": [
    "件数が0なら 0.0 を返す",
    "上位5手の的中数を件数で割る"
  ],
  "引数": {
    "metrics": "集計"
  },
  "戻り値": {
    "rate": "再現率"
  }
}
*/
double top5_recall(const PolicyMetrics& metrics) {
    if (metrics.sample_count == 0)
        return 0.0;
    return static_cast<double>(metrics.top5_hits) / static_cast<double>(metrics.sample_count);
}

/*
{
  "責務": {
    "mean_cross_entropy": "交差エントロピーの平均を返す"
  },
  "処理": [
    "件数が0なら 0.0 を返す",
    "合計を件数で割る"
  ],
  "引数": {
    "metrics": "集計"
  },
  "戻り値": {
    "loss": "平均の交差エントロピー"
  }
}
*/
double mean_cross_entropy(const PolicyMetrics& metrics) {
    if (metrics.sample_count == 0)
        return 0.0;
    return metrics.cross_entropy_sum / static_cast<double>(metrics.sample_count);
}

} /* namespace kadoka::shogi::training */
