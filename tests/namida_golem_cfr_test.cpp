// 涙のハートゴーレムの CFR 参照実装（Kuhn poker）を検証する。
// 検証: 収束（CFR / CFR+ / DCFR）、搾取可能性の低下、artifactの分離と往復、未選択候補の反実仮想、記録の検査。

#include "kadoka/namida_golem/cfr_solver.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>

namespace {

using kadoka::namida_golem::ArtifactKind;
using kadoka::namida_golem::CfrVariant;
using kadoka::namida_golem::CounterfactualRecord;
using kadoka::namida_golem::KuhnCfrSolver;
using kadoka::namida_golem::TableArtifact;

int g_failures = 0;

// {
//   責務: [expect: 条件を検査し、失敗を標準エラーへ記録する],
//   引数: [condition: 期待する条件] [message: 失敗時の説明]
//   副作用: [失敗時は g_failures を増やす]
// }
void expect(bool condition, const std::string& message) {
    if (!condition) {
        ++g_failures;
        std::cerr << "FAILED: " << message << '\n';
    }
}

// {
//   責務: [check_convergence: 更新規則ごとに反復し、搾取可能性とゲーム値を検査する],
//   引数: [variant: 更新規則]
// }
void check_convergence(CfrVariant variant) {
    KuhnCfrSolver solver(variant);
    solver.run(3000);
    const double exploitability = solver.exploitability();
    const double value = solver.game_value_p0();
    expect(exploitability < 0.01, "搾取可能性が十分に下がること");
    expect(std::abs(value - (-1.0 / 18.0)) < 0.005, "Player 0 の期待値が Kuhn poker の理論値 -1/18 に近いこと");
}

// {
//   責務: [check_artifact_separation: regret と平均戦略を別artifactとして往復保存できることを検査する]
// }
void check_artifact_separation() {
    KuhnCfrSolver solver(CfrVariant::discounted);
    solver.run(200);
    const TableArtifact regret = solver.regret_artifact();
    const TableArtifact average = solver.average_strategy_artifact();
    expect(regret.kind == ArtifactKind::regret, "regret artifact の種類が regret であること");
    expect(average.kind == ArtifactKind::average_strategy, "平均戦略 artifact の種類が average_strategy であること");

    std::string error;
    const auto parsed = kadoka::namida_golem::parse_artifact(kadoka::namida_golem::serialize_artifact(regret), &error);
    expect(parsed.has_value(), "regret artifact が読み込めること: " + error);
    if (parsed) {
        expect(parsed->kind == ArtifactKind::regret, "読み込み後も regret であること");
        expect(parsed->variant == CfrVariant::discounted, "読み込み後も更新規則が保持されること");
        expect(parsed->iterations == 200, "読み込み後も反復数が保持されること");
        expect(parsed->rows.size() == regret.rows.size(), "行数が保持されること");
        expect(parsed->rows.size() == 12, "Kuhn poker の情報集合 12 個が保存されること");
        for (std::size_t i = 0; i < parsed->rows.size() && i < regret.rows.size(); ++i) {
            expect(parsed->rows[i].values == regret.rows[i].values, "後悔和の値が完全一致で保持されること");
        }
    }

    const auto average_parsed =
        kadoka::namida_golem::parse_artifact(kadoka::namida_golem::serialize_artifact(average), &error);
    expect(average_parsed.has_value() && average_parsed->kind == ArtifactKind::average_strategy,
           "平均戦略 artifact が種類を保ったまま読み込めること");

    const std::string text = kadoka::namida_golem::serialize_artifact(regret);
    const std::string future = "namida_golem_artifact\tv2" + text.substr(text.find('\t') + 3);
    expect(!kadoka::namida_golem::parse_artifact(future, &error).has_value(), "未対応の版は拒否されること");
    expect(!kadoka::namida_golem::parse_artifact("namida_golem_artifact\tv1\tkind=regret\tvariant=plus\t"
                                                 "adapter=kuhn-1\titerations=1\n0:0:\tnan\n",
                                                 &error)
                .has_value(),
           "非有限値は拒否されること");
}

// {
//   責務: [check_counterfactual_records: 1反復後の記録で、未選択候補にも反実仮想後悔が出ることと記録の検査を確かめる]
// }
void check_counterfactual_records() {
    KuhnCfrSolver solver(CfrVariant::vanilla);
    solver.run(1);
    const auto records = kadoka::namida_golem::build_counterfactual_records(solver);
    expect(records.size() == 24, "12 情報集合 × 2 候補の 24 件が作られること");

    bool found_nonzero_candidate = false;
    for (const CounterfactualRecord& record : records) {
        expect(kadoka::namida_golem::validate_record(record).empty(), "生成した記録が検査を通ること");
        expect(!record.actual_action.has_value(), "厳密列挙の記録は観測した手を持たないこと");
        expect(record.source_confidence == 1.0, "厳密列挙の信頼度は 1 であること");
        if (std::abs(record.instantaneous_regret) > 1e-9) {
            found_nonzero_candidate = true;
        }
    }
    expect(found_nonzero_candidate, "未選択候補の反実仮想後悔が計算されること");

    // 情報集合ごとに、平均戦略で重みを付けた瞬間後悔の和が0になること。
    for (std::size_t i = 0; i + 1 < records.size(); i += 2) {
        const CounterfactualRecord& first = records[i];
        const CounterfactualRecord& second = records[i + 1];
        expect(first.state_ref == second.state_ref, "同じ情報集合の候補が隣接していること");
        const auto sigma = solver.average_strategy_map().at(first.state_ref);
        const double weighted = sigma[0] * first.instantaneous_regret + sigma[1] * second.instantaneous_regret;
        expect(std::abs(weighted) < 1e-9, "平均戦略で重み付けした瞬間後悔の和が0になること");
    }
}

// {
//   責務: [check_record_validation: 記録検査が不正な項目を拒否することを確かめる]
// }
void check_record_validation() {
    CounterfactualRecord record;
    record.game = "kuhn_poker";
    record.state_ref = "0:0:";
    record.legal_candidates = {"p", "b"};
    record.candidate_action = "p";
    record.source_engine = "exact_enumeration";
    record.source_confidence = 0.5;
    expect(kadoka::namida_golem::validate_record(record).empty(), "正しい記録は通ること");

    record.source_confidence = 1.5;
    expect(!kadoka::namida_golem::validate_record(record).empty(), "信頼度 1 超は拒否されること");
    record.source_confidence = 0.5;

    record.candidate_action = "c";
    expect(!kadoka::namida_golem::validate_record(record).empty(), "合法候補にない手は拒否されること");
    record.candidate_action = "p";

    record.actual_action = "f";
    expect(!kadoka::namida_golem::validate_record(record).empty(), "合法候補にない実際の手は拒否されること");
}

} // namespace

// {
//   責務: [main: 全検査を実行し、失敗があれば非0で終了する],
//   戻り値: [0 は成功、1 は失敗]
// }
int main() {
    check_convergence(CfrVariant::vanilla);
    check_convergence(CfrVariant::plus);
    check_convergence(CfrVariant::discounted);

    KuhnCfrSolver fresh(CfrVariant::vanilla);
    expect(fresh.exploitability() > 0.05, "一様戦略の搾取可能性は正であること");

    KuhnCfrSolver short_run(CfrVariant::vanilla);
    short_run.run(100);
    KuhnCfrSolver long_run(CfrVariant::vanilla);
    long_run.run(3000);
    expect(long_run.exploitability() < short_run.exploitability(), "反復を増やすと搾取可能性が下がること");

    check_artifact_separation();
    check_counterfactual_records();
    check_record_validation();

    if (g_failures != 0) {
        std::cerr << g_failures << " 件の検査に失敗しました\n";
        return EXIT_FAILURE;
    }
    std::cout << "namida_golem_cfr_test: all checks passed\n";
    return EXIT_SUCCESS;
}
