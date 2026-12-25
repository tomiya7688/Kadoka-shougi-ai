#pragma once

/* {
  "責務": "強さ・速度・多様性・安定性などの複数の指標を同時に見て、どの候補も他に劣らないパレート最適な候補の集合を選ぶ純粋部分を提供する",
  "処理": "指標の向きの検査、支配関係の判定、支配されない候補の抽出を行う",
  "依存": "標準ライブラリのみ",
  "補足": "指標の実測・対局評価・Core への接続は未実装（依存: 対局評価 / Core）。本ヘッダーは純粋な計算だけを扱う"
} */

#include <cstddef>
#include <span>
#include <vector>

namespace kadoka::pareto_selection {

/* {
  "責務": "Direction: 指標の向き（最大化・最小化）を表す",
  "処理": "Maximize は値が大きいほど良く、Minimize は値が小さいほど良いことを示す",
  "フィールド": "Maximize: 値が大きいほど良い指標 / Minimize: 値が小さいほど良い指標",
  "副作用": "なし",
  "補足": "比較の前に Minimize の指標は符号を反転し、全指標を最大化へそろえる"
} */
enum class Direction { Maximize, Minimize };

/* {
  "責務": "dominates: 候補 a が候補 b を支配するかを判定する",
  "処理": "1: 指標数と値の有限性を検査する 2: 各指標を最大化へそろえて比べる 3: 全指標で a が b 以上かつ1つ以上で a が b より大きければ true を返す",
  "引数": "a: 候補 a の指標値 / b: 候補 b の指標値 / directions: 指標ごとの向き",
  "戻り値": "a が b を支配すれば true。同じ値の候補どうしは支配し合わない",
  "副作用": "なし",
  "エラー": "directions が空、指標数が directions と一致しない、非有限値を含む場合は invalid_argument",
  "補足": "計算量は指標数 m に対して O(m)"
} */
[[nodiscard]] bool dominates(std::span<const double> a, std::span<const double> b,
                             std::span<const Direction> directions);

/* {
  "責務": "pareto_front: 他のどの候補にも支配されない候補の添字を、入力順を保って返す",
  "処理": "1: 全候補の指標数と値を検査する 2: 各候補について、それを支配する候補が無ければ残す 3: 残した添字を入力順で返す",
  "引数": "candidates: 候補ごとの指標値の列（各候補の指標数は directions と一致すること）/ directions: 指標ごとの向き",
  "戻り値": "パレート前線に属する候補の添字の列（入力順）。候補が無ければ空",
  "副作用": "なし",
  "エラー": "directions が空、いずれかの候補の指標数が一致しない、非有限値を含む場合は invalid_argument",
  "補足": "同じ値の候補は互いに支配しないため、両方が前線に残る。計算量は候補数 n に対して O(n^2 m)"
} */
[[nodiscard]] std::vector<std::size_t> pareto_front(std::span<const std::vector<double>> candidates,
                                                    std::span<const Direction> directions);

} // namespace kadoka::pareto_selection
