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
  "責務": "候補手の評価値の区間が首位と重なり、順位が不確かな候補だけを判定する（racing の判定、探索は行わない）",
  "処理": [
    "評価値と半幅の件数が一致し、件数が 1 以上で、値が有限かつ半幅が非負であることを検証する",
    "評価値が最大の候補（同値は先頭）を首位とし、その区間の下端 首位の評価値 − 半幅 を求める",
    "首位以外の候補は 評価値 + 半幅 が首位の下端以上なら不確かとする",
    "首位は、首位以外のいずれかの 評価値 + 半幅 が首位の下端以上なら不確かとする"
  ],
  "引数": {
    "scores": "候補手ごとの評価値（有限）",
    "radii": "候補手ごとの区間の半幅（有限かつ非負。不確かさの尺度は呼び出し側が決める）"
  },
  "戻り値": "候補手ごとの不確かさの判定（入力と同じ順序。true は追加の探索量を投入する候補）",
  "副作用": "なし。同じ入力から同じ結果を返す",
  "エラー": "件数の不一致、空、評価値の非有限、半幅の非有限または負の場合は std::invalid_argument",
  "補足": [
    "候補が 1 件だけの場合は比べる相手がないため、全て false を返す",
    "区間の端が接する場合（等号）は重なるとみなし、不確かとする",
    "探索の実行は含まない。判定結果を探索量へ変換するのは allocate_racing_budget である"
  ]
}
*/
[[nodiscard]] std::vector<bool> select_ambiguous_candidates(const std::vector<double>& scores,
                                                            const std::vector<double>& radii);

/*
{
  "責務": "順位が不確かな候補だけへ、半幅に比例して探索量を配分する（racing による探索量の集中）",
  "処理": [
    "select_ambiguous_candidates で不確かな候補を判定する",
    "不確かな候補の半幅を不確かさとして allocate_by_uncertainty で合計予算を配分する",
    "不確かでない候補へは 0 を割り当て、入力と同じ順序で返す"
  ],
  "引数": {
    "scores": "候補手ごとの評価値（有限）",
    "radii": "候補手ごとの区間の半幅（有限かつ非負）",
    "total_units": "全候補の合計予算（node数または ms）"
  },
  "戻り値": "候補手ごとの配分量（入力と同じ順序）。合計は total_units 以下",
  "副作用": "なし",
  "エラー": "select_ambiguous_candidates と同じ条件で std::invalid_argument",
  "補足": [
    "不確かな候補が無い場合、または不確かな候補の半幅が全て 0 の場合は全候補へ 0 を返す",
    "整数化の端数は配らないため、予算を使い切らないことがある（#284 の探索側で扱う）",
    "同じ入力で全候補へ均等に配る場合と比べ、探索量を受け取る候補数を減らせる（#284）"
  ]
}
*/
[[nodiscard]] std::vector<std::uint64_t>
allocate_racing_budget(const std::vector<double>& scores, const std::vector<double>& radii, std::uint64_t total_units);

/*
{
  "責務": "racing の追加探索を続けるかを、不確かな候補の有無と打ち切り回数の上限から判定する（探索は行わない）",
  "処理": [
    "max_rounds が 1 以上で、ambiguous が 1 件以上であることを検証する",
    "不確かな候補が 1 件も無ければ停止（false）を返す",
    "完了した回数 rounds_done が max_rounds 未満なら続行（true）、以上なら停止（false）を返す"
  ],
  "引数": {
    "ambiguous": "select_ambiguous_candidates の判定結果（true は不確かな候補）",
    "rounds_done": "これまでに完了した racing の回数",
    "max_rounds": "racing の打ち切り回数の上限（1 以上）"
  },
  "戻り値": "追加の探索を続けるなら true、停止するなら false",
  "副作用": "なし",
  "エラー": "max_rounds が 0、ambiguous が空の場合は std::invalid_argument",
  "補足": [
    "既定の上限は kDefaultMaxRacingRounds（仮の値、#284）",
    "予算の繰越しと失敗候補の扱いは未定（#284 の探索側で決める）"
  ]
}
*/
[[nodiscard]] bool should_continue_racing(const std::vector<bool>& ambiguous, std::uint32_t rounds_done,
                                          std::uint32_t max_rounds);

/*
{
  "責務": "racing の打ち切り回数の既定値を保持する",
  "補足": [
    "仮の値（#284）。根拠と退けた案は doc/ai/UNCERTAINTY_SEARCH_BUDGET_V1.md の「打ち切り規則」を参照"
  ]
}
*/
inline constexpr std::uint32_t kDefaultMaxRacingRounds = 8; // 仮の値（#284）

} // namespace kadoka::uncertainty_search
