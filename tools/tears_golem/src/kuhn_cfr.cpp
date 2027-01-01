#include "kadoka/tears_golem/kuhn_cfr.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::tears_golem {
namespace {

// 行動の並び。添字0が p（パス）、添字1が b（ベット）。
constexpr std::array<const char*, 2> kActions = {"p", "b"};

// {
//   責務: [is_terminal: 履歴がゲームの終端かを判定する],
//   処理: [1: 終端の5履歴（pp, bp, bb, pbp, pbb）と照合する],
//   引数: [history: 行動履歴],
//   戻り値: [terminal: 終端ならtrue],
//   副作用: [なし],
//   エラー: [なし]
// }
bool is_terminal(const std::string& history) {
    static const std::set<std::string> kTerminals = {"pp", "bp", "bb", "pbp", "pbb"};
    return kTerminals.count(history) > 0;
}

// {
//   責務: [acting_player: 履歴の次に行動する手番（0 が第1手番）を返す],
//   処理: [1: 行動数の偶奇で決める],
//   引数: [history: 行動履歴（終端でない）],
//   戻り値: [player: 手番],
//   副作用: [なし],
//   エラー: [なし]
// }
int acting_player(const std::string& history) {
    return static_cast<int>(history.size() % 2);
}

// {
//   責務: [info_key: 手番の手札と履歴から情報集合の識別子を作る（相手の手札は含まない）],
//   処理: [1: 手札の数字を先頭に置く] [2: 履歴を続ける],
//   引数: [card: 手番の手札（0 から 2）] [history: 行動履歴],
//   戻り値: [key: 情報集合の識別子],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string info_key(int card, const std::string& history) {
    return std::string(1, static_cast<char>('0' + card)) + history;
}

// {
//   責務: [information_set_keys: 指定した手番が行動する全情報集合の識別子を列挙する],
//   処理: [1: 手番ごとの行動履歴（第1手番は "" と "pb"、第2手番は "p" と "b"）と3手札の組み合わせを作る],
//   引数: [player: 手番（0 または 1）],
//   戻り値: [keys: 情報集合の識別子の列（6個）],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<std::string> information_set_keys(int player) {
    const std::vector<std::string> histories =
        player == 0 ? std::vector<std::string>{"", "pb"} : std::vector<std::string>{"p", "b"};
    std::vector<std::string> keys;
    for (const std::string& history : histories) {
        for (int card = 0; card < 3; ++card) {
            keys.push_back(info_key(card, history));
        }
    }
    return keys;
}

} // namespace

double kuhn_payoff_p1(const std::array<int, 2>& deal, const std::string& history) {
    const bool first_wins = deal[0] > deal[1];
    if (history == "pp") {
        return first_wins ? 1.0 : -1.0;
    }
    if (history == "bb" || history == "pbb") {
        return first_wins ? 2.0 : -2.0;
    }
    if (history == "bp") {
        return 1.0;
    }
    if (history == "pbp") {
        return -1.0;
    }
    throw std::invalid_argument("終端でない履歴の利得は求められません");
}

std::vector<std::array<int, 2>> kuhn_deals() {
    std::vector<std::array<int, 2>> deals;
    for (int a = 0; a < 3; ++a) {
        for (int b = 0; b < 3; ++b) {
            if (a != b) {
                deals.push_back({a, b});
            }
        }
    }
    return deals;
}

KuhnCfrSolver::KuhnCfrSolver(CfrConfig config) : config_(config) {
    validate_cfr_config(config_);
}

void KuhnCfrSolver::iterate() {
    const std::uint64_t t = iterations_ + 1;
    if (config_.variant == RegretVariant::kDiscounted) {
        // 既存の累積を今回の反復の前に割り引く。
        apply_discount(t);
    }
    // 6配札は等確率なので、配札の確率を第1手番と第2手番の到達確率の両方に掛ける。
    const double chance = 1.0 / 6.0;
    for (const auto& deal : kuhn_deals()) {
        cfr(deal, "", chance, chance, t);
    }
    iterations_ = t;
}

void KuhnCfrSolver::restore(const RegretTable& regret, const RegretTable& average, std::uint64_t iterations,
                            const CfrConfig& config) {
    validate_cfr_config(config);
    if (regret.entries().size() != average.entries().size()) {
        throw std::invalid_argument("regret model と average strategy model の情報集合が一致しません");
    }
    RegretTable restored;
    for (const auto& [key, entry] : regret.entries()) {
        const InfoSetEntry* other = average.find(key);
        if (other == nullptr || other->strategy_sum.size() != entry.regret_sum.size()) {
            throw std::invalid_argument("regret model と average strategy model の情報集合が一致しません");
        }
        InfoSetEntry& target = restored.ensure(key, entry.regret_sum.size());
        target.regret_sum = entry.regret_sum;
        target.strategy_sum = other->strategy_sum;
    }
    table_ = std::move(restored);
    config_ = config;
    iterations_ = iterations;
}

std::uint64_t KuhnCfrSolver::iterations() const noexcept {
    return iterations_;
}

const RegretTable& KuhnCfrSolver::table() const noexcept {
    return table_;
}

std::vector<double> KuhnCfrSolver::average_strategy(const std::string& key) const {
    const InfoSetEntry* entry = table_.find(key);
    if (entry == nullptr) {
        return {0.5, 0.5};
    }
    const double sum = entry->strategy_sum[0] + entry->strategy_sum[1];
    if (sum <= 0.0) {
        return {0.5, 0.5};
    }
    return {entry->strategy_sum[0] / sum, entry->strategy_sum[1] / sum};
}

double KuhnCfrSolver::game_value() const {
    double total = 0.0;
    const auto deals = kuhn_deals();
    for (const auto& deal : deals) {
        total += evaluate(deal, "", -1, nullptr);
    }
    return total / static_cast<double>(deals.size());
}

double KuhnCfrSolver::exploitability() const {
    // 第1手番の最良応答と第2手番の最良応答の利得の和を2で割る（均衡なら0）。
    return (best_response_value(0) + best_response_value(1)) / 2.0;
}

double KuhnCfrSolver::cfr(const std::array<int, 2>& deal, const std::string& history, double reach0, double reach1,
                          std::uint64_t iteration) {
    if (is_terminal(history)) {
        return kuhn_payoff_p1(deal, history);
    }
    const int player = acting_player(history);
    const std::string key = info_key(deal[static_cast<std::size_t>(player)], history);
    InfoSetEntry& entry = table_.ensure(key, kActions.size());
    const std::vector<double> sigma = regret_matching(entry.regret_sum);

    // 各行動の子の利得（第1手番視点）を求める。自分の行動で自分の到達確率が変わる。
    std::array<double, 2> child{};
    for (std::size_t a = 0; a < kActions.size(); ++a) {
        const double next0 = player == 0 ? reach0 * sigma[a] : reach0;
        const double next1 = player == 1 ? reach1 * sigma[a] : reach1;
        child[a] = cfr(deal, history + kActions[a], next0, next1, iteration);
    }
    const double node = sigma[0] * child[0] + sigma[1] * child[1];

    // 後悔は「自分の視点」で積み、相手の到達確率で重み付けする。
    const double sign = player == 0 ? 1.0 : -1.0;
    const double reach_own = player == 0 ? reach0 : reach1;
    const double reach_opp = player == 0 ? reach1 : reach0;
    for (std::size_t a = 0; a < kActions.size(); ++a) {
        entry.regret_sum[a] += reach_opp * (sign * child[a] - sign * node);
        if (config_.variant == RegretVariant::kCfrPlus && entry.regret_sum[a] < 0.0) {
            // CFR+ は後悔を0未満に切り上げる。
            entry.regret_sum[a] = 0.0;
        }
    }

    // 平均戦略の重み。CFR+ は反復番号で重み付けし、それ以外は1で積む。
    const double weight = config_.variant == RegretVariant::kCfrPlus ? static_cast<double>(iteration) : 1.0;
    for (std::size_t a = 0; a < kActions.size(); ++a) {
        entry.strategy_sum[a] += weight * reach_own * sigma[a];
    }
    return node;
}

void KuhnCfrSolver::apply_discount(std::uint64_t iteration) {
    for (auto& [key, entry] : table_.mutable_entries()) {
        for (double& regret : entry.regret_sum) {
            regret *= regret > 0.0 ? dcfr_positive_factor(iteration, config_.dcfr_alpha)
                                   : dcfr_negative_factor(iteration, config_.dcfr_beta);
        }
        const double factor = dcfr_strategy_factor(iteration, config_.dcfr_gamma);
        for (double& sum : entry.strategy_sum) {
            sum *= factor;
        }
    }
}

double KuhnCfrSolver::evaluate(const std::array<int, 2>& deal, const std::string& history, int best_responder,
                               const std::map<std::string, int>* pure) const {
    if (is_terminal(history)) {
        return kuhn_payoff_p1(deal, history);
    }
    const int player = acting_player(history);
    const std::string key = info_key(deal[static_cast<std::size_t>(player)], history);
    std::vector<double> probabilities;
    if (player == best_responder) {
        // 最良応答側は純粋戦略（その情報集合で1つの行動を必ず選ぶ）。
        const int action = pure->at(key);
        probabilities = {action == 0 ? 1.0 : 0.0, action == 1 ? 1.0 : 0.0};
    } else {
        probabilities = average_strategy(key);
    }
    double value = 0.0;
    for (std::size_t a = 0; a < kActions.size(); ++a) {
        value += probabilities[a] * evaluate(deal, history + kActions[a], best_responder, pure);
    }
    return value;
}

double KuhnCfrSolver::best_response_value(int responder) const {
    const std::vector<std::string> keys = information_set_keys(responder);
    const auto deals = kuhn_deals();
    double best = -1e300;
    // 6つの情報集合それぞれで行動 p / b を選ぶ、2^6 通りの純粋戦略を総当たりする。
    for (std::uint32_t mask = 0; mask < (1U << keys.size()); ++mask) {
        std::map<std::string, int> pure;
        for (std::size_t i = 0; i < keys.size(); ++i) {
            pure[keys[i]] = static_cast<int>((mask >> i) & 1U);
        }
        double total = 0.0;
        for (const auto& deal : deals) {
            total += evaluate(deal, "", responder, &pure);
        }
        double value = total / static_cast<double>(deals.size());
        if (responder == 1) {
            // 第2手番の利得は第1手番の利得の反数。
            value = -value;
        }
        best = std::max(best, value);
    }
    return best;
}

} // namespace kadoka::tears_golem
