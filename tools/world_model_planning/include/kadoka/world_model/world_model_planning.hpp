#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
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
  "責務": { "TransitionResult": "世界モデルが 1 手ぶんの遷移から返す次の状態・即時報酬・終局の有無を保持する" },
  "フィールド": {
    "next_state": "遷移後の状態（latent の成分の並び）。有限値だけを含む",
    "reward": "この遷移で得る即時報酬。有限値である",
    "terminal": "true なら遷移後が終局であり、その先の期待値は 0 とする（既定 false）"
  },
  "補足": ["状態の次元の検査は Core 接続時の未実装（依存: Core）。終局の判定は model が返す値に従い、盤面からの判定は未実装（依存: #217）"]
}
*/
struct TransitionResult {
    std::vector<double> next_state;
    double reward{0.0};
    bool terminal{false};
};

/*
{
  "責務": { "TransitionFn": "状態と行動から次の状態と報酬を返す世界モデルの遷移の型を定める" },
  "引数": {
    "state": "遷移前の状態",
    "action": "候補集合に含まれる行動の識別子"
  },
  "戻り値": { "result": "次の状態と即時報酬と終局の有無" },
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
  "責務": { "StopReason": "予算つきの先読みが途中で止まった理由、または完了を表す" },
  "値": {
    "kCompleted": "全根候補の先読みが完了した",
    "kBudgetExhausted": "model 呼び出しの上限に達したため止めた",
    "kCancelled": "取消の確認が真を返したため止めた"
  },
  "補足": ["止まった時点で完了していない根候補は結果に含めない"]
}
*/
enum class StopReason : std::uint8_t {
    kCompleted,
    kBudgetExhausted,
    kCancelled,
};

/*
{
  "責務": { "PlanningBudget": "予算つき先読みの入力として、model 呼び出しの上限・seed・version を保持する" },
  "フィールド": {
    "max_model_calls": "model を呼んでよい最大回数。0 なら深さ 0 の完了だけが成立する",
    "seed": "trace に残す乱数の seed。本探索は乱数を使わないため結果には影響しない",
    "version": "trace に残す探索の版の文字列。空または空白だけであってはならない"
  },
  "補足": ["既定値は持たない。呼び出し側が毎回指定する（#301 の予算の既定値は実測後に決める）"]
}
*/
struct PlanningBudget {
    std::uint64_t max_model_calls;
    std::uint64_t seed;
    std::string version;
};

/*
{
  "責務": { "CancelFn": "取消の確認を行う関数の型を定める" },
  "戻り値": { "cancelled": "取消を求めるなら true。空の関数なら取消は行わない" },
  "補足": ["model 呼び出しの直前ごとに 1 回確認する。同じ状態で真を返し続けること"]
}
*/
using CancelFn = std::function<bool()>;

/*
{
  "責務": { "PlanningOutcome": "予算つき先読みの結果として、完了した候補の値・着手・停止理由・固有 trace を保持する" },
  "フィールド": {
    "values": "完了した根候補の ActionValue。候補の並び順を保つ。途中で止まれば一部だけになる",
    "has_choice": "完了した候補が 1 つでもあれば true",
    "chosen": "values の中で最大の値を持つ候補（同点なら先頭）。has_choice が false のときは無効",
    "stop_reason": "完了か、予算切れか、取消か",
    "model_calls": "実際に呼んだ model の回数",
    "seed": "入力の seed をそのまま残した値",
    "version": "入力の version をそのまま残した値"
  },
  "補足": ["合法根手の確定は Core 接続時の未実装（依存: Core）。本結果の候補は呼び出し側が与えたものに限る"]
}
*/
struct PlanningOutcome {
    std::vector<ActionValue> values;
    bool has_choice{false};
    ActionValue chosen{};
    StopReason stop_reason{StopReason::kCompleted};
    std::uint64_t model_calls{0};
    std::uint64_t seed{0};
    std::string version;
};

/*
{
  "責務": { "plan_lookahead": "世界モデル上で指定の深さまで先読みし、根の各候補の期待値を平均で返す" },
  "処理": [
    "入力を検査し、model が空、深さが負、候補が空、根の状態が非有限なら例外を投げる",
    "各根候補 a について、即時報酬 r(s, a) と次の状態での期待値 W(s', depth - 1) の和を求める",
    "遷移が終局を示すなら、次の状態の期待値は 0 とする",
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

/*
{
  "責務": { "select_best_index": "期待値の並びから最大値を持つ要素の添字を選ぶ（同点は先頭を優先する）" },
  "処理": [
    "空の並びなら例外を投げる",
    "各要素の値が有限かを確かめ、有限でなければ例外を投げる",
    "先頭から順に、厳密に大きい値が現れた時だけ添字を更新する"
  ],
  "引数": { "values": "候補と値の並び" },
  "戻り値": { "index": "最大値を持つ要素の添字（同点なら最小の添字）" },
  "エラー": {
    "std::invalid_argument": "values が空",
    "std::runtime_error": "値に非有限値がある"
  },
  "補足": ["同点の扱いを先頭優先に固定し、同じ入力で同じ添字を返すようにしている"]
}
*/
[[nodiscard]] std::size_t select_best_index(const std::vector<ActionValue>& values);

/*
{
  "責務": { "plan_within_budget": "model 呼び出しの上限と取消の確認つきで先読みし、完了した根候補の結果と停止理由を返す" },
  "処理": [
    "model・request・budget を検査する（plan_lookahead と同じ規則。version が空白だけなら例外）",
    "根候補を順に評価する。各 model 呼び出しの直前に、取消の確認と呼び出し回数の上限を確かめる",
    "上限に達するか取消されたら、その時点で評価中の根候補を捨てて停止する",
    "完了した根候補だけを ActionValue として並べ、その中から select_best_index で着手を選ぶ"
  ],
  "引数": {
    "model": "状態と行動から次の状態と報酬を返す遷移関数",
    "request": "根の状態・候補集合・深さ",
    "budget": "model 呼び出しの上限・seed・version",
    "is_cancelled": "取消の確認関数。空なら取消を行わない"
  },
  "戻り値": { "outcome": "完了した候補の値・着手・停止理由・trace" },
  "副作用": { "model": "model を最大 budget.max_model_calls 回まで呼ぶ" },
  "エラー": {
    "std::invalid_argument": "plan_lookahead の検査に加え、version が空または空白だけ",
    "std::runtime_error": "model の出力や計算結果が非有限になった"
  },
  "補足": [
    "深さ 0 は model を呼ばないため、取消が無ければ予算が 0 でも kCompleted になる",
    "同じ入力と同じ取消の応答に対して同じ結果を返す（乱数を使わない）"
  ]
}
*/
[[nodiscard]] PlanningOutcome plan_within_budget(const TransitionFn& model, const PlanningRequest& request,
                                                 const PlanningBudget& budget, const CancelFn& is_cancelled);

} // namespace kadoka::world_model
