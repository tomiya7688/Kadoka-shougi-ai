#pragma once

/* {"責務": "MCTS の統計（訪問回数 N と価値の合計 W）を、証明数・反証数の更新とは別の処理として backup する。根側視点の価値を節点の手番の視点へ反転して加算する", "依存": ["kadoka/proof_number/proof_number.hpp"], "補足": ["Issue #436: 証明数更新と統計 backup を別処理にする。本ヘッダは ProofNumbers を受け取らないため、統計の更新で証明状態が変わらない", "価値は根側視点の実数で、範囲は [-1, 1]（根側勝ちが 1、根側負けが -1）。引分の値は呼び出し側が決める（既定値は置かない）"]} */

#include "kadoka/proof_number/proof_number.hpp"

#include <cstdint>
#include <optional>
#include <span>

namespace kadoka::proof_number {

/* {"責務": "VisitStats: 1節点の統計量。訪問回数 N と、節点の手番の視点での価値の合計 W を保持する", "フィールド": {"visits": "backup された回数（N）", "value_sum": "節点の手番の視点での価値の合計（W）"}, "補足": ["Q = W / N は mean_value で求める。N=0 の時は値が無いことを optional で表す", "証明数・反証数とは型も更新関数も別にする"]} */
struct VisitStats {
    std::uint64_t visits = 0;
    double value_sum = 0.0;
};

/* {"責務": "mean_value: 統計量から平均価値 Q を求める", "処理": ["1: 訪問回数が 0 なら値が無いことを返す（推定値 0 を既定値として作らない）", "2: 訪問回数が 1 以上なら W / N を返す"], "引数": {"stats": "統計量"}, "戻り値": {"mean": "平均価値。未訪問なら空"}, "副作用": "なし", "エラー": "なし", "補足": ["未訪問の節点を推定値 0 と混同しないため、空を返す（Issue #436 の未確定値を無校正で混ぜない方針）"]} */
std::optional<double> mean_value(const VisitStats& stats);

/* {"責務": "value_for_side: 根側視点の価値を、節点の手番の視点の価値へ変換する。根側の手番の節点は同じ符号、相手側の手番の節点は符号を反転する", "処理": ["1: 根側視点の価値が有限で [-1, 1] の範囲にあるか確認する", "2: 節点が根側の手番（OR）なら価値をそのまま返す", "3: 相手側の手番（AND）なら符号を反転して返す"], "引数": {"root_value": "根側視点の価値（[-1, 1]）", "type": "節点の手番（Or は根側の手番、And は相手側の手番）"}, "戻り値": {"value": "節点の手番の視点の価値"}, "副作用": "なし", "エラー": {"std::invalid_argument": "価値が有限でない、または [-1, 1] の範囲外の場合"}} */
double value_for_side(double root_value, NodeType type);

/* {"責務": "backup: 1節点の統計へ、節点の手番の視点の価値を1回分加える。証明数・反証数は変更しない", "処理": ["1: 価値が有限で [-1, 1] の範囲にあるか確認する", "2: 訪問回数を1増やし、価値の合計へ加える"], "引数": {"stats": "更新する統計量", "value": "節点の手番の視点の価値（[-1, 1]）"}, "戻り値": {}, "副作用": "stats の訪問回数と価値の合計を変更する", "エラー": {"std::invalid_argument": "価値が有限でない、または [-1, 1] の範囲外の場合（統計は変更しない）"}} */
void backup(VisitStats& stats, double value);

/* {"責務": "backup_path: 選択経路の各節点へ、根側視点の価値を各節点の手番の視点に直して backup する。経路の先頭が根", "処理": ["1: 経路の長さと手番の列の長さが一致するか確認する", "2: 根側視点の価値が有効か確認する", "3: 経路の各節点について value_for_side で視点を直し、backup する"], "引数": {"path": "経路上の統計量（先頭が根）", "types": "経路上の各節点の手番（path と同じ長さ）", "root_value": "根側視点の価値（[-1, 1]）"}, "戻り値": {}, "副作用": "path の各統計量を変更する", "エラー": {"std::invalid_argument": "長さが一致しない、または価値が不正な場合（統計は変更しない）"}, "補足": ["証明数の backup（proof_number::update）とは別に呼ぶ。両者は同じ経路を使っても互いの値を読まない"]} */
void backup_path(std::span<VisitStats> path, std::span<const NodeType> types, double root_value);

} // namespace kadoka::proof_number
