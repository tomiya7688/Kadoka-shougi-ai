#pragma once

#include "kadoka/namida_golem/cfr_solver.hpp"
#include "kadoka/namida_golem/generic_cfr.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace kadoka::namida_golem {

// {
//   責務: [build_generic_records: 反復済みのソルバーから、全情報集合の全候補について反実仮想記録を作る],
//   引数: [solver: 反復済みのソルバー]
//   戻り値: [情報集合の順、候補の順に並んだ記録。actual_action と actual_value は観測がないため nullopt]
//   補足: [反実仮想値は相手と偶然の到達確率に、平均戦略の続きを掛けて求める。完全情報の決定（全情報集合が1ノード）では reach_probability を nullopt にする]
// }
std::vector<CounterfactualRecord> build_generic_records(const GenericCfrSolver& solver);

// {
//   責務: [LearningRun: 割引指数の自動選択つきの学習1回の結果を保持する],
//   フィールド: [selection: 選んだ値と全候補の計測結果] [selection_json: 学習記録・個体の設定に残す選択の記録] [solver: 選んだ値で学習したソルバー] [records: 選択の記録つきの反実仮想記録]
// }
struct LearningRun {
    DiscountSelection selection;
    std::string selection_json;
    GenericCfrSolver solver;
    std::vector<CounterfactualRecord> records;
};

// {
//   責務: [run_learning: 学習するゲーム自身で割引指数を自動選択してから DCFR を学習し、学習記録を作る],
//   引数: [game: 学習するゲーム] [iterations: 学習の反復数] [selection_budget: 候補ごとの自己計測のノード訪問数] [candidates: 候補（空なら既定の一覧）]
//   戻り値: [LearningRun。ソルバーと全記録に discount_selection_json が入る],
//   エラー: [selection_budget が0なら std::invalid_argument]
// }
LearningRun run_learning(std::shared_ptr<const ExplicitGame> game, std::size_t iterations,
                         std::uint64_t selection_budget, std::vector<DiscountParams> candidates = {});

// {
//   責務: [reanalysis_order: 記録を瞬間的な後悔の絶対値が大きい順に並べた添字の一覧を返す（Active Regret Reanalysis の優先度）],
//   引数: [records: 記録の一覧]
//   戻り値: [添字の一覧。同じ大きさなら元の順を保つ]
// }
std::vector<std::size_t> reanalysis_order(const std::vector<CounterfactualRecord>& records);

// {
//   責務: [ReanalysisReport: 選んだ記録を再解析した結果の要約を保持する],
//   フィールド: [
//     selected: 再解析した件数,
//     total_abs_change: 再解析前後の反実仮想値の差の絶対値の合計（stale な値の誤差の総量）,
//     missing: 現在のソルバーに対応する記録が無かった件数
//   ]
// }
struct ReanalysisReport {
    std::size_t selected = 0;
    double total_abs_change = 0.0;
    std::size_t missing = 0;
};

// {
//   責務: [reanalyze_selected: 選んだ記録を、現在のソルバーの厳密な評価で作り直す],
//   引数: [records: 更新する記録の一覧（in/out）] [selected: 再解析する添字] [fresh: 現在のソルバー]
//   戻り値: [再解析の要約]
//   副作用: [選んだ記録の反実仮想値・瞬間的後悔・累積後悔・版・来歴（reanalysis:exact_tree）を更新する]
// }
ReanalysisReport reanalyze_selected(std::vector<CounterfactualRecord>& records,
                                    const std::vector<std::size_t>& selected, const GenericCfrSolver& fresh);

// {
//   責務: [RegretExpertReport: 賢者メリースライムの Expert として返す、後悔と行動確率の診断（Expert I/F の案）],
//   フィールド: [
//     state_ref: 情報集合キー,
//     candidates: 合法な候補行動,
//     candidate_regret: 候補ごとの瞬間的後悔,
//     action_probability: 平均戦略の行動確率,
//     regret_confidence: 後悔の信頼度（0以上1以下）,
//     hard_position: 後悔が閾値を超える候補があるか,
//     model_version: 学習物の版
//   ]
// }
struct RegretExpertReport {
    std::string state_ref;
    std::vector<std::string> candidates;
    std::vector<double> candidate_regret;
    std::vector<double> action_probability;
    double regret_confidence = 0.0;
    bool hard_position = false;
    std::string model_version;
};

// {
//   責務: [make_regret_expert_report: 指定の情報集合について Expert 報告を作る],
//   引数: [solver: 反復済みのソルバー] [infoset: 情報集合番号] [hard_threshold: 困難局面と判定する後悔の閾値（#309 仮値）]
//   戻り値: [Expert 報告]
//   補足: [信頼度は 1 - (現在の搾取可能性 / 一様戦略の搾取可能性) を 0 以上 1 以下に収めた値（#309 仮値の式）]
// }
RegretExpertReport make_regret_expert_report(const GenericCfrSolver& solver, std::size_t infoset,
                                             double hard_threshold);

// {
//   責務: [validate_expert_report: Expert 報告の項目を検査する],
//   引数: [report: 検査する報告]
//   戻り値: [問題がなければ空文字列。問題があれば理由]
//   補足: [候補と値の件数が一致し、確率の和が1、値が有限、信頼度が [0,1] であることを検査する]
// }
std::string validate_expert_report(const RegretExpertReport& report);

} // namespace kadoka::namida_golem
