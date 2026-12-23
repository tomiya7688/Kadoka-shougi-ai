#pragma once

#include <string>
#include <vector>

namespace kadoka::reevaluation {

/*
{
  "責務": "normalized_entropy: 確率分布のエントロピーを選択肢数の対数で割り、0から1へ正規化する",
  "処理": [
    "1: 要素数・有限性・非負・合計1（許容差1e-9）を検証する",
    "2: 0より大きい確率だけでH(p)=-sum(p ln p)を計算する",
    "3: H(p)をln(K)で割る（K は要素数）"
  ],
  "引数": ["probabilities: 各選択肢の確率。要素数は2以上"],
  "戻り値": "0から1の正規化エントロピー。一様分布で1、確定分布で0",
  "エラー": "要素数不足・非有限・負・合計不一致は std::invalid_argument"
}
*/
[[nodiscard]] double normalized_entropy(const std::vector<double>& probabilities);

/*
{
  "責務": "action_disagreement: 複数評価者の最善手の不一致度を、最多手の占有率の補数で返す",
  "処理": [
    "1: 空でないことを検証する",
    "2: 最も多い手の件数を数える",
    "3: 1 - 最多件数 / 件数 を返す"
  ],
  "引数": ["actions: 評価者ごとの最善手（任意の文字列）"],
  "戻り値": "0から1の不一致度。全員一致で0、全て異なる手で1 - 1/N",
  "エラー": "空の入力は std::invalid_argument"
}
*/
[[nodiscard]] double action_disagreement(const std::vector<std::string>& actions);

/*
{
  "責務": "value_disagreement: 複数評価値の散らばりを、標準偏差と基準幅の飽和式で0以上1未満へ写す",
  "処理": [
    "1: 空でないこと、値と基準幅が有限であり基準幅が正であることを検証する",
    "2: 母標準偏差を2パスで求める",
    "3: s / (s + scale) を返す"
  ],
  "引数": ["values: 評価者ごとの評価値。要素数は1以上", "scale: 基準幅（正の有限値）。標準偏差が基準幅と等しいとき0.5"],
  "戻り値": "0以上1未満の不一致度。要素数1なら0",
  "エラー": "空・非有限・基準幅が0以下や非有限は std::invalid_argument"
}
*/
[[nodiscard]] double value_disagreement(const std::vector<double>& values, double scale);

/*
{
  "責務": "margin_uncertainty: 最善と次点の差が小さいほど大きくなる不確実性を返す",
  "処理": [
    "1: gapが0以上の有限値、scaleが正の有限値であることを検証する",
    "2: scale / (gap + scale) を返す"
  ],
  "引数": ["gap: 最善と次点の差（0以上）", "scale: 差の基準幅（正）"],
  "戻り値": "(0, 1] の不確実性。gap=0 で1",
  "エラー": "範囲外・非有限は std::invalid_argument"
}
*/
[[nodiscard]] double margin_uncertainty(double gap, double scale);

/*
{
  "責務": "source_reliability_weight: 出典の不確実性が大きいほど小さくなる再評価の重みを返す",
  "処理": [
    "1: rating deviationが0以上、基準値が正の有限値であることを検証する",
    "2: reference / (reference + deviation) を返す"
  ],
  "引数": ["rating_deviation: 出典個体のRD（0以上）", "reference_deviation: 基準RD（正）"],
  "戻り値": "(0, 1] の重み。RD=0 で1",
  "エラー": "範囲外・非有限は std::invalid_argument"
}
*/
[[nodiscard]] double source_reliability_weight(double rating_deviation, double reference_deviation);

} // namespace kadoka::reevaluation
