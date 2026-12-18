#include "kadoka/tsumeru/mate_proof.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/movegen.hpp"

#include <chrono>
#include <cstddef>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::tsumeru {

namespace {

/* {
  "責務": { "Context": "1回の証明探索で共有する状態（ノード数・予算・探索経路）を保持する" },
  "フィールド": {
    "node_limit": "展開する局面の数の上限",
    "nodes": "これまでに展開した局面の数",
    "path": "今の探索経路上の攻め側の手番の局面（循環の判定に使う）",
    "deadline": "実時間の期限。空なら期限なし（#196）"
  }
} */
struct Context {
    std::uint64_t node_limit = 0;
    std::uint64_t nodes = 0;
    std::vector<shogi::Position> path{};
    std::optional<std::chrono::steady_clock::time_point> deadline{};
};

/* {
  "責務": { "AttackerOutcome": "攻め側の手番の局面の証明結果を保持する" },
  "フィールド": { "status": "結果の状態", "proof": "Proved のときだけ証明木を持つ" }
} */
struct AttackerOutcome {
    ProofStatus status = ProofStatus::NoMateWithinDepth;
    std::optional<MateProof> proof{};
};

/* {
  "責務": { "DefenderOutcome": "防御側の手番の局面の証明結果（全応手の証明）を保持する" },
  "フィールド": { "status": "結果の状態", "branches": "Proved のときだけ全応手の証明を持つ" }
} */
struct DefenderOutcome {
    ProofStatus status = ProofStatus::NoMateWithinDepth;
    std::vector<DefenseBranch> branches{};
};

/* {
  "責務": { "same_move": "2つの指し手が同じかを判定する" },
  "引数": { "a": "比較する手", "b": "比較する手" },
  "戻り値": { "same": "同じ手なら true" },
  "副作用": "なし",
  "エラー": "なし"
} */
bool same_move(const shogi::Move& a, const shogi::Move& b) {
    return a.from == b.from && a.to == b.to && a.drop_piece == b.drop_piece && a.promote == b.promote;
}

/* {
  "責務": { "index_of_move": "合法手の列から指し手の位置を探す" },
  "引数": { "moves": "合法手の列", "move": "探す手" },
  "戻り値": { "index": "見つかった位置。無ければ列の大きさ" },
  "副作用": "なし",
  "エラー": "なし"
} */
std::size_t index_of_move(const std::vector<shogi::Move>& moves, const shogi::Move& move) {
    for (std::size_t index = 0; index < moves.size(); ++index) {
        if (same_move(moves[index], move)) {
            return index;
        }
    }
    return moves.size();
}

/* {
  "責務": { "is_check_position": "局面で防御側（手番側）の玉が王手されているかを判定する" },
  "引数": { "position": "判定する局面（手番側が防御側）" },
  "戻り値": { "check": "王手されていれば true" },
  "副作用": "なし",
  "エラー": "なし"
} */
bool is_check_position(const shogi::Position& position) {
    return shogi::is_in_check(position, position.side_to_move());
}

/* {
  "責務": { "budget_step": "展開する局面を1つ数え、ノード上限または実時間の期限を超えたかを返す" },
  "処理": [
    "展開数を1増やし、上限を超えたら true を返す",
    "期限が設定されていて現在時刻がそれ以降なら true を返す"
  ],
  "引数": { "ctx": "探索の状態" },
  "戻り値": { "exceeded": "上限または期限を超えたら true" },
  "副作用": "ctx.nodes を1増やす",
  "エラー": "なし"
} */
bool budget_step(Context& ctx) {
    ++ctx.nodes;
    if (ctx.nodes > ctx.node_limit) {
        return true;
    }
    return ctx.deadline && std::chrono::steady_clock::now() >= *ctx.deadline;
}

/* {
  "責務": { "on_path": "局面が今の探索経路に既にあるか（循環）を判定する" },
  "引数": { "ctx": "探索の状態", "position": "判定する局面" },
  "戻り値": { "found": "経路上の局面と盤面・持ち駒・手番が一致すれば true" },
  "副作用": "なし",
  "エラー": "なし"
} */
bool on_path(const Context& ctx, const shogi::Position& position) {
    for (const shogi::Position& visited : ctx.path) {
        if (shogi::detail::same_position(visited, position)) {
            return true;
        }
    }
    return false;
}

// 前方宣言（攻め側と防御側の再帰）
DefenderOutcome defender_turn(const shogi::Position& after, unsigned moves, Context& ctx);

/* {
  "責務": { "attacker_turn": "攻め側の手番の局面で、王手で N 手以内の詰みを OR 探索する" },
  "処理": [
    "予算・手数・循環を確かめる",
    "各王手について、防御側の全応手を defender_turn で調べる",
    "証明できた王手で止め、その証明木を返す",
    "どの王手も否定されたら NoMateWithinDepth、未確定が混じれば Unknown を返す"
  ],
  "引数": {
    "pos": "攻め側の手番の局面",
    "moves": "攻め側がこの局面から指せる手数",
    "ctx": "探索の状態"
  },
  "戻り値": { "outcome": "状態と証明木" },
  "副作用": "ctx.nodes を増やし、ctx.path を一時的に変える",
  "エラー": "なし"
} */
AttackerOutcome attacker_turn(const shogi::Position& pos, unsigned moves, Context& ctx) {
    if (budget_step(ctx)) {
        return AttackerOutcome{ProofStatus::BudgetExhausted, std::nullopt};
    }
    if (moves == 0) {
        return AttackerOutcome{ProofStatus::NoMateWithinDepth, std::nullopt};
    }
    if (on_path(ctx, pos)) {
        return AttackerOutcome{ProofStatus::Unknown, std::nullopt};
    }

    ctx.path.push_back(pos);
    bool unknown = false;
    for (const shogi::Move& move : shogi::generate_legal_moves(pos)) {
        const shogi::Position after = pos.after_move(move);
        if (!is_check_position(after)) {
            continue;
        }
        DefenderOutcome reply = defender_turn(after, moves - 1, ctx);
        if (reply.status == ProofStatus::BudgetExhausted) {
            ctx.path.pop_back();
            return AttackerOutcome{ProofStatus::BudgetExhausted, std::nullopt};
        }
        if (reply.status == ProofStatus::Proved) {
            ctx.path.pop_back();
            return AttackerOutcome{ProofStatus::Proved, MateProof{move, std::move(reply.branches)}};
        }
        if (reply.status == ProofStatus::Unknown) {
            unknown = true;
        }
    }
    ctx.path.pop_back();
    return AttackerOutcome{unknown ? ProofStatus::Unknown : ProofStatus::NoMateWithinDepth, std::nullopt};
}

/* {
  "責務": { "defender_turn": "防御側の手番の局面で、全応手のそれぞれに攻め側の詰みを証明する AND 探索をする" },
  "処理": [
    "予算を確かめる",
    "防御側の合法手が無ければ詰みとして Proved を返す",
    "各応手の後で attacker_turn を呼び、1つでも不詰なら NoMateWithinDepth で止める",
    "未確定が混じれば Unknown、全応手が証明できれば Proved と全応手の証明を返す"
  ],
  "引数": {
    "after": "防御側の手番の局面",
    "moves": "応手の後に攻め側が指せる手数",
    "ctx": "探索の状態"
  },
  "戻り値": { "outcome": "状態と全応手の証明" },
  "副作用": "ctx.nodes を増やす",
  "エラー": "なし"
} */
DefenderOutcome defender_turn(const shogi::Position& after, unsigned moves, Context& ctx) {
    if (budget_step(ctx)) {
        return DefenderOutcome{ProofStatus::BudgetExhausted, {}};
    }
    const std::vector<shogi::Move> replies = shogi::generate_legal_moves(after);
    if (replies.empty()) {
        return DefenderOutcome{ProofStatus::Proved, {}};
    }

    std::vector<DefenseBranch> branches;
    branches.reserve(replies.size());
    bool unknown = false;
    for (const shogi::Move& reply : replies) {
        const shogi::Position next = after.after_move(reply);
        AttackerOutcome outcome = attacker_turn(next, moves, ctx);
        if (outcome.status == ProofStatus::BudgetExhausted) {
            return DefenderOutcome{ProofStatus::BudgetExhausted, {}};
        }
        if (outcome.status == ProofStatus::NoMateWithinDepth) {
            return DefenderOutcome{ProofStatus::NoMateWithinDepth, {}};
        }
        if (outcome.status == ProofStatus::Unknown) {
            unknown = true;
            continue;
        }
        branches.push_back(DefenseBranch{reply, std::move(*outcome.proof)});
    }
    if (unknown) {
        return DefenderOutcome{ProofStatus::Unknown, {}};
    }
    return DefenderOutcome{ProofStatus::Proved, std::move(branches)};
}

/* {
  "責務": { "verify_defense": "防御側の手番の局面で、応手の証明が全合法手を一対一に網羅するかを確かめる" },
  "処理": [
    "合法手の数と証明の枝の数が一致するかを確かめる",
    "各枝の応手が合法手で、重複が無いかを確かめる",
    "各応手の後の攻め側の証明木を再帰で確かめる"
  ],
  "引数": {
    "after": "防御側の手番の局面",
    "branches": "全応手と応手後の証明木",
    "moves": "応手の後に攻め側が指せる手数"
  },
  "戻り値": { "valid": "すべて成り立てば true" },
  "副作用": "なし",
  "エラー": "なし"
} */
bool verify_defense(const shogi::Position& after, const std::vector<DefenseBranch>& branches, unsigned moves);

/* {
  "責務": { "verify_attacker": "攻め側の手番の局面の証明木の1節を確かめる（王手の合法性と手数）" },
  "処理": [
    "手数が1以上か確かめる",
    "指す手が合法手で、王手になっているかを確かめる",
    "防御側の応手を verify_defense で確かめる"
  ],
  "引数": {
    "pos": "攻め側の手番の局面",
    "node": "確かめる証明木の節",
    "moves": "攻め側がこの局面から指せる手数"
  },
  "戻り値": { "valid": "成り立てば true" },
  "副作用": "なし",
  "エラー": "なし"
} */
bool verify_attacker(const shogi::Position& pos, const MateProof& node, unsigned moves) {
    if (moves == 0) {
        return false;
    }
    const std::vector<shogi::Move> legal = shogi::generate_legal_moves(pos);
    if (index_of_move(legal, node.attacker_move) == legal.size()) {
        return false;
    }
    const shogi::Position after = pos.after_move(node.attacker_move);
    if (!is_check_position(after)) {
        return false;
    }
    return verify_defense(after, node.branches, moves - 1);
}

bool verify_defense(const shogi::Position& after, const std::vector<DefenseBranch>& branches, const unsigned moves) {
    const std::vector<shogi::Move> replies = shogi::generate_legal_moves(after);
    if (branches.size() != replies.size()) {
        return false;
    }
    std::vector<bool> covered(replies.size(), false);
    for (const DefenseBranch& branch : branches) {
        const std::size_t index = index_of_move(replies, branch.defender_move);
        if (index == replies.size() || covered[index]) {
            return false;
        }
        covered[index] = true;
        if (!verify_attacker(after.after_move(branch.defender_move), branch.next, moves)) {
            return false;
        }
    }
    return true;
}

} // namespace

/* {
  "責務": { "prove_mate_in": "攻め側（局面の手番側）が王手だけで N 手以内に詰ませられるかを証明する" },
  "処理": [
    "N とノード上限を検証する",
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
MateSearchResult prove_mate_in(const shogi::Position& root, const unsigned max_attacker_moves,
                               const ProofBudget& budget) {
    if (max_attacker_moves == 0) {
        throw std::invalid_argument("mate search attacker move limit must be 1 or more");
    }
    if (budget.node_limit == 0) {
        throw std::invalid_argument("mate search node limit must be 1 or more");
    }
    Context ctx;
    ctx.node_limit = budget.node_limit;
    ctx.deadline = budget.deadline;
    AttackerOutcome outcome = attacker_turn(root, max_attacker_moves, ctx);
    return MateSearchResult{outcome.status, std::move(outcome.proof), ctx.nodes};
}

/* {
  "責務": { "prove_after_move": "攻め側が根の任意の合法手（非王手を含む）を指した後、防御側の全応手に対して N 手以内の詰みが証明できるかを調べる" },
  "処理": [
    "手が根の合法手かを確かめる",
    "指した後の局面で防御側の全応手に王手限定の詰み証明を行う",
    "全応手が証明できれば Proved と、その証明を返す"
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
MoveProofResult prove_after_move(const shogi::Position& root, const shogi::Move& move,
                                 const unsigned total_attacker_moves, const ProofBudget& budget) {
    if (total_attacker_moves == 0) {
        throw std::invalid_argument("mate search attacker move limit must be 1 or more");
    }
    if (budget.node_limit == 0) {
        throw std::invalid_argument("mate search node limit must be 1 or more");
    }
    const std::vector<shogi::Move> legal = shogi::generate_legal_moves(root);
    if (index_of_move(legal, move) == legal.size()) {
        throw std::invalid_argument("mate search move must be a legal move");
    }

    Context ctx;
    ctx.node_limit = budget.node_limit;
    ctx.deadline = budget.deadline;
    ctx.path.push_back(root);
    DefenderOutcome outcome = defender_turn(root.after_move(move), total_attacker_moves - 1, ctx);
    return MoveProofResult{outcome.status, std::move(outcome.branches), ctx.nodes};
}

/* {
  "責務": { "null_move": "手番だけを入れ替えた局面を作る（脅威の判定で、防御側が1手パスした場合を表す）" },
  "処理": [
    "手番側の玉が王手されていれば拒否する（相手が玉を取れてしまうため）",
    "SFEN の手番の欄を入れ替えて局面を作り直す"
  ],
  "引数": { "position": "元の局面（変更しない）" },
  "戻り値": { "passed": "手番を入れ替えた局面" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "手番側が王手されている、または SFEN の形式が想定外" }
} */
shogi::Position null_move(const shogi::Position& position) {
    if (is_check_position(position)) {
        throw std::invalid_argument("null move is not allowed when the side to move is in check");
    }
    std::istringstream fields(position.to_sfen());
    std::string board;
    std::string side;
    std::string hands;
    std::string ply;
    fields >> board >> side >> hands >> ply;
    if (board.empty() || side.empty() || hands.empty() || ply.empty()) {
        throw std::invalid_argument("null move needs a four-field SFEN");
    }
    if (side == "b") {
        side = "w";
    } else if (side == "w") {
        side = "b";
    } else {
        throw std::invalid_argument("null move needs a b or w side field");
    }
    return shogi::Position::from_sfen(board + " " + side + " " + hands + " " + ply);
}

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
bool verify_mate_proof(const shogi::Position& root, const MateProof& proof, const unsigned max_attacker_moves) {
    return verify_attacker(root, proof, max_attacker_moves);
}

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
bool verify_move_proof(const shogi::Position& root, const shogi::Move& move, const std::vector<DefenseBranch>& branches,
                       const unsigned total_attacker_moves) {
    if (total_attacker_moves == 0) {
        return false;
    }
    const std::vector<shogi::Move> legal = shogi::generate_legal_moves(root);
    if (index_of_move(legal, move) == legal.size()) {
        return false;
    }
    return verify_defense(root.after_move(move), branches, total_attacker_moves - 1);
}

} // namespace kadoka::tsumeru
