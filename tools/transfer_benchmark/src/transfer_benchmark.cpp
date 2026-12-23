#include "kadoka/transfer_benchmark/transfer_benchmark.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <stdexcept>
#include <utility>

namespace kadoka::transfer_benchmark {

namespace {

/* {
  "責務": {
    "require_nonempty": "文字列が空でないことを検査する",
    "引数": { "value": "検査する文字列", "name": "項目名（エラー文に使う）" },
    "戻り値": "なし",
    "エラー": [ "空のとき std::invalid_argument を送出する" ]
  }
} */
void require_nonempty(const std::string& value, const char* name) {
    if (value.empty()) {
        throw std::invalid_argument(std::string(name) + " は空にできません");
    }
}

/* {
  "責務": {
    "is_finite": "得点が有限値かを判定する",
    "引数": { "value": "判定する値" },
    "戻り値": "有限値なら真"
  }
} */
bool is_finite(double value) {
    return std::isfinite(value);
}

}  // namespace

std::string to_string(TechniqueFamily technique) {
    switch (technique) {
        case TechniqueFamily::AlphaBeta:
            return "alpha_beta";
        case TechniqueFamily::Mcts:
            return "mcts";
        case TechniqueFamily::TdValue:
            return "td_value";
        case TechniqueFamily::UncertaintyRouting:
            return "uncertainty_routing";
        case TechniqueFamily::BeamValue:
            return "beam_value";
        case TechniqueFamily::OpponentModeling:
            return "opponent_modeling";
    }
    throw std::invalid_argument("未知の手法の系統です");
}

std::string to_string(Arm arm) {
    switch (arm) {
        case Arm::Baseline:
            return "baseline";
        case Arm::TechniqueAdded:
            return "technique_added";
    }
    throw std::invalid_argument("未知の腕です");
}

std::vector<MatrixCell> initial_matrix() {
    // #214 の初期マトリクス。TD/Value と Uncertainty routing は全ゲームの候補として並べる。
    const std::vector<std::string> all_games = {"shougi", "chess", "othello", "mahjong", "tetris"};
    std::vector<MatrixCell> cells;
    for (const char* game : {"shougi", "chess", "othello"}) {
        cells.push_back({TechniqueFamily::AlphaBeta, game, ""});
    }
    for (const char* game : {"shougi", "othello", "chess", "mahjong"}) {
        cells.push_back({TechniqueFamily::Mcts, game, ""});
    }
    for (const auto& game : all_games) {
        cells.push_back({TechniqueFamily::TdValue, game, ""});
    }
    for (const auto& game : all_games) {
        cells.push_back({TechniqueFamily::UncertaintyRouting, game, ""});
    }
    cells.push_back({TechniqueFamily::BeamValue, "tetris", ""});
    cells.push_back({TechniqueFamily::OpponentModeling, "mahjong", ""});
    return cells;
}

MatrixPlan plan_matrix(const std::vector<MatrixCell>& cells, const std::vector<std::string>& available_games) {
    const std::set<std::string> available(available_games.begin(), available_games.end());
    MatrixPlan plan;
    for (const auto& cell : cells) {
        require_nonempty(cell.game_id, "game_id");
        if (available.count(cell.game_id) != 0) {
            plan.runnable.push_back(cell);
            plan.runnable.back().blocked_by.clear();
        } else {
            plan.blocked.push_back(cell);
            plan.blocked.back().blocked_by = cell.game_id;
        }
    }
    return plan;
}

void validate_manifest(const ExperimentManifest& manifest) {
    require_nonempty(manifest.experiment_id, "experiment_id");
    require_nonempty(manifest.game_id, "game_id");
    require_nonempty(manifest.config_id, "config_id");
    require_nonempty(manifest.config_version, "config_version");
    require_nonempty(manifest.score_unit, "score_unit");
    require_nonempty(manifest.budget.unit, "budget.unit");
    if (manifest.budget.amount == 0) {
        throw std::invalid_argument("budget.amount は0にできません");
    }
    if (manifest.seeds.empty()) {
        throw std::invalid_argument("seeds は空にできません");
    }
    const std::set<std::uint64_t> unique_seeds(manifest.seeds.begin(), manifest.seeds.end());
    if (unique_seeds.size() != manifest.seeds.size()) {
        throw std::invalid_argument("seeds に重複があります");
    }
}

void validate_trial(const ExperimentManifest& manifest, const TrialRecord& record) {
    if (record.experiment_id != manifest.experiment_id) {
        throw std::invalid_argument("試行の experiment_id が manifest と一致しません");
    }
    if (record.game_id != manifest.game_id) {
        throw std::invalid_argument("試行の game_id が manifest と一致しません");
    }
    if (std::find(manifest.seeds.begin(), manifest.seeds.end(), record.seed) == manifest.seeds.end()) {
        throw std::invalid_argument("試行の seed が manifest にありません");
    }
    if (record.outcome == TrialOutcome::Completed) {
        if (!is_finite(record.score)) {
            throw std::invalid_argument("Completed の score は有限値である必要があります");
        }
    } else {
        // 失敗も記録として残すため、理由を必ず書かせる。
        require_nonempty(record.failure_reason, "failure_reason");
    }
    if (record.compute_used > manifest.budget.amount) {
        throw std::invalid_argument("compute_used が計算予算を超えています");
    }
}

std::vector<PairedDifference> paired_differences(const ExperimentManifest& manifest,
                                                 const std::vector<TrialRecord>& records) {
    validate_manifest(manifest);
    // 同じ seed と腕の組は1件だけ許す。
    std::map<std::pair<std::uint64_t, Arm>, const TrialRecord*> by_key;
    for (const auto& record : records) {
        validate_trial(manifest, record);
        const auto key = std::make_pair(record.seed, record.arm);
        if (!by_key.emplace(key, &record).second) {
            throw std::invalid_argument("同じ seed と腕の試行が重複しています");
        }
    }
    std::vector<PairedDifference> pairs;
    pairs.reserve(manifest.seeds.size());
    for (const auto seed : manifest.seeds) {
        const auto base_it = by_key.find({seed, Arm::Baseline});
        const auto added_it = by_key.find({seed, Arm::TechniqueAdded});
        // 欠損は失敗として記録する決まりなので、欠けていれば呼び出し側の誤りとする。
        if (base_it == by_key.end() || added_it == by_key.end()) {
            throw std::invalid_argument("腕の試行記録が欠けています（欠損は Failed として記録してください）");
        }
        PairedDifference pair;
        pair.seed = seed;
        pair.failed = base_it->second->outcome == TrialOutcome::Failed ||
                      added_it->second->outcome == TrialOutcome::Failed;
        pair.compared = !pair.failed;
        if (pair.compared) {
            pair.difference = added_it->second->score - base_it->second->score;
        }
        pairs.push_back(pair);
    }
    return pairs;
}

GameSummary summarize(const ExperimentManifest& manifest, const std::vector<TrialRecord>& records) {
    const auto pairs = paired_differences(manifest, records);
    GameSummary summary;
    summary.game_id = manifest.game_id;
    summary.technique = manifest.technique;
    summary.score_unit = manifest.score_unit;
    summary.budget = manifest.budget;
    summary.pairs_total = pairs.size();

    std::vector<double> diffs;
    std::size_t positive = 0;
    for (const auto& pair : pairs) {
        if (pair.failed) {
            ++summary.failed_pairs;
        }
        if (pair.compared) {
            diffs.push_back(pair.difference);
            if (pair.difference > 0.0) {
                ++positive;
            }
        }
    }
    summary.pairs_compared = diffs.size();
    summary.failure_rate = static_cast<double>(summary.failed_pairs) / static_cast<double>(summary.pairs_total);
    if (diffs.empty()) {
        return summary;
    }

    double sum = 0.0;
    for (const double diff : diffs) {
        sum += diff;
    }
    const double n = static_cast<double>(diffs.size());
    const double mean = sum / n;
    summary.mean_difference = mean;
    summary.win_rate = static_cast<double>(positive) / n;
    if (diffs.size() >= 2) {
        double squared = 0.0;
        for (const double diff : diffs) {
            squared += (diff - mean) * (diff - mean);
        }
        // 標本標準偏差（n-1）から標準誤差を作る。
        const double sample_stddev = std::sqrt(squared / (n - 1.0));
        summary.standard_error = sample_stddev / std::sqrt(n);
    }
    return summary;
}

Decision suggest_decision(const GameSummary& summary, const DecisionPolicy& policy) {
    if (summary.pairs_compared < policy.min_pairs) {
        return Decision::Hold;
    }
    if (summary.failure_rate > policy.max_failure_rate) {
        return Decision::Hold;
    }
    if (!summary.mean_difference || !summary.standard_error) {
        return Decision::Hold;
    }
    const double mean = *summary.mean_difference;
    const double se = *summary.standard_error;
    // 標準誤差が0の場合は、平均差の符号だけで判断する。
    if (mean > 0.0 && mean >= policy.z_threshold * se) {
        return Decision::Adopt;
    }
    if (mean < 0.0 && -mean >= policy.z_threshold * se) {
        return Decision::Reject;
    }
    return Decision::Hold;
}

ReviewRecordDraft make_review_draft(const GameSummary& summary, const DecisionPolicy& policy) {
    ReviewRecordDraft draft;
    draft.technique = to_string(summary.technique);
    draft.game_id = summary.game_id;
    draft.decision = suggest_decision(summary, policy);

    if (summary.mean_difference && summary.standard_error) {
        draft.expected_benefit = "平均差 " + std::to_string(*summary.mean_difference) + " " + summary.score_unit +
                                 "（標準誤差 " + std::to_string(*summary.standard_error) + "、比較 " +
                                 std::to_string(summary.pairs_compared) + " seed）";
    } else {
        draft.expected_benefit = "未測定（比較できた seed が不足）";
    }
    draft.cost = "計算予算 " + std::to_string(summary.budget.amount) + " " + summary.budget.unit +
                 "（両腕同一）、失敗率 " + std::to_string(summary.failure_rate);
    draft.decision_reason = "判断は閾値（最小比較数 " + std::to_string(policy.min_pairs) + "、失敗率上限 " +
                            std::to_string(policy.max_failure_rate) + "、z " +
                            std::to_string(policy.z_threshold) + "）による下書きです。最終判断は人が行います";
    // #77 の記録項目のうち、ベンチマークからは決められないものを残す。
    draft.pending_fields = {"applicability", "game_specific_constraints", "license"};
    return draft;
}

}  // namespace kadoka::transfer_benchmark
