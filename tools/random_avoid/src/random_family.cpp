#include "kadoka/random_avoid/random_family.hpp"

#include "kadoka/bad_move/bad_move_evaluator.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::random_avoid {
namespace {

/* 乱数の版。0以上1未満の実数の作り方を識別する（分布の再現に使う） */
constexpr std::string_view kUnitRngVersion = "mt19937_64_unit_v1";

/* 確率の合計が1からこの値以上離れたら不正とみなす */
constexpr double kProbabilitySumTolerance = 1e-9;

/*
{
  "責務": "is_finite_positive: 値が有限かつ 0 より大きいかを判定する",
  "引数": {
    "value": "判定する値"
  },
  "戻り値": {
    "ok": "有限かつ 0 より大きいならtrue"
  },
  "副作用": "なし",
  "エラー": "なし"
}
*/
bool is_finite_positive(const double value) noexcept {
    return std::isfinite(value) && value > 0.0;
}

/*
{
  "責務": "is_unit_interval: 値が有限で [0, 1] に入るかを判定する",
  "引数": {
    "value": "判定する値"
  },
  "戻り値": {
    "ok": "有限かつ [0, 1] ならtrue"
  },
  "副作用": "なし",
  "エラー": "なし"
}
*/
bool is_unit_interval(const double value) noexcept {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

/*
{
  "責務": "draw_unit: 乱数源から [0, 1) の実数を作る（処理系に依存しない作り方）",
  "処理": ["64ビットの乱数の上位53ビットを 2^-53 倍する"],
  "引数": {
    "rng": "乱数源（状態が進む）"
  },
  "戻り値": {
    "unit": "[0, 1) の実数"
  },
  "副作用": "rng の状態を進める",
  "エラー": "なし"
}
*/
double draw_unit(std::mt19937_64& rng) noexcept {
    return static_cast<double>(rng() >> 11) * (1.0 / 9007199254740992.0);
}

/*
{
  "責務": "index_by_cdf: 確率の列の累積分布で、一様な実数 u に対応する添字を求める",
  "処理": ["累積和が u を初めて超える添字を返す", "丸め誤差で超えなければ最後の添字を返す"],
  "引数": {
    "probabilities": "非負の確率の列（合計は 1 に近い）",
    "u": "[0, 1) の実数"
  },
  "戻り値": {
    "index": "選ばれた添字（列が空なら 0 だが呼び出し側で空を除く）"
  },
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::size_t index_by_cdf(const std::vector<double>& probabilities, const double u) noexcept {
    double cumulative = 0.0;
    for (std::size_t i = 0; i < probabilities.size(); ++i) {
        cumulative += probabilities[i];
        if (u < cumulative)
            return i;
    }
    return probabilities.empty() ? 0 : probabilities.size() - 1;
}

/*
{
  "責務": "make_decision: 抽選の共通の由来（seed・版・評価器名・候補）を持つ決定を作る",
  "引数": {
    "key": "参加者ごとに固定の seed の元",
    "game_id": "対局の識別子",
    "ply": "手数",
    "evaluator_name": "使った評価の表示名",
    "candidates": "抽選の対象となった手"
  },
  "戻り値": {
    "decision": "選択前の決定（selected・probability は未設定）"
  },
  "副作用": "なし",
  "エラー": "なし"
}
*/
RandomDecision make_decision(const RandomSeedKey& key, const std::uint64_t game_id, const std::uint64_t ply,
                             std::string evaluator_name, std::span<const Move> candidates) {
    RandomDecision decision{};
    decision.candidates.assign(candidates.begin(), candidates.end());
    decision.seed = derive_seed(key, game_id, ply);
    decision.evaluator_name = std::move(evaluator_name);
    decision.rng_version = std::string(kUnitRngVersion);
    return decision;
}

} /* namespace */

/*
{
  "責務": "validate_family_config: Random Family の設定が範囲内か検査する",
  "処理": ["temperature が有限かつ 0 より大きいか確かめる", "epsilon が [0, 1] の有限値か確かめる", "lambda が有限かつ 0 以上か確かめる"],
  "引数": {
    "config": "検査する設定"
  },
  "戻り値": {},
  "副作用": "なし",
  "エラー": {
    "std::invalid_argument": "いずれかの値が範囲外または非有限の場合"
  }
}
*/
void validate_family_config(const RandomFamilyConfig& config) {
    if (!is_finite_positive(config.temperature))
        throw std::invalid_argument("RandomFamilyConfig: temperature must be finite and greater than 0");
    if (!is_unit_interval(config.epsilon))
        throw std::invalid_argument("RandomFamilyConfig: epsilon must be finite in [0, 1]");
    if (!std::isfinite(config.lambda) || config.lambda < 0.0)
        throw std::invalid_argument("RandomFamilyConfig: lambda must be finite and non-negative");
}

/*
{
  "責務": "family_name: 方式の provenance 用の名前を返す",
  "引数": {
    "kind": "方式の種類"
  },
  "戻り値": {
    "name": "pure_uniform_random_v1 など、方式ごとの名前"
  },
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::string_view family_name(const RandomFamilyKind kind) noexcept {
    switch (kind) {
    case RandomFamilyKind::uniform:
        return "pure_uniform_random_v1";
    case RandomFamilyKind::random_avoid:
        return "pure_random_avoid_v1";
    case RandomFamilyKind::softmax:
        return "pure_softmax_move_sampling_v1";
    case RandomFamilyKind::epsilon_greedy:
        return "pure_epsilon_greedy_v1";
    case RandomFamilyKind::rank:
        return "pure_rank_sampling_v1";
    }
    return "pure_uniform_random_v1";
}

/*
{
  "責務": "choose_softmax: softmax の確率で1手を選ぶ（R2）",
  "処理": [
    "入力を検査する",
    "評価値を温度で割り最大値を引いて指数を取り、正規化して確率にする",
    "seed から一様な実数を作り累積分布で手を決める"
  ],
  "引数": {
    "key": "参加者ごとに固定の seed の元",
    "game_id": "対局の識別子",
    "ply": "手数",
    "legal_moves": "合法手の列",
    "scores": "legal_moves と同じ順の評価値",
    "temperature": "温度 T"
  },
  "戻り値": {
    "decision": "抽選の結果と由来"
  },
  "副作用": "なし",
  "エラー": {
    "std::invalid_argument": "件数の不一致、非有限の評価値、温度の範囲外"
  }
}
*/
RandomDecision choose_softmax(const RandomSeedKey& key, const std::uint64_t game_id, const std::uint64_t ply,
                              std::span<const Move> legal_moves, std::span<const double> scores,
                              const double temperature) {
    if (!is_finite_positive(temperature))
        throw std::invalid_argument("choose_softmax: temperature must be finite and greater than 0");
    if (scores.size() != legal_moves.size())
        throw std::invalid_argument("choose_softmax: scores must match legal_moves in size");
    for (const double score : scores) {
        if (!std::isfinite(score))
            throw std::invalid_argument("choose_softmax: scores must be finite");
    }

    RandomDecision decision = make_decision(key, game_id, ply, "softmax_scores", legal_moves);
    if (legal_moves.empty())
        return decision;

    const double max_score = *std::max_element(scores.begin(), scores.end());
    std::vector<double> probabilities(scores.size());
    double total = 0.0;
    for (std::size_t i = 0; i < scores.size(); ++i) {
        /* 最大値を引いてから指数を取り、大きい評価値での桁あふれを防ぐ。 */
        probabilities[i] = std::exp((scores[i] - max_score) / temperature);
        total += probabilities[i];
    }
    for (double& probability : probabilities)
        probability /= total;

    std::mt19937_64 rng(decision.seed);
    const std::size_t index = index_by_cdf(probabilities, draw_unit(rng));
    decision.selected = legal_moves[index];
    decision.probability = probabilities[index];
    return decision;
}

/*
{
  "責務": "choose_epsilon_greedy: 確率 1-epsilon で最善手、残りで一様抽選する（R4）",
  "処理": [
    "入力を検査する",
    "seed から u を作り、u < 1-epsilon なら最善手、そうでなければ合法手から一様に選ぶ",
    "選んだ手の確率を記録する"
  ],
  "引数": {
    "key": "参加者ごとに固定の seed の元",
    "game_id": "対局の識別子",
    "ply": "手数",
    "legal_moves": "合法手の列",
    "best_move": "最善手",
    "epsilon": "乱択の確率"
  },
  "戻り値": {
    "decision": "抽選の結果と由来"
  },
  "副作用": "なし",
  "エラー": {
    "std::invalid_argument": "epsilon の範囲外、または最善手が合法手に無い場合"
  }
}
*/
RandomDecision choose_epsilon_greedy(const RandomSeedKey& key, const std::uint64_t game_id, const std::uint64_t ply,
                                     std::span<const Move> legal_moves, const Move& best_move, const double epsilon) {
    if (!is_unit_interval(epsilon))
        throw std::invalid_argument("choose_epsilon_greedy: epsilon must be finite in [0, 1]");

    RandomDecision decision = make_decision(key, game_id, ply, "epsilon_greedy_best", legal_moves);
    if (legal_moves.empty())
        return decision;

    const auto best_it = std::find_if(legal_moves.begin(), legal_moves.end(), [&best_move](const Move& move) {
        return kadoka::bad_move::same_move(move, best_move);
    });
    if (best_it == legal_moves.end())
        throw std::invalid_argument("choose_epsilon_greedy: best_move must be one of legal_moves");
    const std::size_t best_index = static_cast<std::size_t>(best_it - legal_moves.begin());

    const double count = static_cast<double>(legal_moves.size());
    std::mt19937_64 rng(decision.seed);
    if (draw_unit(rng) < 1.0 - epsilon) {
        decision.selected = legal_moves[best_index];
    } else {
        /* 乱択の一様な添字。丸めで件数に届いた場合は最後の手にする。 */
        const std::size_t index = std::min(static_cast<std::size_t>(draw_unit(rng) * count), legal_moves.size() - 1);
        decision.selected = legal_moves[index];
    }

    const bool selected_is_best = kadoka::bad_move::same_move(*decision.selected, best_move);
    decision.probability = selected_is_best ? 1.0 - epsilon + epsilon / count : epsilon / count;
    return decision;
}

/*
{
  "責務": "choose_rank: 評価順位の確率で1手を選ぶ（R5）",
  "処理": [
    "lambda を検査する",
    "順位 r の重み exp(-lambda * r) を正規化する",
    "seed から u を作り累積分布で順位を決める"
  ],
  "引数": {
    "key": "参加者ごとに固定の seed の元",
    "game_id": "対局の識別子",
    "ply": "手数",
    "ranked_moves": "評価の良い順の合法手（先頭が最善）",
    "lambda": "減衰係数"
  },
  "戻り値": {
    "decision": "抽選の結果と由来"
  },
  "副作用": "なし",
  "エラー": {
    "std::invalid_argument": "lambda が有限かつ 0 以上でない場合"
  }
}
*/
RandomDecision choose_rank(const RandomSeedKey& key, const std::uint64_t game_id, const std::uint64_t ply,
                           std::span<const Move> ranked_moves, const double lambda) {
    if (!std::isfinite(lambda) || lambda < 0.0)
        throw std::invalid_argument("choose_rank: lambda must be finite and non-negative");

    RandomDecision decision = make_decision(key, game_id, ply, "rank_order", ranked_moves);
    if (ranked_moves.empty())
        return decision;

    std::vector<double> probabilities(ranked_moves.size());
    double total = 0.0;
    for (std::size_t rank = 0; rank < ranked_moves.size(); ++rank) {
        probabilities[rank] = std::exp(-lambda * static_cast<double>(rank));
        total += probabilities[rank];
    }
    for (double& probability : probabilities)
        probability /= total;

    std::mt19937_64 rng(decision.seed);
    const std::size_t index = index_by_cdf(probabilities, draw_unit(rng));
    decision.selected = ranked_moves[index];
    decision.probability = probabilities[index];
    return decision;
}

/*
{
  "責務": "choose_phase_random: 局面の phase に対応する方式で1手を選ぶ（R7 の機構）",
  "処理": [
    "phase_configs の全件を検査し、random_avoid は拒否する",
    "scores の件数と有限性を検査する",
    "phase の添字の方式（uniform・softmax・epsilon_greedy・rank）へ振り分けて抽選する"
  ],
  "引数": {
    "key": "参加者ごとに固定の seed の元",
    "game_id": "対局の識別子",
    "ply": "手数",
    "phase": "この局面の phase",
    "phase_configs": "phase ごとの方式の設定",
    "legal_moves": "合法手の列",
    "scores": "legal_moves と同じ順の評価値"
  },
  "戻り値": {
    "decision": "抽選の結果と由来"
  },
  "副作用": "なし",
  "エラー": {
    "std::invalid_argument": "設定の範囲外、random_avoid の指定、件数の不一致、非有限の評価値"
  }
}
*/
RandomDecision choose_phase_random(const RandomSeedKey& key, const std::uint64_t game_id, const std::uint64_t ply,
                                   const GamePhase phase, const std::array<RandomFamilyConfig, 3>& phase_configs,
                                   std::span<const Move> legal_moves, std::span<const double> scores) {
    for (const RandomFamilyConfig& config : phase_configs) {
        validate_family_config(config);
        if (config.kind == RandomFamilyKind::random_avoid)
            throw std::invalid_argument("choose_phase_random: random_avoid is not a phase-level scoring method (#207)");
    }
    if (scores.size() != legal_moves.size())
        throw std::invalid_argument("choose_phase_random: scores must match legal_moves in size");
    for (const double score : scores) {
        if (!std::isfinite(score))
            throw std::invalid_argument("choose_phase_random: scores must be finite");
    }

    const RandomFamilyConfig& config = phase_configs[static_cast<std::size_t>(phase)];
    switch (config.kind) {
    case RandomFamilyKind::uniform:
        return choose_uniform(key, game_id, ply, legal_moves);
    case RandomFamilyKind::softmax:
        return choose_softmax(key, game_id, ply, legal_moves, scores, config.temperature);
    case RandomFamilyKind::epsilon_greedy: {
        if (legal_moves.empty())
            return choose_epsilon_greedy(key, game_id, ply, legal_moves, Move{}, config.epsilon);
        const auto best_it = std::max_element(scores.begin(), scores.end());
        const std::size_t best_index = static_cast<std::size_t>(best_it - scores.begin());
        return choose_epsilon_greedy(key, game_id, ply, legal_moves, legal_moves[best_index], config.epsilon);
    }
    case RandomFamilyKind::rank: {
        std::vector<std::size_t> order(legal_moves.size());
        for (std::size_t i = 0; i < order.size(); ++i)
            order[i] = i;
        std::stable_sort(order.begin(), order.end(),
                         [&scores](const std::size_t a, const std::size_t b) { return scores[a] > scores[b]; });
        std::vector<Move> ranked;
        ranked.reserve(order.size());
        for (const std::size_t index : order)
            ranked.push_back(legal_moves[index]);
        return choose_rank(key, game_id, ply, ranked, config.lambda);
    }
    case RandomFamilyKind::random_avoid:
        break;
    }
    throw std::invalid_argument("choose_phase_random: unsupported kind");
}

/*
{
  "責務": "shannon_entropy: 確率分布のエントロピー（nat）を求める",
  "処理": ["確率の検査（非負・有限・合計が 1）", "-p log p を非零の項について合計する"],
  "引数": {
    "probabilities": "確率の列"
  },
  "戻り値": {
    "entropy": "エントロピー（nat）"
  },
  "副作用": "なし",
  "エラー": {
    "std::invalid_argument": "検査に失敗した場合"
  }
}
*/
double shannon_entropy(std::span<const double> probabilities) {
    if (probabilities.empty())
        throw std::invalid_argument("shannon_entropy: probabilities must not be empty");
    double total = 0.0;
    double entropy = 0.0;
    for (const double probability : probabilities) {
        if (!is_unit_interval(probability))
            throw std::invalid_argument("shannon_entropy: probabilities must be finite in [0, 1]");
        total += probability;
        if (probability > 0.0)
            entropy -= probability * std::log(probability);
    }
    if (std::abs(total - 1.0) > kProbabilitySumTolerance)
        throw std::invalid_argument("shannon_entropy: probabilities must sum to 1");
    return entropy;
}

/*
{
  "責務": "kl_from_greedy: 抽選分布が greedy 方策からどれだけ離れたかを -log p(greedy) で測る",
  "処理": ["確率の検査をする", "最善手の確率が 0 なら正の無限大、それ以外は -log p を返す"],
  "引数": {
    "probabilities": "抽選分布",
    "greedy_index": "最善手の添字"
  },
  "戻り値": {
    "kl": "-log p(greedy)"
  },
  "副作用": "なし",
  "エラー": {
    "std::invalid_argument": "検査に失敗、または greedy_index が範囲外の場合"
  }
}
*/
double kl_from_greedy(std::span<const double> probabilities, const std::size_t greedy_index) {
    static_cast<void>(shannon_entropy(probabilities));
    if (greedy_index >= probabilities.size())
        throw std::invalid_argument("kl_from_greedy: greedy_index is out of range");
    const double probability = probabilities[greedy_index];
    if (probability <= 0.0)
        return std::numeric_limits<double>::infinity();
    return -std::log(probability);
}

/*
{
  "責務": "regret: 選んだ手の評価が最善からどれだけ劣るかを求める",
  "処理": ["評価値の検査をする", "最大値と選んだ手の評価値の差を返す"],
  "引数": {
    "scores": "評価値の列",
    "chosen_index": "選んだ手の添字"
  },
  "戻り値": {
    "regret": "後悔量（0 以上）"
  },
  "副作用": "なし",
  "エラー": {
    "std::invalid_argument": "空、非有限の評価値、添字が範囲外の場合"
  }
}
*/
double regret(std::span<const double> scores, const std::size_t chosen_index) {
    if (scores.empty())
        throw std::invalid_argument("regret: scores must not be empty");
    for (const double score : scores) {
        if (!std::isfinite(score))
            throw std::invalid_argument("regret: scores must be finite");
    }
    if (chosen_index >= scores.size())
        throw std::invalid_argument("regret: chosen_index is out of range");
    return *std::max_element(scores.begin(), scores.end()) - scores[chosen_index];
}

/*
{
  "責務": "add_decision: 1回の抽選の分布と選んだ手を RandomnessBudget へ加える",
  "処理": [
    "件数の一致を確かめる",
    "エントロピー・greedy からの KL・後悔量を求める",
    "非零の確率が2つ以上なら stochastic として数える",
    "件数と合計を更新する"
  ],
  "引数": {
    "budget": "累積先",
    "probabilities": "抽選分布",
    "scores": "同じ順の評価値",
    "chosen_index": "選んだ手の添字"
  },
  "戻り値": {},
  "副作用": "budget を書き換える",
  "エラー": {
    "std::invalid_argument": "件数の不一致、または各測定の検査に失敗した場合"
  }
}
*/
void add_decision(RandomnessBudget& budget, std::span<const double> probabilities, std::span<const double> scores,
                  const std::size_t chosen_index) {
    if (probabilities.size() != scores.size())
        throw std::invalid_argument("add_decision: probabilities and scores must have the same size");

    const double entropy = shannon_entropy(probabilities);
    const auto greedy_it = std::max_element(scores.begin(), scores.end());
    const std::size_t greedy_index = static_cast<std::size_t>(greedy_it - scores.begin());
    const double kl = kl_from_greedy(probabilities, greedy_index);
    const double loss = regret(scores, chosen_index);

    const auto nonzero = std::count_if(probabilities.begin(), probabilities.end(),
                                       [](const double probability) { return probability > 0.0; });
    ++budget.decisions;
    if (nonzero >= 2)
        ++budget.stochastic_decisions;
    budget.cumulative_entropy += entropy;
    budget.cumulative_kl_from_greedy += kl;
    budget.cumulative_regret += loss;
}

} /* namespace kadoka::random_avoid */
