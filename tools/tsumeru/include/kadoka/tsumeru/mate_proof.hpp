#pragma once

/* {
  "責務": { "詰み証明探索（#191）": "攻め側の王手だけを選ぶ AND/OR 探索で、N手以内の詰みを証明木として返す。証明木は全防御応手を含み、再検証できる" },
  "依存": ["kadoka_shogi_core（合法手・王手判定・局面遷移）"],
  "補足": [
    "探索は王手限定。王手限定の探索で見つからないことは、その範囲での不詰を意味する（一般の不詰証明ではない）",
    "循環（同じ局面が探索経路に戻る）は未確定として扱い、詰みにも不詰にもしない",
    "df-pn との比較は未実施。採否理由は doc/ai/tsumeru_yatsu/ に記録する"
  ]
} */

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstdint>
#include <chrono>
#include <optional>
#include <vector>

namespace kadoka::tsumeru {

/* {
  "責務": { "kDefaultProofNodeLimit": "詰み証明探索のノード上限の既定値を表す" },
  "補足": ["仮の値 #191（fixture と比較実験で決める。初期値は設定化する）"]
} */
inline constexpr std::uint64_t kDefaultProofNodeLimit = 200000; // 仮の値 #191（比較実験の後に決める）

/* {
  "責務": { "ProofStatus": "証明探索の結果の状態を表す" },
  "値": {
    "Proved": "指定手数以内の詰みを証明した",
    "NoMateWithinDepth": "王手限定の探索で、指定手数以内の詰みが無いと判定した",
    "Unknown": "循環などにより、詰みも不詰も決められなかった",
    "BudgetExhausted": "ノード上限に達した。結果は使わない"
  }
} */
enum class ProofStatus : std::uint8_t {
    Proved,
    NoMateWithinDepth,
    Unknown,
    BudgetExhausted,
};

/* {
  "責務": { "ProofBudget": "証明探索の予算（ノード上限と実時間の期限）を保持する" },
  "フィールド": {
    "node_limit": "展開する局面の数の上限（1以上。既定は kDefaultProofNodeLimit）",
    "deadline": "実時間の期限（steady_clock）。空なら期限なし。期限に達したら BudgetExhausted で止める（#196 実時間の打切り）"
  }
} */
struct ProofBudget {
    std::uint64_t node_limit = kDefaultProofNodeLimit;
    std::optional<std::chrono::steady_clock::time_point> deadline{};
};

struct DefenseBranch;

/* {
  "責務": { "MateProof": "攻め側の手番の局面で、王手1手と全防御応手ごとの続きを表す証明木の節" },
  "フィールド": {
    "attacker_move": "攻め側がこの局面で指す王手",
    "branches": "王手に対する全防御応手と、その後の証明木。空なら防御側に合法手が無い（詰み）"
  }
} */
struct MateProof {
    shogi::Move attacker_move{};
    std::vector<DefenseBranch> branches{};
};

/* {
  "責務": { "DefenseBranch": "防御応手1つと、応手後の攻め側の証明木を保持する" },
  "フィールド": {
    "defender_move": "防御側の合法手",
    "next": "応手後の攻め側の手番の証明木"
  }
} */
struct DefenseBranch {
    shogi::Move defender_move{};
    MateProof next{};
};

/* {
  "責務": { "MateSearchResult": "詰み証明探索の結果（状態・証明木・ノード数）を保持する" },
  "フィールド": {
    "status": "結果の状態",
    "proof": "Proved のときだけ証明木を持つ",
    "nodes": "展開した局面の数"
  }
} */
struct MateSearchResult {
    ProofStatus status = ProofStatus::NoMateWithinDepth;
    std::optional<MateProof> proof{};
    std::uint64_t nodes = 0;
};

/* {
  "責務": { "MoveProofResult": "根の1手（王手に限らない）を指した後の、防御側の全応手に対する証明結果を保持する" },
  "フィールド": {
    "status": "結果の状態",
    "branches": "Proved のとき、全防御応手と応手後の証明木",
    "nodes": "展開した局面の数"
  }
} */
struct MoveProofResult {
    ProofStatus status = ProofStatus::NoMateWithinDepth;
    std::vector<DefenseBranch> branches{};
    std::uint64_t nodes = 0;
};

/* {
  "責務": { "prove_mate_in": "攻め側（局面の手番側）が王手だけで N 手以内に詰ませられるかを証明する" },
  "処理": [
    "予算と N を検証する",
    "攻め側の手番で王手を1つずつ試し、防御側の全応手が N-1 手以内で詰むかを再帰で調べる",
    "証明できた王手の証明木を返す。全王手が否定されたら NoMateWithinDepth を返す"
  ],
  "引数": {
    "root": "攻め側の手番の局面（変更しない）",
    "max_attacker_moves": "攻め側が指せる手数の上限 N（1以上）",
    "budget": "ノード上限"
  },
  "戻り値": { "result": "状態・証明木・ノード数" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "N が 0、またはノード上限が 0" }
} */
[[nodiscard]] MateSearchResult prove_mate_in(const shogi::Position& root, unsigned max_attacker_moves,
                                             const ProofBudget& budget = {});

/* {
  "責務": { "prove_after_move": "攻め側が根の任意の合法手（非王手を含む）を指した後、防御側の全応手に対して N 手以内の詰みが証明できるかを調べる" },
  "処理": [
    "手が根の合法手かを確かめる",
    "指した後の局面で防御側の全応手を列挙し、それぞれに王手限定の詰み証明を行う",
    "全応手が証明できれば Proved と、その証明木を返す"
  ],
  "引数": {
    "root": "攻め側の手番の局面（変更しない）",
    "move": "攻め側の合法手（王手でなくてもよい）",
    "total_attacker_moves": "この手を含めて攻め側が指せる手数の上限 N（1以上）",
    "budget": "ノード上限"
  },
  "戻り値": { "result": "状態・全防御応手の証明木・ノード数" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "手が合法手でない、N が 0、またはノード上限が 0" }
} */
[[nodiscard]] MoveProofResult prove_after_move(const shogi::Position& root, const shogi::Move& move,
                                               unsigned total_attacker_moves, const ProofBudget& budget = {});

/* {
  "責務": { "null_move": "手番だけを入れ替えた局面を作る（脅威の判定で、防御側が1手パスした場合を表す）" },
  "処理": ["SFEN の手番の欄を入れ替えて局面を作り直す"],
  "引数": { "position": "元の局面（変更しない）" },
  "戻り値": { "passed": "手番を入れ替えた局面" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "SFEN の形式が想定外（局面の作り直しに失敗）" }
} */
[[nodiscard]] shogi::Position null_move(const shogi::Position& position);

/* {
  "責務": { "verify_mate_proof": "証明木を局面から再検証し、王手の合法性・全応手の網羅・手数の上限を確かめる" },
  "処理": [
    "各攻め側の手が合法な王手で、手数の上限内であることを確かめる",
    "各防御側の応手が、その局面の合法手と一対一に対応し、全応手を網羅していることを確かめる",
    "全節を再帰で確かめる"
  ],
  "引数": {
    "root": "攻め側の手番の局面",
    "proof": "検証する証明木",
    "max_attacker_moves": "攻め側が指せる手数の上限 N"
  },
  "戻り値": { "valid": "すべて成り立てば true" },
  "副作用": "なし",
  "エラー": "なし（不正な証明木は false を返す）"
} */
[[nodiscard]] bool verify_mate_proof(const shogi::Position& root, const MateProof& proof, unsigned max_attacker_moves);

/* {
  "責務": { "verify_move_proof": "prove_after_move の結果（根の手と全防御応手の証明）を再検証する" },
  "処理": [
    "根の手が合法手かを確かめる",
    "指した後の防御側の応手が全合法手を網羅しているかを確かめる",
    "各応手後の証明木を verify_mate_proof の規則で確かめる"
  ],
  "引数": {
    "root": "攻め側の手番の局面",
    "move": "根の手",
    "branches": "全防御応手と応手後の証明木",
    "total_attacker_moves": "この手を含めて攻め側が指せる手数の上限 N"
  },
  "戻り値": { "valid": "すべて成り立てば true" },
  "副作用": "なし",
  "エラー": "なし（不正な入力は false を返す）"
} */
[[nodiscard]] bool verify_move_proof(const shogi::Position& root, const shogi::Move& move,
                                     const std::vector<DefenseBranch>& branches, unsigned total_attacker_moves);

} // namespace kadoka::tsumeru
