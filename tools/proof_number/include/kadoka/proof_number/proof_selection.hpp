#pragma once

/* {"責務": "根の候補手の中から、独立 checker で確認済みの証明結果を優先して選ぶ純粋関数を提供する。統計的な推定値（W, Q）は入力せず、訪問回数 N は同点判定だけに使うため、証明数と推定値を無校正で混ぜない", "依存": ["kadoka/proof_number/proof_number.hpp"]} */

#include "kadoka/proof_number/proof_number.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace kadoka::proof_number {

/* {"責務": "RootCandidate: 根の1候補手の証明状態。統計値は含めず、選択の同点判定に訪問回数だけを使う", "フィールド": {"numbers": "その候補手を選んだ後の子節点の pn/dn（根側視点）", "checker_confirmed": "独立 checker が証明証跡を再検証済みなら true。未検証の pn=0 / dn=0 は未確定として扱う", "visits": "同点時に優先する訪問回数（統計の補助情報。証明の正しさには使わない）"}} */
struct RootCandidate {
    ProofNumbers numbers;
    bool checker_confirmed = false;
    std::uint64_t visits = 0;
};

/* {"責務": "ProofChoiceKind: 証明情報から見た選択の結果の種類を表す", "値": {"NoCandidates": "候補が無い", "ProvenWin": "checker 確認済みの勝ち候補がある", "AllDisproven": "全候補が checker 確認済みの反証で、代替が無い", "Undecided": "確定した勝ちは無い。通常の選択規則に委ねる"}} */
enum class ProofChoiceKind {
    NoCandidates,
    ProvenWin,
    AllDisproven,
    Undecided,
};

/* {"責務": "ProofChoice: 証明情報による選択結果。勝ちが確定した時だけ index を持つ", "フィールド": {"kind": "選択の種類", "index": "確認済みの勝ち候補の添字。無ければ空", "allowed": "通常の選択規則が選んでよい候補の印。checker 確認済みの反証枝は、代替がある場合に false とする"}} */
struct ProofChoice {
    ProofChoiceKind kind = ProofChoiceKind::NoCandidates;
    std::optional<std::size_t> index;
    std::vector<bool> allowed;
};

/* {"責務": "choose_by_proof: 候補の中から、checker 確認済みの勝ちを優先して選び、確認済みの反証枝を代替がある場合は除外する", "処理": ["1: 候補が空なら NoCandidates を返す", "2: pn=0 かつ checker 確認済みの候補を勝ち候補とし、訪問回数が最大のもの（同点は添字の小さいもの）を選ぶ", "3: dn=0 かつ checker 確認済みの候補を反証枝とし、代替が無ければ全て許可する", "4: 反証枝以外が残る場合は反証枝を allowed から外す", "5: 勝ちが無ければ Undecided、全て反証なら AllDisproven を返す"], "引数": {"candidates": "根の候補手の証明状態。添字が候補の番号になる"}, "戻り値": {"choice": "証明情報による選択結果"}, "副作用": "なし", "エラー": {"std::invalid_argument": "候補の pn と dn が共に 0 の場合（証明と反証が同時に成立する不正な状態）"}, "補足": ["未確認の pn=0 は勝ちとして扱わない", "Q や N から証明数を推定しない"]} */
ProofChoice choose_by_proof(std::span<const RootCandidate> candidates);

} // namespace kadoka::proof_number
