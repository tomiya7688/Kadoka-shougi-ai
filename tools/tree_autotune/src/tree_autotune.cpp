#include "kadoka/tree_autotune/tree_autotune.hpp"

#include "kadoka/best/champion_gate.hpp"
#include "kadoka/best/manifest.hpp"
#include "kadoka/tree_strategy/tree_search_strategy.hpp"
#include "kadoka/tuning/auto_tuning.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::tree_autotune {

namespace {

using kadoka::best::ArtifactReference;
using kadoka::best::EvaluationSummary;
using kadoka::best::GateDecisionKind;
using kadoka::best::GateInput;
using kadoka::tree_strategy::PuctStrategy;
using kadoka::tree_training::ComparePlan;
using kadoka::tree_training::CompareSide;
using kadoka::tree_training::ComparisonResult;
using kadoka::tree_training::DataSource;
using kadoka::tree_training::SourceWeights;
using kadoka::tree_training::TreeTrainingBaseModel;

// {
//   責務: [kCandidateSideName: 同条件比較で候補側に付ける名前を与える],
//   補足: [識別子の規則に合う英字]
// }
constexpr const char* kCandidateSideName = "candidate";

// {
//   責務: [kChampionSideName: 同条件比較で公式側に付ける名前を与える],
//   補足: [識別子の規則に合う英字]
// }
constexpr const char* kChampionSideName = "champion";

// {
//   責務: [kNegaiModelId: 評価ゲートの参照に使う願いの大樹の model_id を与える],
//   補足: [tree_training の kNegaiNoTaijuModelId と同じ値]
// }
constexpr const char* kNegaiModelId = "kadoka.shogi.negai_no_taiju";

// {
//   責務: [kCandidateModelId: 評価ゲートで候補を公式と区別する model_id を与える],
//   補足: [候補は公式と別の識別子にする（同一の識別子は判定できない）]
// }
constexpr const char* kCandidateModelId = "kadoka.shogi.negai_no_taiju.candidate";

// {
//   責務: [elo_from_rate: 得点率を rating 差（Elo 換算）にする],
//   処理: [1: 得点率を 0.01 から 0.99 に収める] [2: 400 * log10(s / (1 - s)) を返す],
//   引数: [rate: 得点率],
//   戻り値: [elo: rating 差],
//   副作用: [なし],
//   エラー: [なし]
// }
double elo_from_rate(double rate) {
    const double clamped = std::clamp(rate, 0.01, 0.99);
    return 400.0 * std::log10(clamped / (1.0 - clamped));
}

// {
//   責務: [json_number: 実数を、固定の桁数の JSON の数値文字列にする],
//   処理: [1: 小数9桁で書式化する],
//   引数: [value: 実数],
//   戻り値: [text: 数値の文字列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string json_number(double value) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.9f", value);
    return std::string(buffer);
}

// {
//   責務: [make_search_space: 自動チューニングの探索空間（PUCT の係数と league・external の重み）を作る],
//   処理: [1: 探索係数は 0.1 から 3.0 の範囲で30分割にする] [2: 重みは 0 から 1 の範囲で10分割にする],
//   引数: [なし],
//   戻り値: [space: 探索空間],
//   副作用: [なし],
//   エラー: [なし]
// }
kadoka::tuning::ParameterSpace make_search_space() {
    kadoka::tuning::ParameterSpace space;
    space.parameters.push_back(kadoka::tuning::ParameterSpec{"puct_exploration", 0.1, 3.0, 30});
    space.parameters.push_back(kadoka::tuning::ParameterSpec{"league_weight", 0.0, 1.0, 10});
    space.parameters.push_back(kadoka::tuning::ParameterSpec{"external_weight", 0.0, 1.0, 10});
    return space;
}

// {
//   責務: [candidate_from_values: 候補生成の値の一覧から、願いの大樹の設定を作る],
//   処理: [1: 名前で値を引く] [2: 見つからない値は公式の設定を使う],
//   引数: [values: 候補の値の一覧] [champion: 公式の設定（UCT の係数は常にこれを使う）],
//   戻り値: [candidate: 候補の設定],
//   副作用: [なし],
//   エラー: [なし]
// }
TreeCandidate candidate_from_values(const std::vector<kadoka::tuning::ParameterValue>& values,
                                    const TreeCandidate& champion) {
    TreeCandidate candidate = champion;
    for (const kadoka::tuning::ParameterValue& value : values) {
        if (value.name == "puct_exploration")
            candidate.puct_exploration = value.value;
        else if (value.name == "league_weight")
            candidate.league_weight = value.value;
        else if (value.name == "external_weight")
            candidate.external_weight = value.value;
    }
    return candidate;
}

// {
//   責務: [summary_for: 同条件比較の結果から、評価ゲートに渡す片側の集計を作る],
//   処理: [1: 勝ちと負けを側に応じて入れ替える] [2: 基準 rating と差から rating を決める],
//   引数: [result: 同条件比較の結果] [is_candidate: 候補側なら真],
//   戻り値: [summary: 評価ゲートの入力],
//   副作用: [なし],
//   エラー: [なし]
// }
EvaluationSummary summary_for(const ComparisonResult& result, bool is_candidate) {
    EvaluationSummary summary;
    summary.model = ArtifactReference{is_candidate ? kCandidateModelId : kNegaiModelId,
                                      is_candidate ? kCandidateSideName : kChampionSideName};
    summary.games = result.games;
    summary.draws = result.draws;
    summary.wins = is_candidate ? result.first_wins : result.second_wins;
    summary.losses = is_candidate ? result.second_wins : result.first_wins;
    const double margin = elo_from_rate(result.first_score_rate());
    summary.rating = is_candidate ? kAutotuneBaseRating + margin : kAutotuneBaseRating;
    return summary;
}

// {
//   責務: [trial_json: 1回の試行（候補の設定・目的値・対局数）を JSON の1要素にする],
//   処理: [1: 候補の設定を書く] [2: 目的値と対局数を書く],
//   引数: [index: 候補の添字] [candidate: 候補の設定] [objective: 目的値（公式に対する得点率）] [result: 同条件比較の結果],
//   戻り値: [json: JSON の1要素],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string trial_json(std::size_t index, const TreeCandidate& candidate, double objective,
                       const ComparisonResult& result) {
    return "    {\"index\": " + std::to_string(index) +
           ", \"puct_exploration\": " + json_number(candidate.puct_exploration) +
           ", \"league_weight\": " + json_number(candidate.league_weight) +
           ", \"external_weight\": " + json_number(candidate.external_weight) +
           ", \"objective\": " + json_number(objective) + ", \"games\": " + std::to_string(result.games) + "}";
}

} // namespace

SourceWeights source_weights_of(const TreeCandidate& candidate) noexcept {
    SourceWeights weights{};
    weights[static_cast<std::size_t>(DataSource::Self)] = 1.0;
    weights[static_cast<std::size_t>(DataSource::League)] = candidate.league_weight;
    weights[static_cast<std::size_t>(DataSource::External)] = candidate.external_weight;
    weights[static_cast<std::size_t>(DataSource::HumanKifu)] = 0.0;
    weights[static_cast<std::size_t>(DataSource::ImportedModel)] = 0.0;
    return weights;
}

TreeAutotuneReport run_tree_autotune(const TreeTrainingBaseModel& model, const TreeCandidate& champion,
                                     const TreeAutotuneSpec& spec) {
    TreeAutotuneReport report;
    const kadoka::tuning::ParameterSpace space = make_search_space();
    const kadoka::tuning::RandomSearchStrategy optimizer;
    const auto generated = optimizer.generate(space, spec.candidates, spec.seed);

    // 公式側は、この実行の間は変えない。
    const PuctStrategy champion_strategy(champion.puct_exploration);
    const CompareSide champion_side{kChampionSideName, &champion_strategy, source_weights_of(champion)};

    std::vector<kadoka::tuning::ObjectiveResult> objectives;
    std::vector<ComparisonResult> results;
    for (const kadoka::tuning::CandidateConfig& config : generated) {
        const TreeCandidate candidate = candidate_from_values(config.values, champion);
        const PuctStrategy candidate_strategy(candidate.puct_exploration);
        const CompareSide candidate_side{kCandidateSideName, &candidate_strategy, source_weights_of(candidate)};
        ComparisonResult result =
            kadoka::tree_training::compare_tree_sides(model, candidate_side, champion_side, spec.plan);
        const double objective = result.first_score_rate();

        report.candidates.push_back(candidate);
        report.objectives.push_back(objective);
        objectives.push_back(kadoka::tuning::ObjectiveResult{config.index, objective});
        results.push_back(std::move(result));
    }

    report.best_index = kadoka::tuning::select_best(objectives);

    std::string trials;
    for (std::size_t index = 0; index < report.candidates.size(); ++index) {
        if (index > 0)
            trials += ",\n";
        trials += trial_json(index, report.candidates[index], report.objectives[index], results[index]);
    }

    if (report.best_index) {
        const std::size_t best = *report.best_index;
        report.best_comparison = results[best];

        // 評価ゲートの入力。安全指標は未定義のため、欠落を不合格にしない（#428 の評価セットで定める）。
        GateInput input;
        input.champion = summary_for(results[best], false);
        input.candidate = summary_for(results[best], true);
        // 最少局数が0なら、比較の局数（2 × 組数）を使う。
        const std::uint64_t min_games =
            spec.min_games == 0 ? static_cast<std::uint64_t>(2) * spec.plan.pairs : spec.min_games;
        input.thresholds.min_games_champion = min_games;
        input.thresholds.min_games_candidate = min_games;
        input.thresholds.min_score_rate = spec.min_score_rate;
        input.thresholds.min_rating_margin = spec.min_rating_margin;
        input.policy.rule = kadoka::best::PromotionRule::score_rate_and_rating_margin;
        input.policy.require_safety_metrics = false; // 安全指標は未定義: #428

        const kadoka::best::GateEvaluation evaluation = kadoka::best::evaluate_champion_gate(input);
        if (!evaluation.issues.empty() || !evaluation.decision)
            throw std::invalid_argument("champion gate input is invalid");
        report.promoted = evaluation.decision->decision == GateDecisionKind::promote;
        report.gate_decision_json = kadoka::best::serialize_champion_gate_decision(*evaluation.decision);
    }

    const std::string best_text = report.best_index ? std::to_string(*report.best_index) : "null";
    report.tuning_state_json = "{\n"
                               "  \"schema_version\": 1,\n"
                               "  \"status\": \"completed\",\n"
                               "  \"generation\": 1,\n"
                               "  \"optimizer\": {\"name\": \"random_search\", \"seed\": " +
                               std::to_string(spec.seed) + ", \"candidates\": " + std::to_string(spec.candidates) +
                               ", \"fixed_uct_exploration\": " + json_number(champion.uct_exploration) +
                               "},\n"
                               "  \"champion\": {\"puct_exploration\": " +
                               json_number(champion.puct_exploration) +
                               ", \"league_weight\": " + json_number(champion.league_weight) +
                               ", \"external_weight\": " + json_number(champion.external_weight) +
                               "},\n"
                               "  \"best_index\": " +
                               best_text +
                               ",\n"
                               "  \"promoted\": " +
                               (report.promoted ? "true" : "false") +
                               ",\n"
                               "  \"trials\": [\n" +
                               trials +
                               "\n  ]\n"
                               "}\n";
    return report;
}

} // namespace kadoka::tree_autotune
