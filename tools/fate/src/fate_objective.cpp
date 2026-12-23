#include "kadoka/fate/fate_objective.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <set>
#include <stdexcept>
#include <string>
#include <unordered_map>

namespace kadoka::fate {

namespace {

/*
{
  "責務": {
    "validate_config": "目的関数の設定の範囲を確認し、外れていれば invalid_argument を投げる"
  },
  "処理": [
    "1: destroy_epsilon が正の有限値かを確認する",
    "2: hypothesis_discount が 0 以上 1 以下かを確認する",
    "3: floor_margin_cp が 0 以上の有限値かを確認する"
  ],
  "引数": {
    "config": "確認する設定"
  },
  "戻り値": ["なし"]
}
*/
void validate_config(const FateObjectiveConfig& config) {
    if (!std::isfinite(config.destroy_epsilon) || config.destroy_epsilon <= 0.0)
        throw std::invalid_argument("destroy_epsilon は正の有限値であること");
    if (!std::isfinite(config.hypothesis_discount) || config.hypothesis_discount < 0.0 ||
        config.hypothesis_discount > 1.0)
        throw std::invalid_argument("hypothesis_discount は 0 以上 1 以下であること");
    if (!std::isfinite(config.floor_margin_cp) || config.floor_margin_cp < 0.0)
        throw std::invalid_argument("floor_margin_cp は 0 以上の有限値であること");
}

/*
{
  "責務": {
    "confidence_of": "前提の信頼度を、証拠の種類に応じて割り引いて返す"
  },
  "処理": [
    "1: 証明済みならノードの confidence をそのまま返す",
    "2: 未確定なら hypothesis_discount を掛けて返す"
  ],
  "引数": {
    "node": "対象の前提",
    "config": "目的関数の設定"
  },
  "戻り値": {
    "confidence": "割引後の信頼度"
  },
  "副作用": {},
  "エラー": {}
}
*/
double confidence_of(const FateNode& node, const FateObjectiveConfig& config) {
    if (node.evidence == EvidenceLevel::Hypothesis)
        return node.confidence * config.hypothesis_discount;
    return node.confidence;
}

} // namespace

/*
{
  "責務": {
    "criticality_map": "予算内の前提ごとの Criticality を、指定した前提が壊れた後の状態で求める"
  },
  "処理": [
    "1: 壊れた前提を含む経路を除き、生き残った経路を未来ごとに残す",
    "2: 生き残った経路が1つも無い未来は消えたものとして扱う",
    "3: 前提ごとに Necessity（生き残った経路での含有割合の最大）・FutureDamage（value×confidence の和）・SharedDependency（依存する未来の数）を集計する",
    "4: 壊れた前提は 0、それ以外は Necessity×FutureDamage×SharedDependency×Confidence/(DestroyCost+epsilon) とする",
    "5: 未確定の前提の Confidence には hypothesis_discount を掛ける"
  ],
  "引数": {
    "graph": "予算内の FateGraph",
    "destroyed": "壊れた前提キーの一覧（予算外・未知のキーは無視する）",
    "config": "目的関数の設定"
  },
  "戻り値": {
    "criticality": "予算内の前提キーから Criticality への対応（キー順）"
  },
  "副作用": {},
  "エラー": {
    "invalid_argument": "config の値が範囲外"
  },
  "補足": ["Necessity は因果の証明ではなく、経路の割合による近似である（#387 の v0 方針）"]
}
*/
std::map<std::string, double> criticality_map(const FateGraph& graph, const std::vector<std::string>& destroyed,
                                              const FateObjectiveConfig& config) {
    validate_config(config);

    // 予算内の前提だけを壊す対象にする
    std::unordered_map<std::string, const FateNode*> in_budget;
    for (const auto& node : graph.nodes)
        if (!node.budget_excluded)
            in_budget.emplace(node.key, &node);
    std::set<std::string> dead;
    for (const auto& key : destroyed)
        if (in_budget.count(key) != 0)
            dead.insert(key);

    // 前提ごとの集計
    struct Accumulator {
        double necessity = 0.0;
        double damage = 0.0;
        std::size_t shared = 0;
    };
    std::map<std::string, Accumulator> acc;
    for (const auto& event : graph.events) {
        // 生き残った経路（壊れた前提を含まない経路）
        std::vector<const std::vector<std::string>*> alive;
        for (const auto& route : event.routes) {
            const bool hit = std::any_of(route.begin(), route.end(),
                                         [&dead](const std::string& key) { return dead.count(key) != 0; });
            if (!hit)
                alive.push_back(&route);
        }
        if (alive.empty())
            continue;

        // 経路ごとの含有数
        std::map<std::string, std::size_t> count;
        for (const auto* route : alive)
            for (const auto& key : *route)
                ++count[key];
        for (const auto& [key, c] : count) {
            auto& a = acc[key];
            const double fraction = static_cast<double>(c) / static_cast<double>(alive.size());
            a.necessity = std::max(a.necessity, fraction);
            a.damage += event.value * event.confidence;
            a.shared += 1;
        }
    }

    // Criticality の式
    std::map<std::string, double> result;
    for (const auto& [key, node] : in_budget) {
        if (dead.count(key) != 0) {
            result[key] = 0.0;
            continue;
        }
        const auto found = acc.find(key);
        if (found == acc.end()) {
            result[key] = 0.0;
            continue;
        }
        const Accumulator& a = found->second;
        result[key] = a.necessity * a.damage * static_cast<double>(a.shared) * confidence_of(*node, config) /
                      (node->destroy_cost + config.destroy_epsilon);
    }
    return result;
}

/*
{
  "責務": {
    "fate_break_score": "候補手1つが相手の未来の前提を壊す量を、前提ごとの Criticality の減少の合計で求める"
  },
  "処理": [
    "1: 壊されていない状態の Criticality を before として受け取る",
    "2: 候補の invalidated_keys のうち予算内の前提だけを壊した状態の Criticality を求める",
    "3: 予算内の前提ごとに before - after を求めて合計する"
  ],
  "引数": {
    "graph": "予算内の FateGraph",
    "before": "壊されていない状態の criticality_map の結果",
    "candidate": "評価する候補手",
    "config": "目的関数の設定"
  },
  "戻り値": {
    "score": "FateBreakScore（大きいほど相手の未来の前提を多く壊す）"
  },
  "副作用": {},
  "エラー": {}
}
*/
double fate_break_score(const FateGraph& graph, const std::map<std::string, double>& before,
                        const RootCandidate& candidate, const FateObjectiveConfig& config) {
    const auto after = criticality_map(graph, candidate.invalidated_keys, config);
    double score = 0.0;
    for (const auto& [key, value] : before) {
        const auto it = after.find(key);
        const double remaining = (it == after.end()) ? 0.0 : it->second;
        score += value - remaining;
    }
    return score;
}

/*
{
  "責務": {
    "select_fate_break": "候補手を base_score の高い順に N 個まで評価し、安全床の内で FateBreakScore が最大の手を選ぶ"
  },
  "処理": [
    "1: base_score の高い順（同点は入力の順）に max_root_candidates 個まで取る",
    "2: 壊されていない状態の Criticality を1回だけ求める",
    "3: 各候補の FateBreakScore を求める",
    "4: 安全床を使う時は、最良 base_score - floor_margin_cp 以上の候補を安全とする",
    "5: 安全な候補の中で FateBreakScore が最大の手を選ぶ（同点は base_score、次に入力の順）"
  ],
  "引数": {
    "graph": "予算内の FateGraph",
    "candidates": "根の合法手の評価入力",
    "config": "目的関数の設定"
  },
  "戻り値": {
    "selection": "選ばれた候補と、評価した候補の一覧と理由"
  },
  "副作用": {},
  "エラー": {
    "invalid_argument": "base_score が有限でない、または config の値が範囲外"
  }
}
*/
FateSelection select_fate_break(const FateGraph& graph, const std::vector<RootCandidate>& candidates,
                                const FateObjectiveConfig& config) {
    validate_config(config);
    for (const auto& c : candidates)
        if (!std::isfinite(c.base_score))
            throw std::invalid_argument("base_score は有限であること: " + c.move_id);

    FateSelection selection;
    if (candidates.empty()) {
        selection.reason = "no_candidates";
        return selection;
    }

    // base_score の高い順（同点は入力の順）で N 個まで
    std::vector<std::size_t> order(candidates.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(), [&candidates](std::size_t a, std::size_t b) {
        return candidates[a].base_score > candidates[b].base_score;
    });
    if (order.size() > config.max_root_candidates)
        order.resize(config.max_root_candidates);

    // 壊されていない状態は1回だけ求める
    const auto before = criticality_map(graph, {}, config);
    const double best_base = candidates[order.front()].base_score;

    for (const std::size_t index : order) {
        const RootCandidate& c = candidates[index];
        CandidateFateScore s;
        s.move_id = c.move_id;
        s.base_score = c.base_score;
        s.fate_break_score = fate_break_score(graph, before, c, config);
        s.safe = !config.use_strength_floor || c.base_score >= best_base - config.floor_margin_cp;
        selection.scores.push_back(s);
    }

    // 安全な候補の中で最大を選ぶ（同点は base_score、次に入力の順）
    std::optional<std::size_t> best;
    for (std::size_t i = 0; i < selection.scores.size(); ++i) {
        const CandidateFateScore& s = selection.scores[i];
        if (!s.safe)
            continue;
        if (!best.has_value()) {
            best = i;
            continue;
        }
        const CandidateFateScore& b = selection.scores[*best];
        if (s.fate_break_score > b.fate_break_score ||
            (s.fate_break_score == b.fate_break_score && s.base_score > b.base_score))
            best = i;
    }
    selection.selected_index = best;
    selection.reason = best.has_value() ? "selected" : "no_safe_candidate";
    return selection;
}

} // namespace kadoka::fate
