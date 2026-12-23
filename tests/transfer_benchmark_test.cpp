#include "kadoka/transfer_benchmark/transfer_benchmark.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::transfer_benchmark;

/* {
  "責務": {
    "require": "Releaseでも回帰条件を評価し、失敗理由を報告する"
  },
  "処理": [
    "条件が偽なら例外を送出する"
  ],
  "引数": {
    "condition": "期待条件",
    "message": "失敗理由"
  },
  "戻り値": [],
  "エラー": [
    "期待条件が偽ならruntime_error"
  ]
} */
void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {
  "責務": {
    "expect_throws": "関数が std::invalid_argument を送出することを確認する"
  },
  "処理": [
    "関数を実行し、invalid_argument が出なければ例外にする"
  ],
  "引数": {
    "action": "検査する処理",
    "message": "失敗理由"
  },
  "戻り値": [],
  "エラー": [
    "invalid_argument が送出されないときruntime_error"
  ]
} */
template <typename Action> void expect_throws(Action action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": {
    "make_manifest": "テスト用の実験 manifest を作る",
    "戻り値": "shougi・alpha-beta・seed 1..3 の manifest"
  }
} */
ExperimentManifest make_manifest() {
    ExperimentManifest manifest;
    manifest.experiment_id = "exp-001";
    manifest.game_id = "shougi";
    manifest.technique = TechniqueFamily::AlphaBeta;
    manifest.config_id = "cfg-a";
    manifest.config_version = "v1";
    manifest.budget = ComputeBudget{"nodes", 1000};
    manifest.seeds = {1, 2, 3};
    manifest.score_unit = "centipawn";
    return manifest;
}

/* {
  "責務": {
    "record": "試行記録を1件作る",
    "引数": {
      "seed": "seed",
      "arm": "腕",
      "score": "得点"
    },
    "戻り値": "Completed の試行記録"
  }
} */
TrialRecord record(std::uint64_t seed, Arm arm, double score) {
    TrialRecord trial;
    trial.experiment_id = "exp-001";
    trial.game_id = "shougi";
    trial.seed = seed;
    trial.arm = arm;
    trial.outcome = TrialOutcome::Completed;
    trial.score = score;
    trial.compute_used = 500;
    return trial;
}

/* {
  "責務": {
    "failed_record": "失敗した試行記録を1件作る",
    "引数": {
      "seed": "seed",
      "arm": "腕"
    },
    "戻り値": "Failed の試行記録（理由つき）"
  }
} */
TrialRecord failed_record(std::uint64_t seed, Arm arm) {
    TrialRecord trial = record(seed, arm, 0.0);
    trial.outcome = TrialOutcome::Failed;
    trial.failure_reason = "timeout";
    return trial;
}

/* {
  "責務": {
    "test_enum_names": "列挙の結果 schema 名を確認する"
  }
} */
void test_enum_names() {
    require(to_string(TechniqueFamily::TdValue) == "td_value", "TD/Value の名前が違う");
    require(to_string(TechniqueFamily::OpponentModeling) == "opponent_modeling", "Opponent の名前が違う");
    require(to_string(Arm::Baseline) == "baseline", "baseline の名前が違う");
    require(to_string(Arm::TechniqueAdded) == "technique_added", "technique_added の名前が違う");
}

/* {
  "責務": {
    "test_initial_matrix_shape": "初期マトリクスが Issue の行とゲームの対応を持つことを確認する"
  }
} */
void test_initial_matrix_shape() {
    const auto cells = initial_matrix();
    // AB 3 + MCTS 4 + TD 5 + UR 5 + Beam 1 + Opponent 1
    require(cells.size() == 19, "初期マトリクスのセル数が違う");
    std::size_t mcts = 0;
    std::size_t beam_tetris = 0;
    for (const auto& cell : cells) {
        require(cell.blocked_by.empty(), "初期セルは未計画で blocked_by が空であるべき");
        if (cell.technique == TechniqueFamily::Mcts) {
            ++mcts;
        }
        if (cell.technique == TechniqueFamily::BeamValue && cell.game_id == "tetris") {
            ++beam_tetris;
        }
    }
    require(mcts == 4, "MCTS は4ゲームのはず");
    require(beam_tetris == 1, "Beam+Value は Tetris のセルを持つべき");
}

/* {
  "責務": {
    "test_plan_matrix_blocks_missing_adapters": "Adapter が無いゲームのセルが待ちになり、依存の有無を Issue 番号でなく利用可能なゲームで決めることを確認する"
  }
} */
void test_plan_matrix_blocks_missing_adapters() {
    const auto plan = plan_matrix(initial_matrix(), {"shougi"});
    require(plan.runnable.size() == 4, "将棋の AB・MCTS・TD・Uncertainty の4セルだけ実行可能のはず");
    for (const auto& cell : plan.runnable) {
        require(cell.game_id == "shougi", "実行可能なのは将棋だけのはず");
        require(cell.blocked_by.empty(), "実行可能セルは blocked_by が空のはず");
    }
    require(plan.runnable.size() + plan.blocked.size() == 19, "セルの総数が合わない");
    for (const auto& cell : plan.blocked) {
        require(cell.blocked_by == cell.game_id, "待ちセルは不足している game_id を示すはず");
    }
}

/* {
  "責務": {
    "test_manifest_validation": "manifest の必須項目・予算・seed の検査を確認する"
  }
} */
void test_manifest_validation() {
    validate_manifest(make_manifest());

    auto no_id = make_manifest();
    no_id.experiment_id.clear();
    expect_throws([&] { validate_manifest(no_id); }, "experiment_id の空を拒否していない");

    auto zero_budget = make_manifest();
    zero_budget.budget.amount = 0;
    expect_throws([&] { validate_manifest(zero_budget); }, "予算0を拒否していない");

    auto no_seed = make_manifest();
    no_seed.seeds.clear();
    expect_throws([&] { validate_manifest(no_seed); }, "seed 空を拒否していない");

    auto dup_seed = make_manifest();
    dup_seed.seeds = {1, 1};
    expect_throws([&] { validate_manifest(dup_seed); }, "seed 重複を拒否していない");
}

/* {
  "責務": {
    "test_trial_validation": "試行記録が manifest と整合することと、失敗理由の必須を確認する"
  }
} */
void test_trial_validation() {
    const auto manifest = make_manifest();

    auto wrong_game = record(1, Arm::Baseline, 1.0);
    wrong_game.game_id = "chess";
    expect_throws([&] { validate_trial(manifest, wrong_game); }, "game_id の不一致を拒否していない");

    auto unknown_seed = record(99, Arm::Baseline, 1.0);
    expect_throws([&] { validate_trial(manifest, unknown_seed); }, "seed の不一致を拒否していない");

    auto nan_score = record(1, Arm::Baseline, std::nan(""));
    expect_throws([&] { validate_trial(manifest, nan_score); }, "NaN の得点を拒否していない");

    auto no_reason = failed_record(1, Arm::Baseline);
    no_reason.failure_reason.clear();
    expect_throws([&] { validate_trial(manifest, no_reason); }, "失敗理由の空を拒否していない");

    auto over_budget = record(1, Arm::Baseline, 1.0);
    over_budget.compute_used = 1001;
    expect_throws([&] { validate_trial(manifest, over_budget); }, "予算超過を拒否していない");
}

/* {
  "責務": {
    "test_paired_differences": "seed ごとの差と、欠損・重複の扱いを確認する"
  }
} */
void test_paired_differences() {
    const auto manifest = make_manifest();
    const std::vector<TrialRecord> records = {
        record(1, Arm::Baseline, 1.0),       record(1, Arm::TechniqueAdded, 3.0), record(2, Arm::Baseline, 2.0),
        record(2, Arm::TechniqueAdded, 1.0), record(3, Arm::Baseline, 0.0),       record(3, Arm::TechniqueAdded, 0.0),
    };
    const auto pairs = paired_differences(manifest, records);
    require(pairs.size() == 3, "ペア数が seed 数と違う");
    require(pairs[0].compared && pairs[0].difference == 2.0, "seed 1 の差が違う");
    require(pairs[1].compared && pairs[1].difference == -1.0, "seed 2 の差が違う");
    require(pairs[2].compared && pairs[2].difference == 0.0, "seed 3 の差が違う");

    // 欠けた腕は例外（欠損は Failed として記録する決まり）。
    const std::vector<TrialRecord> missing = {record(1, Arm::Baseline, 1.0)};
    expect_throws([&] { paired_differences(manifest, missing); }, "欠損を拒否していない");

    // 同じ seed と腕の重複は例外。
    const std::vector<TrialRecord> duplicated = {
        record(1, Arm::Baseline, 1.0),       record(1, Arm::Baseline, 2.0),       record(1, Arm::TechniqueAdded, 1.0),
        record(2, Arm::Baseline, 1.0),       record(2, Arm::TechniqueAdded, 1.0), record(3, Arm::Baseline, 1.0),
        record(3, Arm::TechniqueAdded, 1.0),
    };
    expect_throws([&] { paired_differences(manifest, duplicated); }, "重複を拒否していない");
}

/* {
  "責務": {
    "test_summary_keeps_failures": "失敗した seed を除外せず数え、平均差・標準誤差・勝率を比較数で計算することを確認する"
  }
} */
void test_summary_keeps_failures() {
    auto manifest = make_manifest();
    manifest.seeds = {1, 2, 3, 4};
    const std::vector<TrialRecord> records = {
        record(1, Arm::Baseline, 0.0),         record(1, Arm::TechniqueAdded, 2.0),  // 差 2
        record(2, Arm::Baseline, 0.0),         record(2, Arm::TechniqueAdded, 4.0),  // 差 4
        record(3, Arm::Baseline, 0.0),         record(3, Arm::TechniqueAdded, -2.0), // 差 -2
        failed_record(4, Arm::TechniqueAdded), // 失敗は数えるが比較しない
        record(4, Arm::Baseline, 0.0),
    };
    const auto summary = summarize(manifest, records);
    require(summary.game_id == "shougi", "game_id が違う");
    require(summary.pairs_total == 4, "pairs_total が違う");
    require(summary.pairs_compared == 3, "pairs_compared が違う");
    require(summary.failed_pairs == 1, "失敗 seed を数えていない");
    require(std::abs(summary.failure_rate - 0.25) < 1e-12, "failure_rate が違う");
    // 差は 2, 4, -2。平均 4/3。
    require(summary.mean_difference && std::abs(*summary.mean_difference - 4.0 / 3.0) < 1e-12, "平均差が違う");
    // 標本分散 = ((2/3)^2 + (8/3)^2 + (-10/3)^2) / 2 = (4+64+100)/9/2 = 84/9 → 標準偏差 √(84/9)、標準誤差 √(84/9)/√3。
    const double expected_se = std::sqrt(84.0 / 9.0) / std::sqrt(3.0);
    require(summary.standard_error && std::abs(*summary.standard_error - expected_se) < 1e-12, "標準誤差が違う");
    require(summary.win_rate && std::abs(*summary.win_rate - 2.0 / 3.0) < 1e-12, "勝率が違う");
}

/* {
  "責務": {
    "test_summary_without_comparable_pairs": "比較できる seed が無いとき、平均差などを未測定（空）にすることを確認する"
  }
} */
void test_summary_without_comparable_pairs() {
    auto manifest = make_manifest();
    manifest.seeds = {1};
    const std::vector<TrialRecord> records = {
        failed_record(1, Arm::Baseline),
        record(1, Arm::TechniqueAdded, 1.0),
    };
    const auto summary = summarize(manifest, records);
    require(summary.pairs_compared == 0, "比較数は0のはず");
    require(summary.failure_rate == 1.0, "失敗率は1のはず");
    require(!summary.mean_difference && !summary.standard_error && !summary.win_rate, "未測定の値は空のはず");
    require(suggest_decision(summary, DecisionPolicy{}) == Decision::Hold, "比較不足は保留のはず");
}

/* {
  "責務": {
    "test_decision_and_review_draft": "判断の下書きと #77 の Review 記録の欠け項目を確認する"
  }
} */
void test_decision_and_review_draft() {
    GameSummary summary;
    summary.game_id = "othello";
    summary.technique = TechniqueFamily::Mcts;
    summary.score_unit = "discs";
    summary.budget = ComputeBudget{"playouts", 100};
    summary.pairs_total = 40;
    summary.pairs_compared = 40;
    summary.failed_pairs = 0;
    summary.failure_rate = 0.0;
    summary.mean_difference = 1.0;
    summary.standard_error = 0.2; // z = 5 で有意に正
    summary.win_rate = 0.8;

    DecisionPolicy policy;
    require(suggest_decision(summary, policy) == Decision::Adopt, "有意に正なら採用の下書きのはず");

    summary.mean_difference = -1.0;
    require(suggest_decision(summary, policy) == Decision::Reject, "有意に負なら不採用の下書きのはず");

    summary.mean_difference = 0.1; // z = 0.5 で有意ではない
    require(suggest_decision(summary, policy) == Decision::Hold, "有意でなければ保留のはず");

    summary.mean_difference = 1.0;
    summary.failure_rate = 0.5;
    require(suggest_decision(summary, policy) == Decision::Hold, "失敗率が高ければ保留のはず");

    const auto draft = make_review_draft(summary, policy);
    require(draft.technique == "mcts" && draft.game_id == "othello", "下書きの手法・ゲームが違う");
    require(draft.decision == Decision::Hold, "下書きの判断が違う");
    require(draft.pending_fields.size() == 3, "人が埋める項目が3つのはず");
}

} // namespace

/* {
  "責務": {
    "main": "テストを順に実行し、結果を終了コードに変換する"
  },
  "戻り値": "全て成功なら0、失敗なら1"
} */
int main() {
    try {
        test_enum_names();
        test_initial_matrix_shape();
        test_plan_matrix_blocks_missing_adapters();
        test_manifest_validation();
        test_trial_validation();
        test_paired_differences();
        test_summary_keeps_failures();
        test_summary_without_comparable_pairs();
        test_decision_and_review_draft();
    } catch (const std::exception& error) {
        std::cerr << "transfer_benchmark_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "transfer_benchmark_test passed\n";
    return 0;
}
