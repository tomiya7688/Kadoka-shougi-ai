#include "kadoka/mine_fox/exploration_policy.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>

namespace kadoka::shogi::mine_fox {

namespace {

/*
{
  "責務": { "argmax_by": "指定した値が最大の添字を返す。同点は先頭" },
  "引数": { "candidates": "候補", "with_bonus": "true なら q+bonus、false なら q" },
  "戻り値": { "index": "最大の添字" }
}
*/
std::size_t argmax_by(std::span<const CandidateScore> candidates, bool with_bonus) {
    std::size_t best = 0;
    double best_value = -1e300;
    for (std::size_t index = 0; index < candidates.size(); ++index) {
        const double value = candidates[index].q + (with_bonus ? candidates[index].bonus : 0.0);
        if (value > best_value) {
            best_value = value;
            best = index;
        }
    }
    return best;
}

/*
{
  "責務": { "argmax_uncertainty": "uncertainty が最大の添字を返す。同点は q が高い方、なお同点は先頭" },
  "引数": { "candidates": "候補" },
  "戻り値": { "index": "添字" }
}
*/
std::size_t argmax_uncertainty(std::span<const CandidateScore> candidates) {
    std::size_t best = 0;
    for (std::size_t index = 1; index < candidates.size(); ++index) {
        const CandidateScore& a = candidates[index];
        const CandidateScore& b = candidates[best];
        if (a.uncertainty > b.uncertainty || (a.uncertainty == b.uncertainty && a.q > b.q)) {
            best = index;
        }
    }
    return best;
}

} // namespace

/*
{
  "責務": { "FoxRng": "seed で乱数列を初期化する" },
  "引数": { "seed": "乱数の種" }
}
*/
FoxRng::FoxRng(std::uint64_t seed) : engine_(seed) {}

/*
{
  "責務": { "next_unit": "[0,1) の一様乱数を返す" },
  "戻り値": { "value": "実数" }
}
*/
double FoxRng::next_unit() {
    return static_cast<double>(engine_() >> 11) * (1.0 / 9007199254740992.0);
}

/*
{
  "責務": { "next_index": "[0,count) の添字を返す" },
  "引数": { "count": "個数" },
  "戻り値": { "index": "添字" },
  "エラー": { "std::invalid_argument": "count が 0" }
}
*/
std::size_t FoxRng::next_index(std::size_t count) {
    if (count == 0) {
        throw std::invalid_argument("count must be positive");
    }
    return static_cast<std::size_t>(engine_() % count);
}

/*
{
  "責務": { "ExplorationPolicy": "設定を検証して作る" },
  "引数": { "config": "戦略の設定" },
  "エラー": { "std::invalid_argument": "設定が範囲外" }
}
*/
ExplorationPolicy::ExplorationPolicy(ExplorationConfig config) : config_(config) {
    if (!(config_.epsilon >= 0.0 && config_.epsilon <= 1.0) || !(config_.temperature > 0.0) ||
        !(config_.ucb_c >= 0.0) || !(config_.bonus_c >= 0.0)) {
        throw std::invalid_argument("invalid exploration config");
    }
}

/*
{
  "責務": { "config": "設定を返す" },
  "戻り値": { "config": "探索戦略の設定" }
}
*/
const ExplorationConfig& ExplorationPolicy::config() const noexcept {
    return config_;
}

/*
{
  "責務": { "decide": "候補から1手を選び、各候補へ bonus を書き込む" },
  "引数": { "candidates": "候補", "state_confidence": "局面の確信度", "rng": "乱数列" },
  "戻り値": { "decision": "選んだ添字と理由" },
  "副作用": { "candidates": "bonus が更新される", "rng": "進む" },
  "エラー": { "std::invalid_argument": "candidates が空" }
}
*/
ExplorationDecision ExplorationPolicy::decide(std::span<CandidateScore> candidates, double state_confidence,
                                              FoxRng& rng) const {
    if (candidates.empty()) {
        throw std::invalid_argument("candidates must not be empty");
    }
    double total = 0.0;
    for (const CandidateScore& candidate : candidates) {
        total += candidate.visits;
    }
    for (CandidateScore& candidate : candidates) {
        candidate.bonus = 0.0;
        if (config_.kind == ExplorationKind::Ucb) {
            candidate.bonus = config_.ucb_c * std::sqrt(std::log(total + 2.0) / (candidate.visits + 1.0));
        } else if (config_.kind == ExplorationKind::UncertaintyBonus || config_.kind == ExplorationKind::Mixed) {
            candidate.bonus = config_.bonus_c * candidate.uncertainty;
        }
    }
    const std::size_t greedy = argmax_by(candidates, false);
    ExplorationDecision decision;
    switch (config_.kind) {
    case ExplorationKind::Greedy:
        decision.index = greedy;
        break;
    case ExplorationKind::EpsilonGreedy:
        if (rng.next_unit() < config_.epsilon) {
            decision.index = rng.next_index(candidates.size());
            decision.reason = SelectionReason::Explore;
        } else {
            decision.index = greedy;
        }
        break;
    case ExplorationKind::Ucb:
    case ExplorationKind::UncertaintyBonus:
        decision.index = argmax_by(candidates, true);
        break;
    case ExplorationKind::Softmax: {
        // 数値安定のため最大値を引いてから指数を取る
        const double top = candidates[greedy].q;
        std::vector<double> weights(candidates.size());
        double sum = 0.0;
        for (std::size_t index = 0; index < candidates.size(); ++index) {
            weights[index] = std::exp((candidates[index].q - top) / config_.temperature);
            sum += weights[index];
        }
        double ticket = rng.next_unit() * sum;
        decision.index = candidates.size() - 1;
        for (std::size_t index = 0; index < candidates.size(); ++index) {
            ticket -= weights[index];
            if (ticket < 0.0) {
                decision.index = index;
                break;
            }
        }
        break;
    }
    case ExplorationKind::Mixed: {
        const double rate = config_.epsilon * (1.0 - std::clamp(state_confidence, 0.0, 1.0));
        if (rng.next_unit() < rate) {
            decision.index = argmax_uncertainty(candidates);
            decision.reason = SelectionReason::Explore;
        } else {
            decision.index = argmax_by(candidates, true);
        }
        break;
    }
    }
    if (decision.index != greedy) {
        decision.reason = SelectionReason::Explore;
    }
    return decision;
}

} // namespace kadoka::shogi::mine_fox
