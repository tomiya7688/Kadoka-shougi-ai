#include "kadoka/proof_number/proof_selection.hpp"

#include <stdexcept>

namespace kadoka::proof_number {

/* {"責務": "choose_by_proof: 候補の中から、checker 確認済みの勝ちを優先して選び、確認済みの反証枝を代替がある場合は除外する", "処理": ["1: 候補が空なら NoCandidates を返す", "2: pn=0 かつ checker 確認済みの候補を勝ち候補とし、訪問回数が最大のもの（同点は添字の小さいもの）を選ぶ", "3: dn=0 かつ checker 確認済みの候補を反証枝とし、代替が無ければ全て許可する", "4: 反証枝以外が残る場合は反証枝を allowed から外す", "5: 勝ちが無ければ Undecided、全て反証なら AllDisproven を返す"], "引数": {"candidates": "根の候補手の証明状態。添字が候補の番号になる"}, "戻り値": {"choice": "証明情報による選択結果"}, "副作用": "なし", "エラー": {"std::invalid_argument": "候補の pn と dn が共に 0 の場合（証明と反証が同時に成立する不正な状態）"}, "補足": ["未確認の pn=0 は勝ちとして扱わない", "Q や N から証明数を推定しない"]} */
ProofChoice choose_by_proof(std::span<const RootCandidate> candidates) {
    ProofChoice choice;
    if (candidates.empty()) {
        choice.kind = ProofChoiceKind::NoCandidates;
        return choice;
    }

    // 不正な状態（証明と反証が同時）は、どの候補でも先に拒否する
    for (const auto& candidate : candidates) {
        if (candidate.numbers.pn == 0 && candidate.numbers.dn == 0)
            throw std::invalid_argument("候補の pn と dn が共に 0 です");
    }

    std::vector<bool> disproven(candidates.size(), false);
    std::size_t disproven_count = 0;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        const auto& candidate = candidates[i];
        // 未確認の pn=0 / dn=0 は確定扱いせず、未確定の候補として残す
        if (!candidate.checker_confirmed)
            continue;
        if (candidate.numbers.pn == 0) {
            if (!choice.index.has_value() || candidate.visits > candidates[*choice.index].visits)
                choice.index = i;
        } else if (candidate.numbers.dn == 0) {
            disproven[i] = true;
            ++disproven_count;
        }
    }

    // 代替がある場合にだけ、確認済みの反証枝を除外する
    const bool has_alternative = disproven_count < candidates.size();
    choice.allowed.assign(candidates.size(), true);
    if (has_alternative) {
        for (std::size_t i = 0; i < candidates.size(); ++i) {
            if (disproven[i])
                choice.allowed[i] = false;
        }
    }

    if (choice.index.has_value()) {
        choice.kind = ProofChoiceKind::ProvenWin;
    } else if (disproven_count == candidates.size()) {
        choice.kind = ProofChoiceKind::AllDisproven;
    } else {
        choice.kind = ProofChoiceKind::Undecided;
    }
    return choice;
}

} // namespace kadoka::proof_number
