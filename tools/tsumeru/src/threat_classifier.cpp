#include "kadoka/tsumeru/threat_classifier.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"

#include <stdexcept>

namespace kadoka::tsumeru {

namespace {

/* {
  "責務": { "is_check_after": "指した後の局面で防御側が王手されているかを判定する" },
  "引数": { "after": "指した後の局面（防御側が手番）" },
  "戻り値": { "check": "王手なら true" },
  "副作用": "なし",
  "エラー": "なし"
} */
bool is_check_after(const shogi::Position& after) {
    return shogi::is_in_check(after, after.side_to_move());
}

} // namespace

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
ThreatVerdict classify_non_check_move(const shogi::Position& root, const shogi::Move& move, const unsigned mate_moves,
                                      const ProofBudget& budget) {
    const shogi::Position after = root.after_move(move);
    if (is_check_after(after)) {
        throw std::invalid_argument("threat classification takes non-check moves only");
    }

    // 必至の判定。証明木は独立に再検証し、再検証に失敗したら未確定として扱う
    const MoveProofResult inevitable = prove_after_move(root, move, mate_moves, budget);
    ThreatVerdict verdict{move, ThreatKind::Unknown, inevitable.nodes};
    if (inevitable.status == ProofStatus::Proved) {
        verdict.kind = verify_move_proof(root, move, inevitable.branches, mate_moves) ? ThreatKind::Inevitable
                                                                                      : ThreatKind::Unknown;
        return verdict;
    }

    // 詰めろの判定。防御側がパスした局面で攻め側の詰みを調べる
    const MateSearchResult threat = prove_mate_in(null_move(after), mate_moves, budget);
    verdict.nodes += threat.nodes;
    if (threat.status == ProofStatus::Proved) {
        verdict.kind = ThreatKind::MateThreat;
        return verdict;
    }

    const bool undecided = inevitable.status == ProofStatus::Unknown ||
                           inevitable.status == ProofStatus::BudgetExhausted || threat.status == ProofStatus::Unknown ||
                           threat.status == ProofStatus::BudgetExhausted;
    verdict.kind = undecided ? ThreatKind::Unknown : ThreatKind::None;
    return verdict;
}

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
std::vector<ThreatVerdict> classify_non_check_moves(const shogi::Position& root, const unsigned mate_moves,
                                                    const ProofBudget& budget) {
    if (mate_moves == 0) {
        throw std::invalid_argument("threat classification needs 1 or more mate moves");
    }
    if (budget.node_limit == 0) {
        throw std::invalid_argument("threat classification needs a node limit of 1 or more");
    }
    std::vector<ThreatVerdict> verdicts;
    for (const shogi::Move& move : shogi::generate_legal_moves(root)) {
        if (is_check_after(root.after_move(move))) {
            continue;
        }
        verdicts.push_back(classify_non_check_move(root, move, mate_moves, budget));
    }
    return verdicts;
}

} // namespace kadoka::tsumeru
