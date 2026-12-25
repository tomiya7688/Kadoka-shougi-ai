#pragma once

/* {
  "責務": {"jepa_root_choice": "JEPA型予測の探索で使う根手の選択と、探索の停止判定を行う純粋な判定部品を提供する"},
  "依存": ["標準ライブラリのみ（Core・Engine に依存しない）"]
} */

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace kadoka::latent_jepa {

/* {
  "責務": {"RootMoveTally": "根の 1 手について、完了した評価の件数と報酬の合計を保持する"},
  "フィールド": {
    "completed": "期限内に完了した評価の件数（0 以上）",
    "reward_sum": "完了した評価の報酬の合計（有限値。根手視点）"
  },
  "補足": ["未完了の評価は数えない。中断された評価の報酬は入れてはいけない"]
} */
struct RootMoveTally {
    std::size_t completed = 0;
    double reward_sum = 0.0;
};

/* {
  "責務": {"StopReason": "探索を止めた理由を表す。none は続行中を表す"},
  "値": {
    "none": "止める条件に達していない",
    "node_budget": "ノード数の上限に達した",
    "time_limit": "時間の上限に達した",
    "cancel": "外部から取消が要求された"
  }
} */
enum class StopReason {
    none,
    node_budget,
    time_limit,
    cancel,
};

/* {
  "責務": {"choose_root_move": "完了した評価の平均が最大の根手を返す。評価が1つも完了しなければ合法手の先頭を返す（合法fallback）"},
  "処理": [
    "tallies が空なら例外を投げる（合法手が無い状態は呼び出し側の誤り）",
    "reward_sum が有限でない手があれば例外を投げる",
    "completed が 1 以上の手について平均（reward_sum / completed）を求める",
    "平均が最大の手を選ぶ。同点は添字の小さい手（合法手列の先頭側）",
    "完了した評価が1つも無ければ添字 0（合法手の先頭）を返す"
  ],
  "引数": {"tallies": "合法手の列に対応する根手ごとの集計。添字は合法手列の順"},
  "戻り値": {"index": "選んだ根手の添字（tallies の添字）"},
  "副作用": {"なし": "純粋関数"},
  "エラー": {"invalid_argument": "tallies が空、または reward_sum が有限でない"}
} */
[[nodiscard]] std::size_t choose_root_move(const std::vector<RootMoveTally>& tallies);

/* {
  "責務": {"decide_stop": "ノード数・時間・取消の状態から、探索を止めるべきかと理由を判定する"},
  "処理": [
    "取消が要求されていれば cancel を返す（最優先）",
    "nodes_done が node_budget 以上なら node_budget を返す",
    "time_limit_ms が指定され、elapsed_ms がそれ以上なら time_limit を返す",
    "いずれも満たさなければ none を返す"
  ],
  "引数": {
    "nodes_done": "これまでに展開したノード数",
    "node_budget": "ノード数の上限（1 以上）",
    "elapsed_ms": "開始からの経過時間（ミリ秒）",
    "time_limit_ms": "時間の上限（ミリ秒）。指定しない時は nullopt",
    "cancel_requested": "取消が要求されているか"
  },
  "戻り値": {"reason": "止める理由。続行なら StopReason::none"},
  "副作用": {"なし": "純粋関数"},
  "エラー": {"invalid_argument": "node_budget が 0"},
  "補足": ["呼び出し側は 256 ノードごとにこの判定を行う（確認間隔は #484 の方針に従う）", "node_budget の既定値はこの関数では決めない（呼び出し側が指定する）"]
} */
[[nodiscard]] StopReason decide_stop(std::uint64_t nodes_done, std::uint64_t node_budget, std::uint64_t elapsed_ms,
                                     std::optional<std::uint64_t> time_limit_ms, bool cancel_requested);

} // namespace kadoka::latent_jepa
