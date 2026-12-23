#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace kadoka::test_time {

/*
{
  "責務": "局面の難しさを決める指標の未加工値を保持する（NN学習本体は含まない）",
  "処理": [
    "各指標は未提供のとき std::nullopt のままにする",
    "正規化は estimate_difficulty で行う"
  ],
  "フィールド": {
    "candidate_gap_cp": "最善候補と次点候補の評価値差（centipawn、0以上）。大きいほど易しい",
    "policy_entropy": "正規化済みpolicy entropy（0から1）。大きいほど難しい",
    "engine_disagreement": "正規化済みengine disagreement（0から1）。大きいほど難しい"
  },
  "補足": [
    "値の意味は confidence/confidence_scorer.hpp の ConfidenceInputs と揃える",
    "#242 の learned orchestrator（NN）が未実装のため、この指標から直接 difficulty を決める"
  ]
}
*/
struct DifficultyIndicators {
    std::optional<double> candidate_gap_cp;
    std::optional<double> policy_entropy;
    std::optional<double> engine_disagreement;
};

/*
{
  "責務": "探索量の配分規則（重みの範囲、単位あたりの上限と下限）を保持する",
  "処理": [
    "難しさ 0 の局面は easy_weight、難しさ 1 の局面は hard_weight の重みを得る",
    "各局面の配分量は min_units 以上 max_units 以下に収める"
  ],
  "フィールド": {
    "min_units": "1局面が受け取る最小量（node数または ms）。既定は 100000 nodes（参照 1,000,000 の 1/10）",
    "max_units": "1局面が受け取る最大量。既定は 2000000 nodes（参照 1,000,000 の 2 倍）",
    "easy_weight": "難しさ 0 の局面の重み。既定 0.5",
    "hard_weight": "難しさ 1 の局面の重み。既定 1.5（easy の 3 倍）"
  },
  "補足": [
    "既定値は confidence scorer の nodes 基準 1,000,000 に合わせた決定値（#242 で学習器導入後に再決定する）",
    "時間で配分する場合は単位を ms とし、min_units と max_units を ms で指定する"
  ]
}
*/
struct BudgetPolicy {
    std::uint64_t min_units = 100'000;
    std::uint64_t max_units = 2'000'000;
    double easy_weight = 0.5;
    double hard_weight = 1.5;
};

/*
{
  "責務": "局面ごとの配分結果を入力順に保持する",
  "処理": ["units[i] が入力 difficulties[i] の局面へ割り当てた量を表す"],
  "フィールド": {
    "units": "局面ごとの配分量（入力と同じ順序）",
    "allocated_total": "配分量の合計。total_units 以下"
  },
  "補足": ["全局面の上限合計が total_units に届かない場合、allocated_total は total_units より小さくなる"]
}
*/
struct BudgetAllocation {
    std::vector<std::uint64_t> units;
    std::uint64_t allocated_total = 0;
};

/*
{
  "責務": "利用可能な指標から局面の難しさを 0 から 1 で推定する",
  "処理": [
    "指標の有限性と範囲を検証する",
    "candidate_gap_cp は 100 / (gap + 100) を難しさへ変換する（gap が大きいほど易しい）",
    "policy_entropy と engine_disagreement はそのまま難しさとして使う",
    "提供された難しさ要素の単純平均を返す",
    "要素が1つもなければ中立値 0.5 を返す"
  ],
  "引数": { "indicators": "難しさの未加工指標" },
  "戻り値": "0 から 1 の難しさ（1 が最も難しい）",
  "副作用": "なし",
  "エラー": "非有限値、負の gap、範囲外の正規化値は std::invalid_argument",
  "補足": ["100 cp は confidence scorer の candidate_gap の基準値と同じ"]
}
*/
[[nodiscard]] double estimate_difficulty(const DifficultyIndicators& indicators);

/*
{
  "責務": "難しさから探索量の重みを線形に求める",
  "処理": [
    "difficulty を 0 から 1 の範囲へ検証する",
    "easy_weight + (hard_weight - easy_weight) * difficulty を返す"
  ],
  "引数": {
    "difficulty": "0 から 1 の局面の難しさ",
    "policy": "重みの範囲を持つ配分規則"
  },
  "戻り値": "正の重み",
  "副作用": "なし",
  "エラー": "難しさの範囲外や非有限値、重みが正でない場合は std::invalid_argument"
}
*/
[[nodiscard]] double difficulty_weight(double difficulty, const BudgetPolicy& policy);

/*
{
  "責務": "合計予算を局面ごとの重みに比例して配分し、下限と上限の範囲に収める",
  "処理": [
    "方針と入力を検証し、下限の合計が予算を超えれば拒否する",
    "重みに比例した配分を求め、下限を下回る局面は下限へ、上限を上回る局面は上限へ固定する",
    "固定した分を除いた残りを未固定の局面へ重みに比例して再配分する。違反がなくなるまで繰り返す",
    "整数化で生じた端数は小数部の大きい順（同順位は入力順）に 1 単位ずつ配り、上限を超えない局面へだけ配る"
  ],
  "引数": {
    "difficulties": "局面ごとの難しさ（0 から 1）",
    "total_units": "全局面の合計予算（node数または ms）",
    "policy": "配分規則"
  },
  "戻り値": "入力順の配分量と合計",
  "副作用": "なし。同じ入力から同じ結果を返す",
  "エラー": "局面が空、方針が不正、難しさが範囲外、または下限の合計が total_units を超える場合は std::invalid_argument",
  "補足": [
    "上限の合計が total_units に届かない場合は予算を使い切らない",
    "浮動小数の誤差は整数化の段階で吸収する"
  ]
}
*/
[[nodiscard]] BudgetAllocation allocate_budget(const std::vector<double>& difficulties, std::uint64_t total_units,
                                               const BudgetPolicy& policy = {});

} // namespace kadoka::test_time
