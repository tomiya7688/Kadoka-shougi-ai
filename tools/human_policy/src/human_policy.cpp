#include "kadoka/human_policy/human_policy.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>
#include <utility>

namespace kadoka::human_policy {
namespace {

/* {
  "責務": { "validate_boundaries": "棋力帯の境界値が個数・有限性・昇順の条件を満たすかを検査する" },
  "処理": [
    "要素数が kLevelCount - 1 かを検査する",
    "各値が有限かを検査する",
    "隣り合う値が狭義の昇順かを検査する"
  ],
  "引数": { "boundaries": "検査する境界値の列" },
  "戻り値": {},
  "副作用": [ "なし" ],
  "エラー": { "std::invalid_argument": "いずれかの条件に違反する場合" }
} */
void validate_boundaries(std::span<const double> boundaries) {
    if (boundaries.size() != kLevelCount - 1)
        throw std::invalid_argument("strength boundaries must contain kLevelCount - 1 values");
    for (std::size_t i = 0; i < boundaries.size(); ++i) {
        if (!std::isfinite(boundaries[i]))
            throw std::invalid_argument("strength boundary must be finite");
        // 同じ値が2つあると棋力帯が空になるため、狭義の昇順だけを許す。
        if (i > 0 && !(boundaries[i - 1] < boundaries[i]))
            throw std::invalid_argument("strength boundaries must be strictly ascending");
    }
}

/* {
  "責務": { "validate_observation": "1局面の方策分布と人間の手の添字が指標計算に使える形かを検査する" },
  "処理": [
    "確率の列が空でないことを検査する",
    "人間の手の添字が範囲内かを検査する",
    "各確率が有限で0以上かを検査する",
    "確率の合計が1から kProbabilitySumTolerance 以内かを検査する"
  ],
  "引数": { "observation": "検査する局面" },
  "戻り値": {},
  "副作用": [ "なし" ],
  "エラー": { "std::invalid_argument": "いずれかの条件に違反する場合" }
} */
void validate_observation(const PolicyObservation& observation) {
    const auto& probabilities = observation.probabilities;
    if (probabilities.empty())
        throw std::invalid_argument("policy observation must have at least one legal move");
    if (observation.actual_index >= probabilities.size())
        throw std::invalid_argument("actual_index is out of range");
    double total = 0.0;
    for (const double probability : probabilities) {
        if (!std::isfinite(probability) || probability < 0.0)
            throw std::invalid_argument("policy probability must be finite and non-negative");
        total += probability;
    }
    if (std::abs(total - 1.0) > kProbabilitySumTolerance)
        throw std::invalid_argument("policy probabilities must sum to 1");
}

/* {
  "責務": { "human_move_rank": "人間の手の順位を数える（同点の手は人間の手より上位として数える）" },
  "処理": [
    "人間の手以外で、確率が人間の手以上の手の個数を数える",
    "その個数に1を足して順位とする"
  ],
  "引数": { "observation": "検証済みの局面" },
  "戻り値": { "rank": "1 始まりの順位" },
  "副作用": [ "なし" ],
  "エラー": { "なし": "呼び出し前に validate_observation で検査済みであること" },
  "補足": [
    "同点を人間の手に有利に数えると一致率が甘くなるため、同点は不利側に数える"
  ]
} */
std::size_t human_move_rank(const PolicyObservation& observation) {
    const double actual = observation.probabilities[observation.actual_index];
    std::size_t better_or_equal = 0;
    for (std::size_t i = 0; i < observation.probabilities.size(); ++i) {
        if (i != observation.actual_index && observation.probabilities[i] >= actual)
            ++better_or_equal;
    }
    return better_or_equal + 1;
}

/* {
  "責務": { "valid_scored": "有限のスコアを持つ候補だけを、元の順序を保って取り出す" },
  "処理": [ "非有限のスコアを除外する", "残りを元の順序で返す" ],
  "引数": { "candidates": "スコア付きの候補手" },
  "戻り値": { "valid": "有効な候補の列" },
  "副作用": [ "なし" ],
  "エラー": { "なし": "非有限のスコアは例外にせず除外する" }
} */
std::vector<move_selector::ScoredMove> valid_scored(std::span<const move_selector::ScoredMove> candidates) {
    std::vector<move_selector::ScoredMove> valid;
    valid.reserve(candidates.size());
    for (const auto& candidate : candidates) {
        if (std::isfinite(candidate.score))
            valid.push_back(candidate);
    }
    return valid;
}

} // namespace

std::optional<std::size_t> assign_strength_level(const double rating, std::span<const double> boundaries) {
    validate_boundaries(boundaries);
    // Ratingが読めない対局者は、棋力帯を推測せずに除外する。
    if (!std::isfinite(rating))
        return std::nullopt;
    // 境界以下の個数が棋力帯の添字になる（境界の値そのものは上の帯に入る）。
    std::size_t index = 0;
    for (const double boundary : boundaries) {
        if (rating >= boundary)
            ++index;
    }
    return index;
}

std::optional<std::size_t> assign_mover_level(const bool sente_to_move, const double sente_rating,
                                              const double gote_rating, std::span<const double> boundaries) {
    // 相手の棋力は使わず、着手者本人の対局時点の Rating だけで決める。
    return assign_strength_level(sente_to_move ? sente_rating : gote_rating, boundaries);
}

LevelDatasetSummary count_level_dataset(std::span<const HumanGame> games, std::span<const double> boundaries) {
    // 境界の検査は assign_strength_level と同じ規則を、手を数える前に一度だけ行う。
    LevelDatasetSummary summary;
    if (boundaries.size() != kLevelCount - 1)
        throw std::invalid_argument("boundaries must have kLevelCount - 1 values");
    for (std::size_t i = 0; i < boundaries.size(); ++i) {
        if (!std::isfinite(boundaries[i]))
            throw std::invalid_argument("boundaries must be finite");
        if (i > 0 && !(boundaries[i - 1] < boundaries[i]))
            throw std::invalid_argument("boundaries must be strictly ascending");
    }

    for (const HumanGame& game : games) {
        // 教師に使えない棋譜（自己対局・エンジン対局・AI 棋譜など）は数えない。
        if (classify_training_use(game) != TrainingUse::policy_teacher)
            continue;

        // 帯ごとに、この棋譜が1手以上入ったかを記録する。
        std::array<bool, kLevelCount> touched{};
        for (std::size_t ply = 0; ply < game.moves.size(); ++ply) {
            // 将棋は先手から始まるため、0始まりの偶数の手は先手の着手とする。
            // 相手の棋力は使わず、着手者本人の棋力だけで帯を決める（assign_mover_level と同じ規則）。
            const bool sente_to_move = (ply % 2 == 0);
            const std::optional<double> mover_rating =
                sente_to_move ? game.player_strength_sente : game.player_strength_gote;
            const std::optional<std::size_t> level =
                mover_rating.has_value() ? assign_strength_level(*mover_rating, boundaries) : std::nullopt;
            if (!level.has_value()) {
                ++summary.unassigned_moves;
                continue;
            }
            ++summary.levels[*level].moves;
            touched[*level] = true;
        }
        for (std::size_t level = 0; level < kLevelCount; ++level) {
            if (touched[level])
                ++summary.levels[level].games;
        }
    }
    return summary;
}

PolicyMetrics compute_policy_metrics(std::span<const PolicyObservation> observations) {
    if (observations.empty())
        throw std::invalid_argument("policy metrics need at least one observation");

    PolicyMetrics metrics;
    metrics.count = observations.size();
    std::size_t top1 = 0;
    std::size_t top3 = 0;
    std::size_t top5 = 0;
    double cross_entropy_sum = 0.0;
    for (const auto& observation : observations) {
        validate_observation(observation);
        const std::size_t rank = human_move_rank(observation);
        if (rank <= 1)
            ++top1;
        if (rank <= 3)
            ++top3;
        if (rank <= 5)
            ++top5;
        // 確率0の人間の手は平滑化せず、無限大の負の対数確率として残す。
        const double probability = observation.probabilities[observation.actual_index];
        cross_entropy_sum += probability > 0.0 ? -std::log(probability) : std::numeric_limits<double>::infinity();
    }

    const auto count = static_cast<double>(metrics.count);
    metrics.top1_accuracy = static_cast<double>(top1) / count;
    metrics.top3_recall = static_cast<double>(top3) / count;
    metrics.top5_recall = static_cast<double>(top5) / count;
    metrics.mean_cross_entropy = cross_entropy_sum / count;
    return metrics;
}

LevelCrossEvaluation compute_level_cross_evaluation(
    const std::array<std::array<std::vector<PolicyObservation>, kLevelCount>, kLevelCount>& observations) {
    LevelCrossEvaluation evaluation;
    for (std::size_t model = 0; model < kLevelCount; ++model) {
        for (std::size_t data = 0; data < kLevelCount; ++data)
            evaluation.metrics[model][data] = compute_policy_metrics(observations[model][data]);
    }

    for (std::size_t data = 0; data < kLevelCount; ++data) {
        // 同じ局面の帯では、モデルごとに件数が揃っていることを求める（条件の違う比較を防ぐ）。
        const std::size_t expected_count = evaluation.metrics[0][data].count;
        for (std::size_t model = 1; model < kLevelCount; ++model) {
            if (evaluation.metrics[model][data].count != expected_count)
                throw std::invalid_argument("models must be evaluated on the same number of held-out observations");
        }

        // 同じ帯のモデルが、他の全帯より厳密に大きい Top-1 を持つかを判定する（同点は不合格）。
        bool strictly_best = true;
        const double own_top1 = evaluation.metrics[data][data].top1_accuracy;
        for (std::size_t model = 0; model < kLevelCount; ++model) {
            if (model != data && own_top1 <= evaluation.metrics[model][data].top1_accuracy)
                strictly_best = false;
        }
        evaluation.diagonal_strictly_best[data] = strictly_best;
    }
    return evaluation;
}

TemperatureSelector::TemperatureSelector(const double temperature, const std::uint64_t seed)
    : temperature_(temperature), rng_(seed) {
    if (!std::isfinite(temperature) || temperature <= 0.0)
        throw std::invalid_argument("temperature must be finite and greater than 0");
}

std::string TemperatureSelector::name() const {
    return "temperature";
}

std::optional<shogi::Move> TemperatureSelector::select(std::span<const move_selector::ScoredMove> candidates) {
    const auto valid = valid_scored(candidates);
    if (valid.empty())
        return std::nullopt;

    // 最大値を引いてから指数を取り、オーバーフローを防ぐ。
    double best = valid.front().score;
    for (const auto& candidate : valid)
        best = std::max(best, candidate.score);
    std::vector<double> weights;
    weights.reserve(valid.size());
    double total = 0.0;
    for (const auto& candidate : valid) {
        const double weight = std::exp((candidate.score - best) / temperature_);
        weights.push_back(weight);
        total += weight;
    }

    // 2^53 で割って [0, 1) の一様な値を作る。標準ライブラリの分布は実装依存のため使わない。
    const double unit = static_cast<double>(rng_() >> 11) * (1.0 / 9007199254740992.0);
    const double target = unit * total;
    double cumulative = 0.0;
    for (std::size_t i = 0; i < valid.size(); ++i) {
        cumulative += weights[i];
        if (target < cumulative)
            return valid[i].move;
    }
    // 浮動小数の誤差で累積が届かなかった場合は最後の候補を選ぶ。
    return valid.back().move;
}

void validate_player_isolation(std::span<const PlayerSplitEntry> entries) {
    // プレイヤーのキーごとに、最初に見た分割を覚えておく。
    std::map<std::string, dataset::SplitName> first_split;
    for (const auto& entry : entries) {
        if (entry.player_key.empty())
            throw std::invalid_argument("player_key must not be empty");
        const auto [it, inserted] = first_split.emplace(entry.player_key, entry.split);
        if (!inserted && it->second != entry.split)
            throw std::runtime_error("player appears in more than one split (leakage)");
    }
}

} // namespace kadoka::human_policy
