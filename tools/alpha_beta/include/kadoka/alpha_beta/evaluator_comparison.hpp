#pragma once

/* {
  "責務": "[評価器の比較の純粋ロジック（固定のノード数または固定の CPU 時間の上限で、評価器ごとの結果を集計する）を提供する]",
  "依存": "[標準ライブラリのみ（対局・探索・ファイルの入出力は呼ばない）]",
  "補足": "[指標と上限は呼び出し側が必ず指定する（既定値は持たない。仕様は doc/ai/NNUE_LIGHT_EVAL_V1.md の仕様不足 #244）]"
} */

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::alpha_beta {

/* {
  "責務": "[BudgetMetric: 固定予算の指標（ノード数、または CPU 時間の秒）]",
  "補足": "[どちらで比べるかは呼び出し側が ComparisonBudget に指定する。既定値は持たない]"
} */
enum class BudgetMetric : std::uint8_t {
    Nodes,
    CpuTime,
};

/* {
  "責務": "[ComparisonOutcome: 1局の結果（評価器の側から見た勝ち・引き分け・負け）]",
  "補足": "[集計の得点率は 勝ち 1、引き分け 0.5、負け 0 で数える]"
} */
enum class ComparisonOutcome : std::uint8_t {
    Win,
    Draw,
    Loss,
};

/* {
  "責務": "[ComparisonRecord: 1局（または1回の探索）の記録]",
  "フィールド": "[evaluator: 評価器の名前（空は不可）] [nodes: 使ったノード数] [cpu_seconds: 使った CPU 時間（秒。0 以上）] [outcome: 結果]",
  "補足": "[集計の入力。記録の取得方法（対局の実行など）は含まない]"
} */
struct ComparisonRecord {
    std::string evaluator;
    std::uint64_t nodes;
    double cpu_seconds;
    ComparisonOutcome outcome;
};

/* {
  "責務": "[ComparisonBudget: 比較に使う固定予算（指標と上限）を保持し、記録が予算内かを判定する]",
  "フィールド": "[metric_: 指標] [limit_: 上限（ノード数または秒。0 より大きく有限）]",
  "補足": "[既定のコンストラクタは持たない。指標と上限の両方を必ず渡す]"
} */
class ComparisonBudget final {
  public:
    /* {
  "責務": "[コンストラクタ: 指標と上限を保持する]",
  "処理": "[1: 上限が 0 より大きく有限か確かめる] [2: 指標と上限を保持する]",
  "引数": "[metric: 指標（必須）] [limit: 上限（ノード数または秒。0 より大きく有限）]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[上限が 0 以下、または有限でない場合は invalid_argument]"
} */
    ComparisonBudget(BudgetMetric metric, double limit);

    /* {
  "責務": "[metric: 指標を返す]",
  "引数": "[なし]",
  "戻り値": "[metric: 指標]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
    [[nodiscard]] BudgetMetric metric() const noexcept {
        return metric_;
    }

    /* {
  "責務": "[limit: 上限を返す]",
  "引数": "[なし]",
  "戻り値": "[limit: 上限（ノード数または秒）]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
    [[nodiscard]] double limit() const noexcept {
        return limit_;
    }

    /* {
  "責務": "[within: 記録が指標の上限以内かを判定する]",
  "処理": "[1: 指標がノード数なら、ノード数が上限以下かを見る] [2: 指標が CPU 時間なら、秒が上限以下かを見る]",
  "引数": "[record: 判定する記録]",
  "戻り値": "[ok: 上限以内なら true]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
    [[nodiscard]] bool within(const ComparisonRecord& record) const noexcept;

  private:
    BudgetMetric metric_;
    double limit_;
};

/* {
  "責務": "[EvaluatorSummary: 評価器ごとの集計結果（予算内の局だけを数える）]",
  "フィールド": "[evaluator: 評価器の名前] [games: 予算内の局数] [wins: 勝ち数] [draws: 引き分け数] [losses: 負け数] [over_budget: 予算を超えた記録の数] [score_rate: 得点率（(勝ち + 引き分け / 2) / 予算内の局数）。予算内の局が無ければ空]",
  "補足": "[得点率の信頼区間と有意の判定は含まない（仕様不足 #244）]"
} */
struct EvaluatorSummary {
    std::string evaluator;
    std::size_t games;
    std::size_t wins;
    std::size_t draws;
    std::size_t losses;
    std::size_t over_budget;
    std::optional<double> score_rate;
};

/* {
  "責務": "[summarize_by_budget: 記録を評価器ごとに、固定予算の内外で分けて集計する]",
  "処理": "[1: 記録の評価器名と CPU 時間を確かめる] [2: 評価器ごとに、予算内なら結果を数え、超えたら over_budget を増やす] [3: 得点率を求める] [4: 評価器の名前の順に並べる]",
  "引数": "[records: 記録の列（変更しない）] [budget: 固定予算（指標と上限）]",
  "戻り値": "[summaries: 評価器ごとの集計。評価器の名前の昇順]",
  "副作用": "[なし]",
  "エラー": "[評価器の名前が空、CPU 時間が負か有限でない場合は invalid_argument]"
} */
std::vector<EvaluatorSummary> summarize_by_budget(const std::vector<ComparisonRecord>& records,
                                                  const ComparisonBudget& budget);

} /* namespace kadoka::alpha_beta */
