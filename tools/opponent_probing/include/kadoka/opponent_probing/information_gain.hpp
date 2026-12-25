#pragma once

#include <cstddef>
#include <vector>

namespace kadoka::opponent_probing {

/*
{
  "責務": { "ReactionModel": "相手の型の事前分布と、探り手に対する相手の反応の尤度を保持する離散モデル" },
  "フィールド": {
    "prior": "相手の型の事前確率 P(type)。各値は [0,1] の有限値で、総和が 1（許容誤差内）",
    "likelihood": "尤度 P(reaction | type) を likelihood[reaction][type] で保持する。各 type の列の総和は 1（許容誤差内）"
  },
  "補足": [
    "相手モデルの推定は本モジュールの範囲外（未実装。依存: 相手モデル、#286）。型と反応の確率は呼び出し側が与える",
    "型の数 K は prior の要素数、反応の数 R は likelihood の行数"
  ]
}
*/
struct ReactionModel {
    std::vector<double> prior;
    std::vector<std::vector<double>> likelihood;
};

/*
{
  "責務": { "validate_reaction_model": "離散の反応モデルが使える形かを確かめる" },
  "処理": [
    "prior が 1 つ以上あり、各値が [0,1] の有限値で、総和が 1 に許容誤差内で等しいかを確かめる",
    "likelihood が 1 行以上あり、各行の長さが prior と等しく、各値が [0,1] の有限値かを確かめる",
    "各 type の列について、反応方向の総和が 1 に許容誤差内で等しいかを確かめる"
  ],
  "引数": { "model": "検査する反応モデル" },
  "戻り値": {},
  "副作用": { "状態": "なし" },
  "エラー": { "std::invalid_argument": "上記のいずれかの条件を満たさない" },
  "補足": [
    "確率の総和の許容誤差は 1e-9 とする（Issue #286。浮動小数の丸めを許すための値で、性能の仕様ではない）",
    "NaN と無限大は範囲外として拒否する"
  ]
}
*/
void validate_reaction_model(const ReactionModel& model);

/*
{
  "責務": { "information_value": "探り手の反応から相手の型についての不確かさが減る度合いを [0,1] に正規化して返す" },
  "処理": [
    "validate_reaction_model で入力を検査する",
    "型が 1 つだけなら不確かさが無いため 0 を返す",
    "事前分布のエントロピー H(prior) を求める",
    "反応ごとの周辺確率 P(r) と事後分布を求め、事後エントロピーの期待値 sum_r P(r) H(post_r) を求める（P(r) が 0 の反応は除く）",
    "情報量 H(prior) - 期待値 を求め、0 未満は 0、ln(K) を超える場合は ln(K) に丸める",
    "ln(K) で割って [0,1] に正規化して返す（K は型の数）"
  ],
  "引数": { "model": "相手の型の事前分布と反応の尤度" },
  "戻り値": { "value": "情報価値（相互情報量を ln(K) で割った値）。[0,1] の範囲に入る" },
  "副作用": { "状態": "なし。入力は変更しない" },
  "エラー": { "std::invalid_argument": "反応モデルが validate_reaction_model の条件を満たさない" },
  "補足": [
    "単位は nat（自然対数）。正規化で単位は消えるため、底の選択は結果に影響しない",
    "同じ入力なら必ず同じ結果を返す（乱数を使わない）",
    "本関数は ProbeCandidate::information の算出の一部であり、強さや相手モデルの推定は含まない（依存: 相手モデル / 対局評価、#286）"
  ]
}
*/
[[nodiscard]] double information_value(const ReactionModel& model);

} // namespace kadoka::opponent_probing
