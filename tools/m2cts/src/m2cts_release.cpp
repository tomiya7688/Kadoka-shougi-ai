#include "kadoka/m2cts/m2cts_release.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <map>
#include <numeric>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::shogi::m2cts {

namespace {

// 比率の合計が 1 からずれてよい許容誤差
constexpr double kRatioSumTolerance = 1e-9;

/*
{
  "責務": { "require_finite_ratio": "比率が有限で 0 以上 1 以下であることを確かめる" },
  "引数": { "value": "検査する比率", "name": "エラー文に出す項目名" },
  "エラー": { "std::invalid_argument": "範囲外または非有限" }
}
*/
void require_finite_ratio(double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0) {
        throw std::invalid_argument(std::string(name) + " は 0 以上 1 以下の有限値であること");
    }
}

/*
{
  "責務": { "all_experts_present": "組の専門家の枠がすべて空でないかを確かめる" },
  "引数": { "set": "検査する組" },
  "戻り値": { "present": "3専門家すべてが空でなければ true" }
}
*/
bool all_experts_present(const ChampionSet& set) {
    return std::all_of(set.bundle.experts.begin(), set.bundle.experts.end(),
                       [](const auto& expert) { return static_cast<bool>(expert); });
}

/*
{
  "責務": { "mix_hash": "64bit の値を決定的に撹拌し、分割の順序に使うハッシュを作る（splitmix64）" },
  "引数": { "value": "撹拌する値" },
  "戻り値": { "hash": "撹拌後の値" },
  "副作用": { "なし": "同じ入力に同じ値を返す" }
}
*/
std::uint64_t mix_hash(std::uint64_t value) {
    value += 0x9E3779B97F4A7C15ULL;
    value = (value ^ (value >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    value = (value ^ (value >> 27U)) * 0x94D049BB133111EBULL;
    return value ^ (value >> 31U);
}

} // namespace

double wilson_lower_bound(double successes, double trials, double z) {
    if (!std::isfinite(trials) || trials <= 0.0) {
        throw std::invalid_argument("trials は正の有限値であること");
    }
    if (!std::isfinite(successes) || successes < 0.0 || successes > trials) {
        throw std::invalid_argument("successes は 0 以上 trials 以下の有限値であること");
    }
    if (!std::isfinite(z) || z <= 0.0) {
        throw std::invalid_argument("z は正の有限値であること");
    }
    const double p = successes / trials;
    const double z2 = z * z;
    const double denominator = 1.0 + z2 / trials;
    const double center = p + z2 / (2.0 * trials);
    const double margin = z * std::sqrt(p * (1.0 - p) / trials + z2 / (4.0 * trials * trials));
    return std::clamp((center - margin) / denominator, 0.0, 1.0);
}

void validate_dataset_recipe(const DatasetRecipe& recipe) {
    if (recipe.version.empty()) {
        throw std::invalid_argument("レシピの版は空にできない");
    }
    require_finite_ratio(recipe.self_play_ratio, "self_play_ratio");
    require_finite_ratio(recipe.other_data_ratio, "other_data_ratio");
    require_finite_ratio(recipe.general_retention_ratio, "general_retention_ratio");
    const double sum = recipe.self_play_ratio + recipe.other_data_ratio + recipe.general_retention_ratio;
    if (std::abs(sum - 1.0) > kRatioSumTolerance) {
        throw std::invalid_argument("レシピの3つの比率の合計は 1 であること");
    }
}

RecipeCounts allocate_recipe_counts(const DatasetRecipe& recipe, std::uint64_t total) {
    validate_dataset_recipe(recipe);
    const std::array<double, 3> ratios{recipe.self_play_ratio, recipe.other_data_ratio, recipe.general_retention_ratio};
    std::array<std::uint64_t, 3> counts{};
    std::array<double, 3> remainders{};
    std::uint64_t assigned = 0;
    for (std::size_t i = 0; i < ratios.size(); ++i) {
        const double exact = ratios[i] * static_cast<double>(total);
        const double floored = std::floor(exact);
        counts[i] = static_cast<std::uint64_t>(floored);
        remainders[i] = exact - floored;
        assigned += counts[i];
    }
    // 残りを小数部の大きい順に1件ずつ配る。同点は添字の小さい方を先にする
    std::vector<std::size_t> order(ratios.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(),
                     [&remainders](std::size_t lhs, std::size_t rhs) { return remainders[lhs] > remainders[rhs]; });
    for (std::size_t k = 0; assigned < total && k < order.size(); ++k, ++assigned) {
        ++counts[order[k]];
    }
    RecipeCounts result;
    result.self_play = counts[0];
    result.other_data = counts[1];
    result.general_retention = counts[2];
    result.total = result.self_play + result.other_data + result.general_retention;
    return result;
}

PromotionDecision decide_promotion(const MatchTally& tally, const PromotionOptions& options) {
    if (!std::isfinite(options.margin) || options.margin < 0.0 || options.margin >= 0.5) {
        throw std::invalid_argument("margin は 0 以上 0.5 未満の有限値であること");
    }
    PromotionDecision decision;
    decision.games = tally.wins + tally.draws + tally.losses;
    if (decision.games == 0) {
        decision.reason = PromotionReason::TooFewGames;
        return decision;
    }
    decision.score = (static_cast<double>(tally.wins) + 0.5 * static_cast<double>(tally.draws)) /
                     static_cast<double>(decision.games);
    decision.lower_bound = wilson_lower_bound(static_cast<double>(tally.wins) + 0.5 * static_cast<double>(tally.draws),
                                              static_cast<double>(decision.games), options.z);
    if (decision.games < options.min_games) {
        decision.reason = PromotionReason::TooFewGames;
        return decision;
    }
    if (decision.lower_bound > 0.5 + options.margin) {
        decision.promote = true;
        decision.reason = PromotionReason::Promoted;
    } else {
        decision.reason = PromotionReason::NotSignificant;
    }
    return decision;
}

void validate_champion_set(const ChampionSet& set) {
    if (set.bundle.version.empty()) {
        throw std::invalid_argument("bundle の版は空にできない");
    }
    if (set.router_version.empty()) {
        throw std::invalid_argument("Router 版は空にできない");
    }
    if (!all_experts_present(set)) {
        throw std::invalid_argument("checkpoint 組には3専門家すべてが必要");
    }
}

ChampionSlot::ChampionSlot(ChampionSet initial) : current_(std::move(initial)) {
    validate_champion_set(current_);
}

const ChampionSet& ChampionSlot::current() const noexcept {
    return current_;
}

const std::optional<ChampionSet>& ChampionSlot::previous() const noexcept {
    return previous_;
}

void ChampionSlot::promote(ChampionSet candidate, const PromotionDecision& decision) {
    if (!decision.promote) {
        throw std::invalid_argument("判定が昇格でないため、候補を現行にできない");
    }
    validate_champion_set(candidate);
    if (candidate.bundle.version == current_.bundle.version) {
        throw std::invalid_argument("候補の bundle 版が現行と同じ");
    }
    // 検査が通った後に差し替える。失敗時は現行と前段を変えない
    previous_ = current_;
    current_ = std::move(candidate);
}

void ChampionSlot::rollback() {
    if (!previous_) {
        throw std::logic_error("1段階前の組が無いため rollback できない");
    }
    current_ = *previous_;
    previous_.reset();
}

double expected_calibration_error(std::span<const double> probabilities, std::span<const bool> outcomes,
                                  std::size_t bins) {
    if (probabilities.size() != outcomes.size()) {
        throw std::invalid_argument("確率と結果の長さが一致しない");
    }
    if (bins == 0) {
        throw std::invalid_argument("区間数は 1 以上");
    }
    if (probabilities.empty()) {
        return 0.0;
    }
    std::vector<double> sum_probability(bins, 0.0);
    std::vector<double> sum_outcome(bins, 0.0);
    std::vector<std::size_t> counts(bins, 0);
    for (std::size_t i = 0; i < probabilities.size(); ++i) {
        const double p = probabilities[i];
        if (!std::isfinite(p) || p < 0.0 || p > 1.0) {
            throw std::invalid_argument("予測確率は 0 以上 1 以下の有限値であること");
        }
        const auto bin = std::min(bins - 1, static_cast<std::size_t>(std::floor(p * static_cast<double>(bins))));
        sum_probability[bin] += p;
        sum_outcome[bin] += outcomes[i] ? 1.0 : 0.0;
        ++counts[bin];
    }
    const auto total = static_cast<double>(probabilities.size());
    double ece = 0.0;
    for (std::size_t b = 0; b < bins; ++b) {
        if (counts[b] == 0) {
            continue;
        }
        const auto n = static_cast<double>(counts[b]);
        ece += (n / total) * std::abs(sum_outcome[b] / n - sum_probability[b] / n);
    }
    return std::clamp(ece, 0.0, 1.0);
}

/*
{
  "責務": { "tally_by_domain": "1局ごとの結果を専門領域別の MatchTally に集計する（専門領域別勝率の材料、#435）" },
  "処理": ["各局の専門領域の添字の MatchTally に、結果を勝ち・引き分け・負けとして1件加える", "入力の順序に依存しない"],
  "引数": { "games": "専門領域と結果を並べた対局列。空でもよい" },
  "戻り値": { "tallies": "専門領域ごとの集計。対局が無い領域は全て 0" },
  "エラー": { "std::invalid_argument": "専門領域または結果の値が定義外" }
}
*/
DomainTallies tally_by_domain(std::span<const DomainGame> games) {
    DomainTallies tallies{};
    for (const auto& game : games) {
        const auto index = static_cast<std::size_t>(game.domain);
        if (index >= tallies.size()) {
            throw std::invalid_argument("専門領域の値が定義外");
        }
        MatchTally& tally = tallies[index];
        switch (game.outcome) {
        case MatchOutcome::Win:
            ++tally.wins;
            break;
        case MatchOutcome::Draw:
            ++tally.draws;
            break;
        case MatchOutcome::Loss:
            ++tally.losses;
            break;
        default:
            throw std::invalid_argument("対局結果の値が定義外");
        }
    }
    return tallies;
}

/*
{
  "責務": { "promote_from_match": "対局結果の判定が Promoted の時だけ、候補の組を Champion 組へ昇格する（対局結果から昇格へ流す処理、#435）" },
  "処理": [
    "decide_promotion で候補の対局結果を判定する",
    "判定が Promoted の時だけ ChampionSlot::promote で候補を現行にする",
    "判定が保留・不採用の時は候補を使わず、Champion 組を変えない"
  ],
  "引数": {
    "slot": "昇格先の Champion 組",
    "candidate": "候補の checkpoint 組",
    "tally": "候補と基準の対局結果",
    "options": "昇格判定の閾値"
  },
  "戻り値": { "decision": "判定結果。昇格した時は promote が true" },
  "エラー": { "std::invalid_argument": "判定の閾値が不正、候補の組が不完全、または候補の版が現行と同じ（判定が Promoted の時のみ）" },
  "副作用": ["昇格した時だけ slot の現行と前段を変える。例外時は slot を変えない"]
}
*/
PromotionDecision promote_from_match(ChampionSlot& slot, ChampionSet candidate, const MatchTally& tally,
                                     const PromotionOptions& options) {
    const PromotionDecision decision = decide_promotion(tally, options);
    if (decision.promote) {
        slot.promote(std::move(candidate), decision);
    }
    return decision;
}

HoldoutSplit split_holdout(std::span<const std::uint64_t> group_keys, const HoldoutRatios& ratios, std::uint64_t seed) {
    const std::array<double, 3> fractions{ratios.train, ratios.select, ratios.holdout};
    for (const double fraction : fractions) {
        if (!std::isfinite(fraction) || fraction < 0.0) {
            throw std::invalid_argument("holdout の比率は 0 以上の有限値である必要があります");
        }
    }
    if (std::abs(fractions[0] + fractions[1] + fractions[2] - 1.0) > kRatioSumTolerance) {
        throw std::invalid_argument("holdout の比率の合計は 1 である必要があります");
    }

    // 重複したキーは同じグループが2つの集合に入るため拒否する
    std::vector<std::uint64_t> sorted_keys(group_keys.begin(), group_keys.end());
    std::sort(sorted_keys.begin(), sorted_keys.end());
    if (std::adjacent_find(sorted_keys.begin(), sorted_keys.end()) != sorted_keys.end()) {
        throw std::invalid_argument("holdout のグループキーが重複しています");
    }

    // seed と各キーから決まるハッシュの順に並べ、同じ入力なら同じ分割にする
    std::vector<std::pair<std::uint64_t, std::uint64_t>> ranked;
    ranked.reserve(sorted_keys.size());
    for (const std::uint64_t key : sorted_keys) {
        ranked.emplace_back(mix_hash(seed ^ mix_hash(key)), key);
    }
    std::sort(ranked.begin(), ranked.end());

    // 件数は最大剰余法で配分する。比率0の集合は剰余も0のため件数を受け取らない
    const std::uint64_t total = ranked.size();
    std::array<std::uint64_t, 3> counts{};
    std::array<double, 3> remainders{};
    std::uint64_t assigned = 0;
    for (std::size_t i = 0; i < fractions.size(); ++i) {
        const double exact = fractions[i] * static_cast<double>(total);
        const double floored = std::floor(exact);
        counts[i] = static_cast<std::uint64_t>(floored);
        remainders[i] = exact - floored;
        assigned += counts[i];
    }
    std::vector<std::size_t> order(fractions.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(),
                     [&remainders](std::size_t lhs, std::size_t rhs) { return remainders[lhs] > remainders[rhs]; });
    for (std::size_t k = 0; assigned < total && k < order.size(); ++k, ++assigned) {
        ++counts[order[k]];
    }

    // 順位の先頭から train・select、残りを holdout へ割り当てる
    HoldoutSplit split;
    std::size_t index = 0;
    for (std::size_t i = 0; i < counts[0]; ++i, ++index) {
        split.train.push_back(ranked[index].second);
    }
    for (std::size_t i = 0; i < counts[1]; ++i, ++index) {
        split.select.push_back(ranked[index].second);
    }
    for (; index < ranked.size(); ++index) {
        split.holdout.push_back(ranked[index].second);
    }
    std::sort(split.train.begin(), split.train.end());
    std::sort(split.select.begin(), split.select.end());
    std::sort(split.holdout.begin(), split.holdout.end());
    return split;
}

HoldoutSplit split_holdout_positions(std::span<const PositionEntry> positions, const HoldoutRatios& ratios,
                                     std::uint64_t seed) {
    // 局面 ID の重複は同じ局面が2つの集合に入るため拒否する
    std::vector<std::uint64_t> ids;
    ids.reserve(positions.size());
    for (const PositionEntry& entry : positions) {
        ids.push_back(entry.position_id);
    }
    std::sort(ids.begin(), ids.end());
    if (std::adjacent_find(ids.begin(), ids.end()) != ids.end()) {
        throw std::invalid_argument("holdout の局面 ID が重複しています");
    }

    // グループの重複を除いて split_holdout に渡し、各グループの集合を得る
    std::vector<std::uint64_t> groups;
    groups.reserve(positions.size());
    for (const PositionEntry& entry : positions) {
        groups.push_back(entry.group_key);
    }
    std::sort(groups.begin(), groups.end());
    groups.erase(std::unique(groups.begin(), groups.end()), groups.end());
    const HoldoutSplit group_split = split_holdout(groups, ratios, seed);

    // 各グループの集合を、そのグループの局面へ引き継ぐ
    std::map<std::uint64_t, int> set_of_group;
    for (const std::uint64_t key : group_split.train) {
        set_of_group[key] = 0;
    }
    for (const std::uint64_t key : group_split.select) {
        set_of_group[key] = 1;
    }
    for (const std::uint64_t key : group_split.holdout) {
        set_of_group[key] = 2;
    }

    HoldoutSplit split;
    for (const PositionEntry& entry : positions) {
        switch (set_of_group.at(entry.group_key)) {
        case 0:
            split.train.push_back(entry.position_id);
            break;
        case 1:
            split.select.push_back(entry.position_id);
            break;
        default:
            split.holdout.push_back(entry.position_id);
            break;
        }
    }
    std::sort(split.train.begin(), split.train.end());
    std::sort(split.select.begin(), split.select.end());
    std::sort(split.holdout.begin(), split.holdout.end());
    return split;
}

} // namespace kadoka::shogi::m2cts
