#include "kadoka/proof_number/proof_selection.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::proof_number::choose_by_proof;
using kadoka::proof_number::kInfinity;
using kadoka::proof_number::ProofChoice;
using kadoka::proof_number::ProofChoiceKind;
using kadoka::proof_number::ProofNumbers;
using kadoka::proof_number::RootCandidate;

/* {"責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する", "処理": ["1: 条件が偽なら例外を送出する"], "引数": {"condition": "期待条件", "message": "失敗理由"}, "戻り値": {}, "副作用": "なし", "エラー": "期待条件が偽ならruntime_error"} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {"責務": "candidate: テスト用の候補を作る", "処理": ["1: 証明数・確認状態・訪問回数を入れる"], "引数": {"pn": "証明数", "dn": "反証数", "confirmed": "checker 確認済みか", "visits": "訪問回数"}, "戻り値": {"candidate": "候補"}, "副作用": "なし", "エラー": "なし"} */
RootCandidate candidate(std::uint32_t pn, std::uint32_t dn, bool confirmed, std::uint64_t visits = 0) {
    return RootCandidate{ProofNumbers{pn, dn}, confirmed, visits};
}

/* {"責務": "test_empty: 候補が空なら NoCandidates を返すことを確認する", "処理": ["1: 空の入力で選択を行う", "2: 種類と許可の数を確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_empty() {
    const ProofChoice choice = choose_by_proof(std::span<const RootCandidate>{});
    require(choice.kind == ProofChoiceKind::NoCandidates, "空候補は NoCandidates であるべき");
    require(!choice.index.has_value() && choice.allowed.empty(), "空候補は添字も許可も持たない");
}

/* {"責務": "test_proven_win_preferred: checker 確認済みの勝ちを、推定の訪問回数が多い他候補より優先することを確認する", "処理": ["1: 勝ち候補と訪問回数の多い未確定候補を並べる", "2: 勝ち候補が選ばれ、反証枝は除外されることを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_proven_win_preferred() {
    const std::array<RootCandidate, 3> candidates{
        candidate(5, 3, false, 1000),
        candidate(0, kInfinity, true, 1),
        candidate(kInfinity, 0, true, 999),
    };
    const ProofChoice choice = choose_by_proof(candidates);
    require(choice.kind == ProofChoiceKind::ProvenWin, "確認済みの勝ちがあれば ProvenWin であるべき");
    require(choice.index.has_value() && *choice.index == 1, "確認済みの勝ち候補を選ぶべき");
    require(choice.allowed.size() == 3 && choice.allowed[0] && choice.allowed[1] && !choice.allowed[2],
            "確認済みの反証枝は代替がある場合に除外すべき");
}

/* {"責務": "test_unconfirmed_proof_ignored: 未確認の pn=0 を勝ちとして扱わないことを確認する", "処理": ["1: 未確認の pn=0 だけを置く", "2: Undecided で、許可が全て真のままであることを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_unconfirmed_proof_ignored() {
    const std::array<RootCandidate, 2> candidates{
        candidate(0, kInfinity, false, 10),
        candidate(4, 2, false, 20),
    };
    const ProofChoice choice = choose_by_proof(candidates);
    require(choice.kind == ProofChoiceKind::Undecided, "未確認の証明は確定扱いしないべき");
    require(!choice.index.has_value(), "未確認の勝ちでは添字を返さないべき");
    require(choice.allowed.size() == 2 && choice.allowed[0] && choice.allowed[1], "未確認の候補は許可から外さないべき");
}

/* {"責務": "test_unconfirmed_disproof_ignored: 未確認の dn=0 を反証として除外しないことを確認する", "処理": ["1: 未確認の dn=0 と未確定の候補を置く", "2: 未確認の反証枝が許可されたままであることを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_unconfirmed_disproof_ignored() {
    const std::array<RootCandidate, 2> candidates{
        candidate(kInfinity, 0, false),
        candidate(3, 3, false),
    };
    const ProofChoice choice = choose_by_proof(candidates);
    require(choice.kind == ProofChoiceKind::Undecided, "未確認の反証では AllDisproven にしないべき");
    require(choice.allowed[0] && choice.allowed[1], "未確認の反証枝は許可から外さないべき");
}

/* {"責務": "test_all_disproven: 全候補が確認済みの反証なら AllDisproven とし、代替が無いので全て許可することを確認する", "処理": ["1: 全て確認済みの反証を置く", "2: AllDisproven と全許可を確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_all_disproven() {
    const std::array<RootCandidate, 2> candidates{
        candidate(kInfinity, 0, true),
        candidate(kInfinity, 0, true),
    };
    const ProofChoice choice = choose_by_proof(candidates);
    require(choice.kind == ProofChoiceKind::AllDisproven, "全て反証なら AllDisproven であるべき");
    require(!choice.index.has_value(), "全て反証では添字を返さないべき");
    require(choice.allowed[0] && choice.allowed[1], "代替が無い反証枝は許可のままであるべき");
}

/* {"責務": "test_tie: 確認済みの勝ちが同点（訪問回数が同じ）なら添字の小さい方を選ぶことを確認する", "処理": ["1: 同じ訪問回数の勝ち候補を2つ置く", "2: 添字の小さい方が選ばれることを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_tie() {
    const std::array<RootCandidate, 2> candidates{
        candidate(0, kInfinity, true, 7),
        candidate(0, kInfinity, true, 7),
    };
    const ProofChoice choice = choose_by_proof(candidates);
    require(choice.kind == ProofChoiceKind::ProvenWin && choice.index == std::optional<std::size_t>{0},
            "同点の勝ちは添字の小さい方を選ぶべき");
}

/* {"責務": "test_disproven_kept_without_alternative: 確認済みの反証枝は、未確定の代替があれば除外され、無ければ残ることを確認する", "処理": ["1: 反証枝と未確定枝を置いて除外を確認する", "2: 未確定枝を無くして全許可に戻ることを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_disproven_kept_without_alternative() {
    const std::array<RootCandidate, 2> with_alternative{
        candidate(kInfinity, 0, true),
        candidate(2, 9, false),
    };
    const ProofChoice first = choose_by_proof(with_alternative);
    require(!first.allowed[0] && first.allowed[1], "代替があれば確認済みの反証枝を除外すべき");
    require(first.kind == ProofChoiceKind::Undecided, "勝ちが無ければ Undecided であるべき");
}

/* {"責務": "test_invalid_both_zero: pn と dn が共に 0 の候補を不正として拒否することを確認する", "処理": ["1: pn=0, dn=0 の候補を置く", "2: invalid_argument が送出されることを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "例外が出なければ runtime_error"} */
void test_invalid_both_zero() {
    const std::array<RootCandidate, 2> candidates{
        candidate(1, 1, false),
        candidate(0, 0, true),
    };
    bool thrown = false;
    try {
        (void)choose_by_proof(candidates);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "pn と dn が共に 0 の候補は拒否すべき");
}

} // namespace

/* {"責務": "main: 証明情報による選択の試験を順に実行する", "処理": ["1: 各試験を呼ぶ", "2: 失敗があれば終了コードを1にする"], "引数": {}, "戻り値": {"exit_code": "成功なら0、失敗なら1"}, "副作用": "標準出力と標準エラーへ結果を書く", "エラー": "試験の例外は捕捉して報告する"} */
int main() {
    try {
        test_empty();
        test_proven_win_preferred();
        test_unconfirmed_proof_ignored();
        test_unconfirmed_disproof_ignored();
        test_all_disproven();
        test_tie();
        test_disproven_kept_without_alternative();
        test_invalid_both_zero();
    } catch (const std::exception& error) {
        std::cerr << "proof_selection_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "proof_selection_test passed\n";
    return 0;
}
