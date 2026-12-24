#ifndef KADOKA_TRAINING_MODEL_SOUP_HPP
#define KADOKA_TRAINING_MODEL_SOUP_HPP

#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::training {

/*
{
  "責務": {
    "SoupCandidate": "統合の材料になる1つのcheckpointの重みと出所を保持する"
  },
  "フィールド": {
    "id": "checkpointを識別するID。空と重複は不可",
    "config_hash": "学習設定の識別子。全候補で一致している必要がある",
    "provenance": "seed・data mix・opponent mixなどの出所の記述。統合の判断には使わない",
    "hall_of_fame": "Hall of Fameの個体なら真。真の候補は平均に入れず、結果へ別に残す",
    "weights": "重み。有限値のみ。全候補で要素数が一致している必要がある"
  }
}
*/
struct SoupCandidate {
    std::string id;
    std::string config_hash;
    std::string provenance;
    bool hall_of_fame = false;
    std::vector<double> weights;
};

/*
{
  "責務": {
    "SoupResult": "重みの統合結果と、統合に使わなかった個体の記録を保持する"
  },
  "フィールド": {
    "weights": "統合後の重み",
    "ingredient_ids": "統合に使った候補のIDをID順に並べたもの",
    "preserved_hall_of_fame_ids": "統合から除外してそのまま残すHall of Fame個体のIDをID順に並べたもの",
    "distance_to_soup": "各統合元の重みと統合後の重みとのL2距離。ingredient_idsと同じ順序",
    "soup_score": "greedy_soupの最終評価値。uniform_soupでは空",
    "evaluation_count": "評価関数を呼んだ回数。uniform_soupでは0"
  },
  "補足": [
    "distance_to_soupは、平均で個性が消えていないかを見る診断値である",
    "strategic diversity や calibration の評価は評価関数の側で行う。本構造体は判定を含まない"
  ]
}
*/
struct SoupResult {
    std::vector<double> weights;
    std::vector<std::string> ingredient_ids;
    std::vector<std::string> preserved_hall_of_fame_ids;
    std::vector<double> distance_to_soup;
    std::optional<double> soup_score;
    std::size_t evaluation_count = 0;
};

/*
{
  "責務": {
    "uniform_soup": "通常候補（Hall of Fame以外）の重みを等しい重みで平均する"
  },
  "処理": [
    "候補を検証し、Hall of Fame個体を平均の対象から外して結果へ残す",
    "残りの候補をID順に並べ、要素ごとに算術平均を取る",
    "各統合元と統合後の重みとのL2距離を求める"
  ],
  "引数": {
    "candidates": "統合候補。空は不可。通常候補は1件以上必要"
  },
  "戻り値": {
    "result": "統合後の重みと統合の記録。soup_scoreは空、evaluation_countは0"
  },
  "エラー": {
    "invalid_argument": "候補が空、IDが空または重複、設定の識別子が空または不一致、要素数が不一致、値が有限でない、通常候補が0件"
  },
  "補足": [
    "入力の順序に依らず同じ結果になる（ID順に平均する）"
  ]
}
*/
SoupResult uniform_soup(std::span<const SoupCandidate> candidates);

/*
{
  "責務": {
    "greedy_soup": "評価値の高い順に候補を1つずつ加え、評価値が上がる時だけ平均に残す"
  },
  "処理": [
    "候補を検証し、Hall of Fame個体を平均の対象から外して結果へ残す",
    "通常候補を1件ずつ評価し、評価値の高い順（同点はID順）に並べる",
    "最良の候補を初期の統合集合にする",
    "次の候補を加えた平均を評価し、評価値が現在の統合より大きい時だけ統合集合へ残す",
    "最終的な統合集合の平均と評価値を結果にする"
  ],
  "引数": {
    "candidates": "統合候補。空は不可。通常候補は1件以上必要",
    "evaluate": "重みを受け取り、大きいほど良い有限の評価値を返す関数（検証データ上の評価などを呼び出し側が与える）"
  },
  "戻り値": {
    "result": "統合後の重み、採用した候補、最終評価値、評価回数"
  },
  "エラー": {
    "invalid_argument": "uniform_soupと同じ入力の不備",
    "runtime_error": "評価関数が有限でない値を返した場合"
  },
  "補足": [
    "同点の候補は統合集合に加えない。平均で個性を減らす方向の変更を、評価上の利益がない限り行わないため",
    "評価関数の中身（calibration・league strength・diversity）は呼び出し側の責務である"
  ]
}
*/
SoupResult greedy_soup(std::span<const SoupCandidate> candidates,
                       const std::function<double(std::span<const double>)>& evaluate);

/*
{
  "責務": {
    "DiversityLossVerdict": "統合前後の正規化エントロピーから求めた多様性の低下量と、その採否を保持する"
  },
  "フィールド": {
    "drop": "統合前の正規化エントロピーから統合後を引いた値。負なら多様性は増えている",
    "accepted": "drop が許容値以下なら真"
  },
  "補足": [
    "正規化エントロピーは league_diversity_metrics の結果から取る。本構造体はその値の比較だけを行う"
  ]
}
*/
struct DiversityLossVerdict {
    double drop = 0.0;
    bool accepted = false;
};

/*
{
  "責務": {
    "judge_diversity_loss": "統合前後の正規化エントロピーを比べ、多様性の低下が許容値以内かを判定する純粋関数"
  },
  "処理": [
    "入力の2つの正規化エントロピーが0以上1以下の有限値か検査する",
    "許容値が0以上1以下の有限値か検査する",
    "統合前から統合後を引いた低下量を求める",
    "低下量が許容値以下なら採用、超えたら不採用とする"
  ],
  "引数": {
    "before_normalized_entropy": "統合前の集団の正規化エントロピー（0以上1以下）",
    "after_normalized_entropy": "統合後の集団の正規化エントロピー（0以上1以下）",
    "max_allowed_drop": "許容する低下量（0以上1以下）。既定値は定めず、呼び出し側が与える（仕様不足のため、値は #251 で別途決める）"
  },
  "戻り値": {
    "verdict": "低下量と採否"
  },
  "エラー": {
    "invalid_argument": "いずれかの値が有限でない、または0未満・1超の場合"
  },
  "副作用": "なし"
}
*/
DiversityLossVerdict judge_diversity_loss(double before_normalized_entropy, double after_normalized_entropy,
                                          double max_allowed_drop);

} /* namespace kadoka::training */

#endif /* KADOKA_TRAINING_MODEL_SOUP_HPP */
