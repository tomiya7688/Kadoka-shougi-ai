#include "kadoka/namida_golem/regret_pipeline.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <numeric>
#include <optional>

namespace kadoka::namida_golem {
namespace {

// {
//   責務: [variant_label: 更新規則の表示名を返す（model_version に使う）],
//   引数: [variant: 更新規則]
//   戻り値: [vanilla / plus / discounted]
// }
std::string variant_label(CfrVariant variant) {
    switch (variant) {
    case CfrVariant::vanilla:
        return "vanilla";
    case CfrVariant::plus:
        return "plus";
    case CfrVariant::discounted:
        return "discounted";
    }
    return "vanilla";
}

// {
//   責務: [node_values: 戦略の組での各ノードの条件付き期待利得を、後ろのノードから順に求める],
//   引数: [game: 対象の game tree] [profile: 戦略の組]
//   戻り値: [ノード番号ごとの（Player 0, Player 1）の期待利得]
//   補足: [子の番号は親より大きいので、番号の大きい方から順に計算できる]
// }
std::vector<std::array<double, 2>> node_values(const ExplicitGame& game, const Profile& profile) {
    std::vector<std::array<double, 2>> value(game.nodes.size(), {0.0, 0.0});
    for (std::size_t n = game.nodes.size(); n-- > 0;) {
        const GameNode& node = game.nodes[n];
        if (node.kind == GameNode::Kind::terminal) {
            value[n] = node.utility;
            continue;
        }
        for (std::size_t a = 0; a < node.children.size(); ++a) {
            const double w = node.kind == GameNode::Kind::chance ? node.probabilities[a]
                                                                 : profile[static_cast<std::size_t>(node.infoset)][a];
            const auto& child = value[static_cast<std::size_t>(node.children[a])];
            value[n][0] += w * child[0];
            value[n][1] += w * child[1];
        }
    }
    return value;
}

// {
//   責務: [prefix_reach: 根から各ノードまでの到達確率を求める。除外するプレイヤーの行動は確率に入れない],
//   引数: [game: 対象の game tree] [profile: 戦略の組] [excluded: 確率に入れないプレイヤー（-1 なら全員を入れる）]
//   戻り値: [ノード番号ごとの到達確率]
//   補足: [親の番号は子より小さいので、番号の小さい方から順に求められる]
// }
std::vector<double> prefix_reach(const ExplicitGame& game, const Profile& profile, int excluded) {
    std::vector<double> reach(game.nodes.size(), 0.0);
    reach[0] = 1.0;
    for (std::size_t n = 0; n < game.nodes.size(); ++n) {
        const GameNode& node = game.nodes[n];
        for (std::size_t a = 0; a < node.children.size(); ++a) {
            double w = 1.0;
            if (node.kind == GameNode::Kind::chance) {
                w = node.probabilities[a];
            } else if (node.kind == GameNode::Kind::decision && node.player != excluded) {
                w = profile[static_cast<std::size_t>(node.infoset)][a];
            }
            reach[static_cast<std::size_t>(node.children[a])] = reach[n] * w;
        }
    }
    return reach;
}

// {
//   責務: [candidate_key: 記録を同一性で照合するための文字列を作る],
//   引数: [record: 対象の記録]
//   戻り値: [情報集合キーと候補行動を区切り文字で連結した文字列]
// }
std::string candidate_key(const CounterfactualRecord& record) {
    return record.state_ref + "\x1f" + record.candidate_action;
}

// {
//   責務: [exploitability_of: 戦略の組の搾取可能性を求める],
//   引数: [game: 対象の game tree] [profile: 戦略の組]
//   戻り値: [両プレイヤーの最良応答との差の平均]
// }
double exploitability_of(const ExplicitGame& game, const Profile& profile) {
    const auto v = evaluate_profile(game, profile);
    const double br0 = best_response_value(game, profile, 0);
    const double br1 = best_response_value(game, profile, 1);
    return ((br0 - v[0]) + (br1 - v[1])) / 2.0;
}

} // namespace

// {
//   責務: [build_generic_records: 全情報集合の全候補について反実仮想記録を作る],
//   引数: [solver: 反復済みのソルバー]
//   戻り値: [記録の一覧]
// }
std::vector<CounterfactualRecord> build_generic_records(const GenericCfrSolver& solver) {
    const ExplicitGame& game = solver.game();
    const Profile avg = solver.average_profile();
    const auto value = node_values(game, avg);
    const std::vector<double> reach_all = prefix_reach(game, avg, -1);
    const std::vector<double> reach_p0 = prefix_reach(game, avg, 0);
    const std::vector<double> reach_p1 = prefix_reach(game, avg, 1);
    // 全情報集合が1ノードなら、決定の不完全情報は無い（完全情報の決定）。到達確率を捏造しない。
    const bool perfect_decisions = std::all_of(game.infosets.begin(), game.infosets.end(),
                                               [](const InfosetInfo& info) { return info.nodes.size() == 1; });
    const std::string model_version =
        game.name + "/" + variant_label(solver.variant()) + "/iter=" + std::to_string(solver.iterations());

    std::vector<CounterfactualRecord> records;
    for (std::size_t i = 0; i < game.infosets.size(); ++i) {
        const InfosetInfo& info = game.infosets[i];
        const auto player = static_cast<std::size_t>(info.player);
        // 反実仮想値の重みは、自分の行動を除いた到達確率（相手と偶然のみ）。
        const std::vector<double>& own_free = player == 0 ? reach_p0 : reach_p1;
        std::vector<double> cfv(info.actions.size(), 0.0);
        double reach = 0.0;
        for (int h : info.nodes) {
            const GameNode& node = game.nodes[static_cast<std::size_t>(h)];
            reach += reach_all[static_cast<std::size_t>(h)];
            for (std::size_t a = 0; a < node.children.size(); ++a) {
                const auto child = static_cast<std::size_t>(node.children[a]);
                cfv[a] += own_free[static_cast<std::size_t>(h)] * value[child][player];
            }
        }
        double current = 0.0;
        for (std::size_t a = 0; a < cfv.size(); ++a) {
            current += avg[i][a] * cfv[a];
        }
        for (std::size_t a = 0; a < cfv.size(); ++a) {
            CounterfactualRecord record;
            record.game = game.name;
            record.state_ref = info.key;
            record.legal_candidates = info.actions;
            record.candidate_action = info.actions[a];
            record.counterfactual_value = cfv[a];
            record.instantaneous_regret = cfv[a] - current;
            record.cumulative_regret = solver.regret_sums()[i][a];
            if (!perfect_decisions) {
                record.reach_probability = reach;
            }
            record.source_engine = "exact_enumeration";
            record.source_confidence = 1.0;
            record.relabel_provenance = "exact_tree";
            record.model_version = model_version;
            record.discount_selection = solver.discount_selection();
            records.push_back(record);
        }
    }
    return records;
}

// {
//   責務: [run_learning: 学習するゲーム自身で割引指数を自動選択してから、その値で DCFR を学習し、学習記録を作る],
//   引数: [game: 学習するゲーム] [iterations: 学習の反復数] [selection_budget: 候補ごとの自己計測のノード訪問数] [candidates: 候補（空なら既定の一覧）]
//   戻り値: [選択の結果と根拠・学習済みのソルバー・選択の記録つきの反実仮想記録],
//   エラー: [selection_budget が0なら std::invalid_argument],
//   補足: [固定の割引指数を決定に使わない。選択の記録はソルバーと全記録に入る（#309）]
// }
LearningRun run_learning(std::shared_ptr<const ExplicitGame> game, std::size_t iterations,
                         std::uint64_t selection_budget, std::vector<DiscountParams> candidates) {
    DiscountSelection selection = select_discount_params(game, std::move(candidates), selection_budget);
    const std::string json = discount_selection_json(selection, game->name);
    GenericCfrSolver solver(game, CfrVariant::discounted, selection.chosen);
    solver.set_discount_selection(json);
    solver.run(iterations);
    std::vector<CounterfactualRecord> records = build_generic_records(solver);
    return LearningRun{std::move(selection), json, std::move(solver), std::move(records)};
}

// {
//   責務: [reanalysis_order: 瞬間的な後悔の絶対値が大きい順の添字を返す],
//   引数: [records: 記録の一覧]
//   戻り値: [添字の一覧]
// }
std::vector<std::size_t> reanalysis_order(const std::vector<CounterfactualRecord>& records) {
    std::vector<std::size_t> order(records.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(), [&records](std::size_t x, std::size_t y) {
        return std::abs(records[x].instantaneous_regret) > std::abs(records[y].instantaneous_regret);
    });
    return order;
}

// {
//   責務: [reanalyze_selected: 選んだ記録を現在のソルバーの厳密な評価で作り直す],
//   引数: [records: 更新する記録] [selected: 再解析する添字] [fresh: 現在のソルバー]
//   戻り値: [再解析の要約]
// }
ReanalysisReport reanalyze_selected(std::vector<CounterfactualRecord>& records,
                                    const std::vector<std::size_t>& selected, const GenericCfrSolver& fresh) {
    std::map<std::string, CounterfactualRecord> current;
    for (const CounterfactualRecord& record : build_generic_records(fresh)) {
        current[candidate_key(record)] = record;
    }
    ReanalysisReport report;
    for (std::size_t index : selected) {
        CounterfactualRecord& stale = records.at(index);
        const auto found = current.find(candidate_key(stale));
        if (found == current.end()) {
            ++report.missing;
            continue;
        }
        const CounterfactualRecord& next = found->second;
        const double before = stale.counterfactual_value.value_or(0.0);
        report.total_abs_change += std::abs(next.counterfactual_value.value_or(0.0) - before);
        stale.counterfactual_value = next.counterfactual_value;
        stale.instantaneous_regret = next.instantaneous_regret;
        stale.cumulative_regret = next.cumulative_regret;
        stale.reach_probability = next.reach_probability;
        stale.model_version = next.model_version;
        stale.discount_selection = next.discount_selection;
        stale.relabel_provenance = "reanalysis:exact_tree@iter=" + std::to_string(fresh.iterations());
        ++report.selected;
    }
    return report;
}

// {
//   責務: [make_regret_expert_report: 指定の情報集合について Expert 報告を作る],
//   引数: [solver: 反復済みのソルバー] [infoset: 情報集合番号] [hard_threshold: 困難局面の閾値]
//   戻り値: [Expert 報告]
// }
RegretExpertReport make_regret_expert_report(const GenericCfrSolver& solver, std::size_t infoset,
                                             double hard_threshold) {
    const ExplicitGame& game = solver.game();
    const InfosetInfo& info = game.infosets.at(infoset);
    RegretExpertReport report;
    report.state_ref = info.key;
    report.candidates = info.actions;
    for (const CounterfactualRecord& record : build_generic_records(solver)) {
        if (record.state_ref == info.key) {
            report.candidate_regret.push_back(record.instantaneous_regret);
        }
    }
    report.action_probability = solver.average_profile()[infoset];
    report.hard_position = false;
    for (double r : report.candidate_regret) {
        report.hard_position = report.hard_position || std::abs(r) >= hard_threshold;
    }
    const double uniform = exploitability_of(game, fixed_policy_profile(game, "uniform"));
    const double now = solver.exploitability();
    const double ratio = uniform > 0.0 ? std::min(1.0, now / uniform) : 1.0;
    report.regret_confidence = std::clamp(1.0 - ratio, 0.0, 1.0);
    report.model_version =
        game.name + "/" + variant_label(solver.variant()) + "/iter=" + std::to_string(solver.iterations());
    return report;
}

// {
//   責務: [validate_expert_report: Expert 報告の項目を検査する],
//   引数: [report: 検査する報告]
//   戻り値: [問題がなければ空文字列。問題があれば理由]
// }
std::string validate_expert_report(const RegretExpertReport& report) {
    if (report.candidates.empty()) {
        return "候補が空です";
    }
    if (report.candidate_regret.size() != report.candidates.size() ||
        report.action_probability.size() != report.candidates.size()) {
        return "候補と値の件数が一致しません";
    }
    double total = 0.0;
    for (std::size_t a = 0; a < report.candidates.size(); ++a) {
        const double p = report.action_probability[a];
        if (!std::isfinite(p) || p < 0.0 || p > 1.0) {
            return "行動確率が [0,1] の有限値ではありません";
        }
        if (!std::isfinite(report.candidate_regret[a])) {
            return "候補の後悔が有限ではありません";
        }
        total += p;
    }
    if (std::abs(total - 1.0) > 1e-9) {
        return "行動確率の和が1ではありません";
    }
    if (!std::isfinite(report.regret_confidence) || report.regret_confidence < 0.0 || report.regret_confidence > 1.0) {
        return "信頼度が [0,1] ではありません";
    }
    return "";
}

} // namespace kadoka::namida_golem
