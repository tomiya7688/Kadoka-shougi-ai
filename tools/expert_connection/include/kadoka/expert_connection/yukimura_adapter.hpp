#pragma once

/* {
  "責務": "ユキムラ（#305）の YukiExpert を、Expert 接続の根の証拠（RootEvidence）へ変換する。ExpertRunner（#443）から呼ぶための接続部分",
  "依存": ["kadoka_shogi_expert_connection（RootEvidence）", "kadoka_shogi_yukimura（YukiExpert・ChoiceResult）", "kadoka_shogi_core（move_to_usi）"],
  "補足": [
    "探索の本体は YukiExpert::choose に任せ、この関数は結果を根の証拠の形へ写すだけ",
    "取消し（cancel）は YukiExpert に入口が無いため含めない（依存: #443、#305）",
    "ExpertRunner（#443）の呼び出しはこの関数を使う形で、#443 側に後から作る（未実装。依存: #443）"
  ]
} */

#include "kadoka/expert_connection/expert_connection.hpp"
#include "kadoka/position.hpp"
#include "kadoka/yukimura/expert.hpp"

#include <cstdint>

namespace kadoka::expert_connection {

/* {
  "責務": "make_yukimura_root_evidence: YukiExpert に予算内で1手を選ばせ、その結果を根の証拠として返す",
  "処理": [
    "1: 予算（ミリ秒）が 0 以下なら、探索せずに失敗の証拠を返す",
    "2: 予算の帯（profile_for_time）を求め、YukiExpert::choose で1手を選ぶ。例外は失敗の証拠にする",
    "3: 合法手が無い、または USI 表記できない時は失敗の証拠にする",
    "4: 完了深さが帯の最大深さに届けば Completed、届かなければ Deadline にする（仮の値（#518）。ChoiceResult に停止理由が無いため）",
    "5: 評価値は NNUE の推定なので Estimate、尺度は Centipawn、fallback は false、版は重みの版にする（仮の値（#518）。尺度と単位は #305 の確定待ち）"
  ],
  "引数": {
    "expert": "ユキムラの Expert（寿命は呼び出し側が保つ）",
    "position": "根の局面（変更しない）",
    "budget_ms": "この expert に割り当てた時間（ミリ秒）"
  },
  "戻り値": "根の証拠。expert_id は yukimura（#305）。探索に失敗した時は stop が Failed で move が空",
  "副作用": "なし",
  "エラー": "例外は送出しない。失敗は stop が Failed の証拠として返す"
} */
RootEvidence make_yukimura_root_evidence(const yukimura::YukiExpert& expert, const shogi::Position& position,
                                         std::int64_t budget_ms);

} /* namespace kadoka::expert_connection */
