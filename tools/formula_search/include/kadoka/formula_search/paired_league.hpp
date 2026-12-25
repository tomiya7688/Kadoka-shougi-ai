#pragma once

/* {
  "責務": "paired対局の集計（平均差・標準誤差・信頼区間）と、生成・選抜・最終評価のholdout分離の純粋関数を提供する",
  "依存": "標準ライブラリのみに依存する。対局の実行・エンジン接続は含まない（#433 の接続項目は仕様不足として未実装）",
  "補足": [
    "pair_score は同じ初期局面・seedで先後を入れ替えた2局の、候補側の得点合計（0.0〜2.0）",
    "信頼区間の z は呼び出し側が指定する。既定の信頼水準は本モジュールでは決めない",
    "holdout は最終評価専用であり、選抜に使ったIDを除外する規則だけを与える。反復チューニングへの流用は禁止（運用規則）"
  ]
} */

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::formula_search {

/* {
  "責務": "pair_score の許容上限（先後2局の合計得点の最大値）",
  "フィールド": {"kMaxPairScore": "2.0"}
} */
inline constexpr double kMaxPairScore = 2.0;

/* {
  "責務": "paired対局の集計結果。候補側の1組あたり平均得点（0.0〜1.0）の差分統計",
  "フィールド": {
    "pairs": "集計に使った組数",
    "mean": "1組あたりの平均得点（候補側、0.5が五分）",
    "standard_error": "平均の標準誤差（標本標準偏差 / sqrt(組数)）",
    "ci_low": "信頼区間の下限（mean - z * standard_error）",
    "ci_high": "信頼区間の上限（mean + z * standard_error）"
  }
} */
struct PairedSummary {
    std::size_t pairs = 0;
    double mean = 0.0;
    double standard_error = 0.0;
    double ci_low = 0.0;
    double ci_high = 0.0;
};

/* {
  "責務": "paired対局の得点列を集計し、正規近似の信頼区間を求める",
  "処理": [
    "各組の得点が有限で 0.0〜kMaxPairScore の範囲にあるか検証する",
    "組数が2未満なら標準誤差を定義できないので nullopt を返す",
    "1組あたりの得点（合計 / 2）の平均と不偏標本分散から標準誤差を求め、z で信頼区間を作る"
  ],
  "引数": {
    "pair_scores": "各組の候補側の得点合計（0.0〜2.0）",
    "z": "信頼区間の臨界値（正の有限値。例の95%には呼び出し側が 1.96 を渡す）"
  },
  "戻り値": "集計結果。組数が2未満なら nullopt",
  "副作用": {},
  "エラー": {"std::invalid_argument": "得点が範囲外・非有限、または z が正の有限値でないとき"}
} */
std::optional<PairedSummary> summarize_paired(std::span<const double> pair_scores, double z);

/* {
  "責務": "生成・選抜・最終評価に使うIDの三分割を表す（IDは相手・seed・局面などの文字列）",
  "フィールド": {
    "generation": "探索式の生成・変異に使うID",
    "selection": "候補の選抜に使うID",
    "holdout": "最終評価専用のID"
  }
} */
struct HoldoutSplit {
    std::vector<std::string> generation;
    std::vector<std::string> selection;
    std::vector<std::string> holdout;
};

/* {
  "責務": "三分割が条件を満たすか検証する",
  "処理": [
    "三つの集合がすべて空でないことを確かめる",
    "各集合の中に重複がないことを確かめる",
    "三つの集合どうしが互いに素であることを確かめる"
  ],
  "引数": {"split": "検証する三分割"},
  "戻り値": "条件を満たせば true",
  "副作用": {},
  "エラー": {}
} */
bool is_valid_holdout_split(const HoldoutSplit& split);

/* {
  "責務": "最終評価に使えるholdoutのIDを、選抜に使ったIDを除いて返す",
  "処理": ["holdout の各IDのうち、used_for_selection に含まれないものを元の順序で返す"],
  "引数": {
    "holdout": "最終評価専用のID",
    "used_for_selection": "選抜・生成で使用済みのID"
  },
  "戻り値": "最終評価に使ってよいID（元の順序を保つ）",
  "副作用": {},
  "エラー": {}
} */
std::vector<std::string> final_evaluation_ids(std::span<const std::string> holdout,
                                              std::span<const std::string> used_for_selection);

} // namespace kadoka::formula_search
