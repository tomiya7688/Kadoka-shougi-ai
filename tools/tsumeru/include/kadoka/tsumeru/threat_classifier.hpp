#pragma once

/* {
  "責務": { "必至・詰めろの判定（#192）": "攻め側の非王手の手を、全防御応手後の詰み（必至）・パス後の詰み（詰めろ）・どちらでもない・未確定に分類する" },
  "依存": ["mate_proof.hpp（詰み証明探索）", "kadoka_shogi_core"],
  "補足": [
    "必至: 非王手の手の後、防御側の全応手に対して N 手以内の詰みが証明できる",
    "詰めろ: 防御側がパス（手番を入れ替えた局面）したとき N 手以内の詰みが証明できる。必至は詰めろの一種として扱わない",
    "証明とヒューリスティックは分離する。この分類は証明だけで決め、評価値を使わない"
  ]
} */

#include "kadoka/tsumeru/mate_proof.hpp"

#include <cstdint>
#include <vector>

namespace kadoka::tsumeru {

/* {
  "責務": { "ThreatKind": "非王手の手の分類を表す" },
  "値": {
    "Inevitable": "必至。全防御応手の後に N 手以内の詰みが証明できた",
    "MateThreat": "詰めろ。防御側がパスすれば N 手以内の詰みが証明できた",
    "None": "証明できる脅威が無いと判定した（王手限定の範囲で）",
    "Unknown": "循環や予算切れで確定できなかった、または証明の再検証に失敗した"
  }
} */
enum class ThreatKind : std::uint8_t {
    Inevitable,
    MateThreat,
    None,
    Unknown,
};

/* {
  "責務": { "ThreatVerdict": "1つの非王手の手と、その分類・ノード数を保持する" },
  "フィールド": {
    "move": "分類した手",
    "kind": "分類",
    "nodes": "両方の証明で展開した局面の数の合計"
  }
} */
struct ThreatVerdict {
    shogi::Move move{};
    ThreatKind kind = ThreatKind::Unknown;
    std::uint64_t nodes = 0;
};

/* {
  "責務": { "classify_non_check_move": "攻め側の非王手の1手を必至・詰めろ・なし・未確定のどれかに分類する" },
  "処理": [
    "手が王手なら invalid_argument を投げる",
    "prove_after_move で全防御応手に対する N 手詰みを調べ、証明できれば必至（証明木を再検証する）",
    "必至でなければ、手番を入れ替えた局面で prove_mate_in を調べ、証明できれば詰めろ",
    "どちらも不詰で、途中の結果に未確定が無ければ None、あれば Unknown を返す"
  ],
  "引数": {
    "root": "攻め側の手番の局面",
    "move": "分類する非王手の合法手",
    "mate_moves": "詰みまでの攻め側の手数 N（1以上）",
    "budget": "1回の証明探索のノード上限"
  },
  "戻り値": { "verdict": "手・分類・ノード数" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "手が王手、手が合法手でない、N が 0、または予算が 0" }
} */
[[nodiscard]] ThreatVerdict classify_non_check_move(const shogi::Position& root, const shogi::Move& move,
                                                    unsigned mate_moves, const ProofBudget& budget = {});

/* {
  "責務": { "classify_non_check_moves": "攻め側の全ての非王手の合法手を分類する" },
  "処理": ["合法手を列挙し、王手でない手ごとに classify_non_check_move を呼ぶ"],
  "引数": {
    "root": "攻め側の手番の局面",
    "mate_moves": "詰みまでの攻め側の手数 N（1以上）",
    "budget": "1回の証明探索のノード上限"
  },
  "戻り値": { "verdicts": "非王手の手ごとの分類（合法手の順）" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "N が 0、または予算が 0" }
} */
[[nodiscard]] std::vector<ThreatVerdict> classify_non_check_moves(const shogi::Position& root, unsigned mate_moves,
                                                                  const ProofBudget& budget = {});

} // namespace kadoka::tsumeru
