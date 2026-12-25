#pragma once

#include <cstdint>
#include <vector>

namespace kadoka::uncertainty_search {

/*
{
  "責務": "候補手ごとの不確かさに比例して、反事実評価の探索量（node数または ms）を配分する",
  "処理": [
    "不確かさの件数が 1 以上で、各値が有限かつ非負であることを検証する",
    "不確かさの合計が 0 なら全候補へ 0 を配分する",
    "各候補へ 合計予算 × 不確かさ ÷ 不確かさの合計 を床関数で整数化し、残りの予算を超えないよう上限で抑える"
  ],
  "引数": {
    "uncertainties": "候補手ごとの不確かさ（入力と同じ順序、有限かつ非負）",
    "total_units": "全候補の合計予算（node数または ms）"
  },
  "戻り値": "候補手ごとの配分量（入力と同じ順序）。合計は total_units 以下",
  "副作用": "なし。同じ入力から同じ結果を返す",
  "エラー": "候補が空、不確かさが非有限または負、不確かさの合計が有限でない場合は std::invalid_argument",
  "補足": [
    "整数化の床関数で生じた端数は配らず、予算を使い切らないことがある（#284 の探索側で扱う）",
    "探索の実行と Core への接続は未実装（依存: Core / 探索、#284）"
  ]
}
*/
[[nodiscard]] std::vector<std::uint64_t> allocate_by_uncertainty(const std::vector<double>& uncertainties,
                                                                 std::uint64_t total_units);

/*
{
  "責務": "提案された配分が非負で有限かつ合計予算以下かを検査する",
  "処理": [
    "各配分量が有限かつ 0 以上かを調べる",
    "配分量の合計が有限かつ total_units 以下かを調べる",
    "違反があれば拒否し、問題がなければ何も返さない"
  ],
  "引数": {
    "allocation": "候補手ごとの提案配分量（非負で有限であるべき値）",
    "total_units": "全候補の合計予算（node数または ms）"
  },
  "戻り値": "なし（問題があれば例外を送出する）",
  "副作用": "なし",
  "エラー": "非有限値、負の配分量、合計が予算を超える場合は std::invalid_argument",
  "補足": [
    "allocate_by_uncertainty の結果は整数値のため、そのまま検査しても合格する",
    "合計は 2^53 以下の予算で誤差なく比較できる（#284 の探索側で大きな予算を扱う時に見直す）"
  ]
}
*/
void validate_allocation(const std::vector<double>& allocation, double total_units);

/*
{
  "責務": "候補手の信頼区間（平均 ± 半幅）から、最良候補に追い越される可能性が残る候補を選ぶ（racing の淘汰規則）",
  "処理": [
    "平均と半幅の件数が一致し 1 以上で、平均が有限、半幅が有限かつ非負であることを検証する",
    "各候補の下限 平均 − 半幅 の最大値を最良候補の下限とする",
    "上限 平均 + 半幅 が最良候補の下限以上の候補だけを追加探索の対象とする（同点は対象に残す）"
  ],
  "引数": {
    "means": "候補手ごとの評価値の平均（入力と同じ順序、有限）",
    "radii": "候補手ごとの信頼区間の半幅（入力と同じ順序、有限かつ非負）"
  },
  "戻り値": "候補手ごとの対象フラグ（入力順）。最良候補は必ず true",
  "副作用": "なし。同じ入力から同じ結果を返す",
  "エラー": "候補が空、件数不一致、平均や半幅が非有限、半幅が負、下限や上限の計算が非有限の場合は std::invalid_argument",
  "補足": [
    "探索量の配分（allocate_by_uncertainty）へ渡す不確かさの作り方と、反復の回数は未決定（仕様不足、#284 の探索側で決める）",
    "信頼区間の半幅を作る信頼度スコアラーへの接続は未実装（依存: confidence scorer、#284）"
  ]
}
*/
[[nodiscard]] std::vector<bool> contested_candidates(const std::vector<double>& means,
                                                     const std::vector<double>& radii);

} // namespace kadoka::uncertainty_search
