#pragma once

#include <cstdint>
#include <functional>
#include <vector>

namespace kadoka::world_model {

/*
{
  "責務": { "kDefaultPlanningDepth": "先読みの深さ（model 呼び出しの段数）の既定値を定める" },
  "補足": [
    "既定値 5 は #498 の unroll 長 5（初期比較の値）に合わせた。先読みの深さ専用の実測値ではなく、#301 の実測後に見直す",
    "深さ d の計算量は候補数 k に対して O(k^d) 回の model 呼び出しになる"
  ]
}
*/
inline constexpr std::int32_t kDefaultPlanningDepth = 5;

/*
{
  "責務": { "TransitionResult": "世界モデルが 1 手ぶんの遷移から返す次の状態と即時報酬を保持する" },
  "フィールド": {
    "next_state": "遷移後の状態（latent の成分の並び）。有限値だけを含む",
    "reward": "この遷移で得る即時報酬。有限値である"
  },
  "補足": ["状態の次元の検査は Core 接続時の未実装（依存: Core）"]
}
*/
struct TransitionResult {
    std::vector<double> next_state;
    double reward{0.0};
};

/*
{
  "責務": { "TransitionFn": "状態と行動から次の状態と報酬を返す世界モデルの遷移の型を定める" },
  "引数": {
    "state": "遷移前の状態",
    "action": "候補集合に含まれる行動の識別子"
  },
  "戻り値": { "result": "次の状態と即時報酬" },
  "エラー": { "例外": "model 側が失敗した場合は例外を投げてよい。planning はそのまま伝播させる" },
  "補足": [
    "学習済みモデルの実装は未実装（依存: 学習基盤）。本型は純粋関数として与えられるモデルを受け取る",
    "同じ入力に対して同じ結果を返すことを前提にする"
  ]
}
*/
using TransitionFn = std::function<TransitionResult(const std::vector<double>& state, std::uint32_t action)>;

/*
{
  "責務": { "PlanningRequest": "モデル上の先読みに必要な根の状態・候補集合・深さを保持する" },
  "フィールド": {
    "root_state": "先読みを始める根の状態。全成分が有限値である",
    "candidates": "全手番で使う行動の候補集合。空であってはならない。並びは結果の並びに一致する",
    "depth": "先読みの深さ（model 呼び出しの段数）。0 以上。0 のときは model を呼ばず全候補の値を 0 にする"
  },
  "補足": ["全手番で同じ候補集合を使う。局面依存の合法手は Core 接続時の未実装（依存: Core）"]
}
*/
struct PlanningRequest {
    std::vector<double> root_state;
    std::vector<std::uint32_t> candidates;
    std::int32_t depth{kDefaultPlanningDepth};
};

/*
{
  "責務": { "ActionValue": "根の候補 1 手と、そのモデル上の期待値の組を保持する" },
  "フィールド": {
    "action": "候補集合に含まれる行動の識別子",
    "value": "モデル上の期待値。深さ分の即時報酬の和を、各段で候補の平均を取りながら求めた有限値"
  }
}
*/
struct ActionValue {
    std::uint32_t action{0};
    double value{0.0};
};

/*
{
  "責務": { "plan_lookahead": "世界モデル上で指定の深さまで先読みし、根の各候補の期待値を平均で返す" },
  "処理": [
    "入力を検査し、model が空、深さが負、候補が空、根の状態が非有限なら例外を投げる",
    "各根候補 a について、即時報酬 r(s, a) と次の状態での期待値 W(s', depth - 1) の和を求める",
    "W(s, k) は k = 0 のとき 0、k >= 1 のとき全候補の Q(s, b, k) の平均とする",
    "model の出力が非有限値なら例外を投げ、計算途中の和が非有限になっても例外を投げる",
    "候補の並び順に ActionValue を並べて返す"
  ],
  "引数": {
    "model": "状態と行動から次の状態と報酬を返す遷移関数",
    "request": "根の状態・候補集合・深さ"
  },
  "戻り値": { "values": "候補と同じ並びの ActionValue の配列。候補が 1 つでも同じ長さで返す" },
  "副作用": { "model": "model 自体の副作用に従う。本関数は状態を保持しない" },
  "エラー": {
    "std::invalid_argument": "model が空、depth が負、candidates が空、root_state に非有限値がある",
    "std::runtime_error": "model の返した報酬や次の状態に非有限値がある、または計算結果が非有限になった"
  },
  "補足": [
    "同じ model と request に対して同じ結果を返す（乱数を使わない）",
    "期待値は候補集合上の一様な平均であり、学習済みの policy は使わない（未実装。依存: 学習基盤）",
    "実際の遷移の学習と Core への接続は未実装（依存: 学習基盤 / Core）"
  ]
}
*/
[[nodiscard]] std::vector<ActionValue> plan_lookahead(const TransitionFn& model, const PlanningRequest& request);

} // namespace kadoka::world_model
