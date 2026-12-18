#pragma once

/* {
  "責務": { "df-pn 比較実装（#191）": "王手限定の df-pn（証明数・反証数の探索）で N 手以内の詰みを調べ、prove_mate_in との比較に使う" },
  "依存": ["mate_proof.hpp（ProofStatus・ProofBudget）", "kadoka_shogi_core（合法手・王手判定）"],
  "補足": [
    "本番の証明は mate_proof.hpp の prove_mate_in を使う。この実装は比較のための参照で、探索の結果には使わない",
    "置換表は（局面の盤面・持ち駒・手番・残りの攻め手数）で引く。手数の番号は鍵に含めない",
    "探索経路上の局面への循環は不詰として扱う（pn=∞）。これは循環を未確定とする prove_mate_in と結果が違う原因になる（#191 で計測）"
  ]
} */

#include "kadoka/position.hpp"
#include "kadoka/tsumeru/mate_proof.hpp"

#include <cstdint>

namespace kadoka::tsumeru {

/* {
  "責務": { "DfPnResult": "df-pn の結果（状態・展開した局面の数）を保持する" },
  "フィールド": {
    "status": "Proved・NoMateWithinDepth・BudgetExhausted のいずれか（Unknown は使わない。循環は不詰として扱う）",
    "nodes": "展開した局面の数（探索関数の呼び出し回数）"
  }
} */
struct DfPnResult {
    ProofStatus status = ProofStatus::NoMateWithinDepth;
    std::uint64_t nodes = 0;
};

/* {
  "責務": { "prove_mate_dfpn": "攻め側の手番の局面で、王手だけによる N 手以内の詰みを df-pn で調べる" },
  "処理": [
    "攻め側の OR 節は王手、防御側の AND 節は全合法応手として、証明数と反証数を閾値内で更新する",
    "残りの攻め手数が0の攻め側の節は不詰とする",
    "証明数が0になれば Proved、反証数が0になれば NoMateWithinDepth、予算切れなら BudgetExhausted を返す"
  ],
  "引数": {
    "root": "攻め側の手番の局面（変更しない）",
    "max_attacker_moves": "攻め側が指せる手数の上限 N（1以上）",
    "budget": "展開する局面の数の上限"
  },
  "戻り値": { "result": "状態と展開した局面の数" },
  "副作用": "なし（置換表は呼び出しごとに作り直す）",
  "エラー": { "std::invalid_argument": "N が 0、またはノード上限が 0" }
} */
[[nodiscard]] DfPnResult prove_mate_dfpn(const shogi::Position& root, unsigned max_attacker_moves,
                                         const ProofBudget& budget = {});

} // namespace kadoka::tsumeru
