#pragma once

/* {
  "責務": {
    "RegretBenchmark": "局面の集合で、後悔による選択と期待値・最悪値による選択を同じ評価行列から比べる局面単位のベンチマークの入口を提供する（#374 benchmark の前段）"
  },
  "依存": [
    "kadoka_shogi_core",
    "kadoka_shogi_minimax_regret",
    "kadoka_shogi_minimax_regret_ext"
  ]
} */

#include "kadoka/minimax_regret/core_adapter.hpp"
#include "kadoka/minimax_regret/scenario_generator.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::minimax_regret {

/* {
  "責務": {
    "BenchmarkCase": "ベンチマークの1局面（名前と SFEN）を保持する"
  },
  "フィールド": {
    "name": "表示用の名前",
    "sfen": "根の局面（SFEN）"
  }
} */
struct BenchmarkCase {
    std::string name;
    std::string sfen;
};

/* {
  "責務": {
    "BenchmarkOptions": "ベンチマークの判定条件（もっともらしさの下限と破局の後悔の閾値）を保持する"
  },
  "フィールド": {
    "plausible_min_probability": "もっともらしさの絞り込みで残す確率の下限（0以上の有限値）。既定値 0.0 は初期値（#374、設計書の初期値の表）",
    "catastrophic_threshold": "破局とみなす後悔の下限（0以上の有限値）。既定値 1.0 は初期値（#374、設計書の初期値の表）"
  }
} */
struct BenchmarkOptions {
    double plausible_min_probability = 0.0; // 初期値（#374）
    double catastrophic_threshold = 1.0;    // 初期値（#374）
};

/* {
  "責務": {
    "BenchmarkCaseResult": "1局面の選択結果と指標（候補の数・計算量・選んだ手・予測の最大後悔・破局率）を保持する"
  },
  "フィールド": {
    "name": "局面の名前",
    "candidate_count": "候補手の数",
    "scenario_count": "もっともらしさの絞り込み後の場合の数",
    "evaluation_count": "評価器の呼び出し回数（計算量）",
    "complete": "全セルを評価したか",
    "minimax_move": "Minimax Regret の選択（USI、無ければ nullopt）",
    "expected_regret_move": "期待後悔の選択",
    "cvar_regret_move": "CVaR 後悔の選択",
    "expected_value_move": "期待値による選択（同条件の期待値 AI）",
    "worst_case_move": "最悪値による選択（同条件の最悪ケース AI）",
    "predicted_worst_regret": "Minimax の選択の最大後悔",
    "catastrophic_regret_rate": "Minimax の選択が閾値以上の後悔を持つ場合の割合"
  }
} */
struct BenchmarkCaseResult {
    std::string name;
    std::size_t candidate_count = 0;
    std::size_t scenario_count = 0;
    std::size_t evaluation_count = 0;
    bool complete = false;
    std::optional<std::string> minimax_move;
    std::optional<std::string> expected_regret_move;
    std::optional<std::string> cvar_regret_move;
    std::optional<std::string> expected_value_move;
    std::optional<std::string> worst_case_move;
    std::optional<double> predicted_worst_regret;
    std::optional<double> catastrophic_regret_rate;
};

/* {
  "責務": {
    "BenchmarkReport": "局面ごとの結果と全体の要約（手の多様性・平均の予測最大後悔・平均の破局率）を保持する"
  },
  "フィールド": {
    "cases": "局面ごとの結果",
    "distinct_minimax_moves": "Minimax の選択の種類数（候補手の多様性）",
    "mean_predicted_worst_regret": "選択が有る局面の予測最大後悔の平均（無ければ 0）",
    "mean_catastrophic_regret_rate": "選択が有る局面の破局率の平均（無ければ 0）"
  }
} */
struct BenchmarkReport {
    std::vector<BenchmarkCaseResult> cases;
    std::size_t distinct_minimax_moves = 0;
    double mean_predicted_worst_regret = 0.0;
    double mean_catastrophic_regret_rate = 0.0;
};

/* {
  "責務": {
    "run_regret_benchmark": "局面ごとに評価行列を作り、後悔の選択と期待値・最悪値の選択を比べて報告を作る"
  },
  "処理": [
    "局面の SFEN を読む",
    "場合の一覧を作る",
    "Core から評価行列を作る",
    "もっともらしさで絞る",
    "Pure 登録の方式と期待値・最悪値で選ぶ",
    "予測の最大後悔と破局率を求める",
    "局面ごとの結果を要約する"
  ],
  "引数": {
    "cases": "局面の一覧",
    "evaluators": "評価器の因子",
    "opponents": "相手方策の因子",
    "evaluate": "評価の差し替え口",
    "options": "判定条件"
  },
  "戻り値": {
    "report": "ベンチマークの報告"
  },
  "副作用": [
    "評価器の内部状態を変えてよい"
  ],
  "エラー": [
    "SFEN の不正・因子の不正は invalid_argument、評価値の非有限は invalid_argument"
  ],
  "補足": [
    "対局の強さ（レーティング）は本関数の対象外とし、ai_league の対局基盤へ後続する（#374 の後続）",
    "realized regret（対局後の実現後悔）は対局棋譜が必要なため本関数の対象外とする（#374 の後続）"
  ]
} */
BenchmarkReport run_regret_benchmark(const std::vector<BenchmarkCase>& cases,
                                     const std::vector<ScenarioFactor>& evaluators,
                                     const std::vector<OpponentFactor>& opponents, const PositionEvaluator& evaluate,
                                     const BenchmarkOptions& options);

} // namespace kadoka::minimax_regret
