#pragma once

/* {
  "責務": "Core の合法手だけで動く Pure/Reference（学習なし）の3役割と検証道具を提供する（Issue #332）",
  "依存": "kadoka_wec と kadoka_shogi_core。局面キーは SFEN、手は USI"
} */

#include "kadoka/wec/grounding.hpp"

#include <memory>
#include <string>
#include <vector>

namespace kadoka::wec {

/* {
  "責務": "reference_legal_moves: SFEN 局面の合法手を USI で返す",
  "引数": { "sfen": "局面" },
  "戻り値": "合法手（生成順）",
  "副作用": "なし",
  "エラー": "SFEN が不正なら Core の例外"
} */
std::vector<std::string> reference_legal_moves(const std::string& sfen);

/* {
  "責務": "make_core_verifier: Core のルールで述語を確かめる道具を作る",
  "処理": "述語は legal・gives_check・destination_safe（相手が移動先を取れない）・no_mate_reply（相手に1手詰が無い）。CoreRuleCheck と TacticalSolver に接続する。他の道具は未接続",
  "引数": {},
  "戻り値": "接続済みの検証道具",
  "副作用": "なし",
  "エラー": "なし（不明な述語や不正な局面は Unverified）"
} */
std::unique_ptr<ToolRegistryVerifier> make_core_verifier();

/* {
  "責務": "make_reference_worker: 指した直後の駒得が最大の手（詰みは最優先、同点は USI 順）を出す Worker を作る",
  "引数": {},
  "戻り値": "Worker",
  "副作用": "なし",
  "エラー": "なし"
} */
std::unique_ptr<WorkerPolicy> make_reference_worker();

/* {
  "責務": "make_reference_critic: 相手の全応手と取り返し1手を独立に読み、被詰か駒損なら MoveFlaw を返す Critic を作る",
  "引数": { "sfen": "審理する局面" },
  "戻り値": "Critic",
  "副作用": "なし",
  "エラー": "SFEN が不正なら Core の例外"
} */
std::unique_ptr<CriticPolicy> make_reference_critic(const std::string& sfen);

/* {
  "責務": "make_pure_reference_controller: pure_worker_explainer_critic_v1 の討論制御器を局面に対して作る",
  "引数": { "sfen": "局面（decide にも同じ値を渡す）", "memory": "反例記憶（nullptr 可）" },
  "戻り値": "制御器",
  "副作用": "なし",
  "エラー": "SFEN が不正なら Core の例外"
} */
std::unique_ptr<DebateController> make_pure_reference_controller(const std::string& sfen, CounterexampleMemory* memory);

} // namespace kadoka::wec
