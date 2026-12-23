#pragma once

/*
{
  "責務": {
    "optimizer": "評価式の進化: 集団を保ち、トーナメント選択・係数変異・構造変異・交叉で子を作り、hash で重複を除き、殿堂を残す（遺伝的計画法の基準実装）"
  },
  "補足": [
    "依存: [dsl.hpp] [mutation.hpp（変異と交叉）]"
  ]
}
*/

#include "kadoka/evaluation_program/dsl.hpp"
#include "kadoka/evaluation_program/mutation.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace kadoka::evaluation_program {

/*
{
  "責務": {
    "OptimizerConfig": "進化の条件（集団の大きさ・世代数・エリート数・選択の大きさ・殿堂の大きさ・種・式の上限）を保持する"
  },
  "フィールド": {
    "population_size": "集団の大きさ（2以上）",
    "generations": "世代数（0以上）",
    "elite_count": "次世代へそのまま残す数（1以上、集団より小さい）",
    "tournament_size": "トーナメントの人数（1以上）",
    "hall_of_fame_size": "殿堂に残す歴代の上位数（1以上）",
    "seed": "乱数の種",
    "limits": "式の検査の上限"
  },
  "補足": [
    "既定値は #319 仮の値。公式の実測後に設計書の仮の値の表で版を上げて決める"
  ]
}
*/
struct OptimizerConfig {
    int population_size = 8;
    int generations = 3;
    int elite_count = 2;
    int tournament_size = 2;
    int hall_of_fame_size = 4;
    std::uint64_t seed = 1;
    DslLimits limits{};
};

// 適応度の関数（式を受け取り、大きいほど良い値を返す）。
using FitnessFunction = std::function<double(const Node&)>;

/*
{
  "責務": {
    "Individual": "集団の1個体（式・hash・適応度・系譜・世代）を保持する"
  },
  "フィールド": {
    "program": "式",
    "hash": "式の hash",
    "fitness": "適応度",
    "provenance": "系譜（変異の種類と親）",
    "generation": "生まれた世代"
  }
}
*/
struct Individual {
    Node program{};
    std::string hash{};
    double fitness = 0.0;
    Provenance provenance{};
    int generation = 0;
};

/*
{
  "責務": {
    "GenerationSummary": "1世代の要約（最良・平均・評価数・キャッシュ命中・重複・検査で落ちた数）を保持する"
  },
  "フィールド": {
    "generation": "世代",
    "best_fitness": "最良の適応度",
    "mean_fitness": "平均の適応度",
    "best_hash": "最良の hash",
    "evaluated": "新しく評価した数",
    "cache_hits": "評価済みの式を再利用した数",
    "duplicates_skipped": "同じ hash で捨てた数",
    "invalid_rejected": "検査で落とした数"
  }
}
*/
struct GenerationSummary {
    int generation = 0;
    double best_fitness = 0.0;
    double mean_fitness = 0.0;
    std::string best_hash{};
    int evaluated = 0;
    int cache_hits = 0;
    int duplicates_skipped = 0;
    int invalid_rejected = 0;
};

/*
{
  "責務": {
    "SearchOutcome": "進化の結果（最後の集団・殿堂・世代ごとの要約）を保持する"
  },
  "フィールド": {
    "population": "最後の世代の集団",
    "hall_of_fame": "歴代の上位（適応度の順、hash は重複しない）",
    "generations": "世代ごとの要約"
  }
}
*/
struct SearchOutcome {
    std::vector<Individual> population{};
    std::vector<Individual> hall_of_fame{};
    std::vector<GenerationSummary> generations{};
};

/*
{
  "責務": {
    "run_search": "初期集団から世代を重ね、殿堂を残す進化を行う"
  },
  "処理": [
    "1: 設定を検査する",
    "2: ランダムな式で初期集団を作る",
    "3: 各世代で、エリートを残し、トーナメントで親を選び、子を作って検査・重複除去・評価する",
    "4: 殿堂を更新し要約を残す"
  ],
  "引数": {
    "config": "進化の条件",
    "fitness": "適応度の関数（同じ式には同じ値を返すこと）"
  },
  "戻り値": {
    "outcome": "進化の結果"
  },
  "副作用": {},
  "エラー": {
    "std::invalid_argument": "設定が不正なら"
  }
}
*/
[[nodiscard]] SearchOutcome run_search(const OptimizerConfig& config, const FitnessFunction& fitness);

/*
{
  "責務": {
    "tune_constants": "式の定数を係数変異の山登りで調整する（定数だけを変え、改善した変異だけを受け入れる）"
  },
  "処理": [
    "1: 元の式の適応度を求める",
    "2: 係数変異で候補を作る",
    "3: 検査を通り、適応度が厳密に上がった候補だけを採用する",
    "4: trials 回繰り返す"
  ],
  "引数": {
    "program": "元の式",
    "fitness": "適応度",
    "trials": "試す回数",
    "seed": "乱数の種",
    "limits": "式の検査の上限"
  },
  "戻り値": {
    "best": "調整後の式（改善が無ければ元の式）"
  },
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] Node tune_constants(const Node& program, const FitnessFunction& fitness, int trials, std::uint64_t seed,
                                  const DslLimits& limits);

/*
{
  "責務": {
    "tune_constants_random_search": "式の定数を一様乱数で繰り返し置き換えて調整する（定数だけを変え、改善した候補だけを受け入れる）"
  },
  "処理": [
    "1: 元の式の適応度を求める",
    "2: 定数の1つを一様乱数の値に置き換えた候補を作る",
    "3: 検査を通り、適応度が厳密に上がった候補だけを採用する",
    "4: trials 回繰り返す"
  ],
  "引数": {
    "program": "元の式",
    "fitness": "適応度",
    "trials": "試す回数",
    "seed": "乱数の種",
    "limits": "式の検査の上限"
  },
  "戻り値": {
    "best": "調整後の式（改善が無ければ元の式）"
  },
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] Node tune_constants_random_search(const Node& program, const FitnessFunction& fitness, int trials,
                                                std::uint64_t seed, const DslLimits& limits);

} // namespace kadoka::evaluation_program
