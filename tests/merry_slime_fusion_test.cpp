#include "kadoka/merry_slime/evidence_fusion.hpp"

#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::merry_slime::CandidateClass;
using kadoka::merry_slime::DecisionReason;
using kadoka::merry_slime::EvidenceStatus;
using kadoka::merry_slime::ExpertSpec;
using kadoka::merry_slime::fuse_root_evidence;
using kadoka::merry_slime::FusionDecision;
using kadoka::merry_slime::FusionPolicy;
using kadoka::merry_slime::Perspective;
using kadoka::merry_slime::ProofCheck;
using kadoka::merry_slime::ProofClaim;
using kadoka::merry_slime::RejectReason;
using kadoka::merry_slime::RootEvidence;
using kadoka::merry_slime::ScoreKind;
using kadoka::merry_slime::ScoreScale;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [make_expert: 検証用の専門AIの宣言を作る],
//   処理: [1: 識別子と系統を設定する] [2: 証明能力を設定する],
//   引数: [id: 識別子] [family: 系統] [supports_proof: 証明能力],
//   戻り値: [spec: 専門AIの宣言],
//   副作用: [なし],
//   エラー: [なし]
// }
ExpertSpec make_expert(const std::string& id, const std::string& family, const bool supports_proof) {
    ExpertSpec spec;
    spec.id = id;
    spec.family = family;
    spec.version = "v1";
    spec.provenance = "test";
    spec.supports_proof = supports_proof;
    return spec;
}

// {
//   責務: [make_point: 完了した点推定の証拠を作る],
//   処理: [1: 専門AI・手・評価値・深さを設定する],
//   引数: [expert: 専門AI] [move: 候補手] [score: 評価値（手番側視点のcp）] [depth: 完了深さ],
//   戻り値: [evidence: 根の評価],
//   副作用: [なし],
//   エラー: [なし]
// }
RootEvidence make_point(const std::string& expert, const std::string& move, const double score, const int depth) {
    RootEvidence e;
    e.expert_id = expert;
    e.move_usi = move;
    e.score = score;
    e.completed_depth = depth;
    return e;
}

// {
//   責務: [legal: 検証用の合法手列を作る],
//   処理: [1: 3手の合法手を返す],
//   引数: [],
//   戻り値: [moves: 合法手のUSI列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<std::string> legal() {
    return {"7g7f", "2g2f", "6i7h"};
}

// {
//   責務: [test_point_best: 点推定の最大を選ぶ],
//   処理: [1: 評価値が最大の手を選ぶ],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [失敗時 runtime_error]
// }
void test_point_best() {
    const auto moves = legal();
    const std::vector<ExpertSpec> experts{make_expert("ab", "alpha_beta", false), make_expert("mcts", "mcts", false)};
    const std::vector<RootEvidence> evidences{make_point("ab", "2g2f", 30.0, 8), make_point("mcts", "7g7f", 10.0, 8)};
    const FusionDecision d = fuse_root_evidence(moves, experts, evidences, FusionPolicy{});
    require(d.move_usi.has_value() && *d.move_usi == "2g2f", "point best must select the highest score");
    require(d.reason == DecisionReason::BestEvidence, "point best reason");
}

// {
//   責務: [test_same_family_counts_once: 同系統の点推定は深さが最大の1票にまとめる],
//   処理: [1: 同系統の浅い証拠を大量に入れても、深い1票の値のまま]
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [失敗時 runtime_error]
// }
void test_same_family_counts_once() {
    const auto moves = legal();
    const std::vector<ExpertSpec> experts{make_expert("a1", "shared", false), make_expert("a2", "shared", false),
                                          make_expert("b", "other", false)};
    const std::vector<RootEvidence> evidences{make_point("a1", "7g7f", -100.0, 12), make_point("a2", "7g7f", -100.0, 4),
                                              make_point("a2", "7g7f", -100.0, 4), make_point("b", "2g2f", 0.0, 8)};
    const FusionDecision d = fuse_root_evidence(moves, experts, evidences, FusionPolicy{});
    // 7g7f は shared 系統の深さ12の1票（-100）のみ。2g2f は other の0。
    require(d.move_usi.has_value() && *d.move_usi == "2g2f", "same family must count once");
}

// {
//   責務: [test_verified_proof_beats_estimate: 検証済みの勝ちは、評価値が大きい推定より優先する],
//   処理: [1: 推定が高い手と検証済み勝ちの手を比べる]
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [失敗時 runtime_error]
// }
void test_verified_proof_beats_estimate() {
    const auto moves = legal();
    const std::vector<ExpertSpec> experts{make_expert("prover", "proof", true), make_expert("ab", "alpha_beta", false)};
    RootEvidence win = make_point("prover", "6i7h", 1.0, 20);
    win.kind = ScoreKind::Exact;
    win.claim = ProofClaim::Win;
    win.check = ProofCheck::Verified;
    const std::vector<RootEvidence> evidences{make_point("ab", "2g2f", 900.0, 10), win};
    const FusionDecision d = fuse_root_evidence(moves, experts, evidences, FusionPolicy{});
    require(d.move_usi.has_value() && *d.move_usi == "6i7h", "verified proof must win");
    require(d.reason == DecisionReason::ProvenWin, "proof reason");
}

// {
//   責務: [test_refuted_win_is_not_proof: 反証された勝ちは証明として扱わず、評価値として残す],
//   処理: [1: 反証された勝ち主張を入れ、証明優先が起きないことを確かめる]
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [失敗時 runtime_error]
// }
void test_refuted_win_is_not_proof() {
    const auto moves = legal();
    const std::vector<ExpertSpec> experts{make_expert("prover", "proof", true), make_expert("ab", "alpha_beta", false)};
    RootEvidence refuted = make_point("prover", "6i7h", 1.0, 20);
    refuted.kind = ScoreKind::Exact;
    refuted.claim = ProofClaim::Win;
    refuted.check = ProofCheck::Refuted;
    const std::vector<RootEvidence> evidences{make_point("ab", "2g2f", 50.0, 10), refuted};
    const FusionDecision d = fuse_root_evidence(moves, experts, evidences, FusionPolicy{});
    require(d.move_usi.has_value() && *d.move_usi == "2g2f", "refuted win must not be treated as proof");
    require(d.reason == DecisionReason::BestEvidence, "refuted reason");
}

// {
//   責務: [test_contradictory_proof: 同じ手に検証済みの勝ちと負けがあれば証明を無効にする],
//   処理: [1: 勝ちと負けの証明を同じ手に入れる] [2: 矛盾を示す印が付き、証明の区分にならないことを確かめる]
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [失敗時 runtime_error]
// }
void test_contradictory_proof() {
    const auto moves = legal();
    const std::vector<ExpertSpec> experts{make_expert("p1", "proof", true), make_expert("p2", "proof2", true),
                                          make_expert("ab", "alpha_beta", false)};
    RootEvidence win = make_point("p1", "6i7h", 1.0, 20);
    win.kind = ScoreKind::Exact;
    win.claim = ProofClaim::Win;
    win.check = ProofCheck::Verified;
    RootEvidence loss = make_point("p2", "6i7h", -1.0, 20);
    loss.kind = ScoreKind::Exact;
    loss.claim = ProofClaim::Loss;
    loss.check = ProofCheck::Verified;
    const std::vector<RootEvidence> evidences{win, loss, make_point("ab", "2g2f", 5.0, 10)};
    const FusionDecision d = fuse_root_evidence(moves, experts, evidences, FusionPolicy{});
    require(d.move_usi.has_value() && *d.move_usi == "2g2f", "contradictory proof must not be trusted");
    require(d.reason == DecisionReason::BestEvidence, "contradictory reason");
    bool flagged = false;
    for (const auto& a : d.assessments)
        flagged = flagged || (a.move_usi == "6i7h" && a.proof_conflict);
    require(flagged, "contradiction must be flagged on the move");
}

// {
//   責務: [test_bound_is_not_point: 下界と上界を点推定として扱わない],
//   処理: [1: 下界だけの手は点推定の手より下、上界だけの手は証拠なしより下になることを確かめる]
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [失敗時 runtime_error]
// }
void test_bound_is_not_point() {
    const auto moves = legal();
    const std::vector<ExpertSpec> experts{make_expert("ab", "alpha_beta", false), make_expert("x", "x", false)};
    RootEvidence lower = make_point("ab", "7g7f", 500.0, 10);
    lower.kind = ScoreKind::LowerBound;
    RootEvidence upper = make_point("x", "2g2f", -500.0, 10);
    upper.kind = ScoreKind::UpperBound;
    const std::vector<RootEvidence> evidences{lower, upper, make_point("x", "6i7h", -10.0, 10)};
    const FusionDecision d = fuse_root_evidence(moves, experts, evidences, FusionPolicy{});
    require(d.move_usi.has_value() && *d.move_usi == "6i7h", "point must outrank lower bound only");
    require(d.reason == DecisionReason::BestEvidence, "bound reason");

    // 上界だけの手は、証拠のない手より下に扱う。
    const std::vector<RootEvidence> upper_only{upper};
    const FusionDecision u = fuse_root_evidence(moves, experts, upper_only, FusionPolicy{});
    require(u.move_usi.has_value() && *u.move_usi == "7g7f", "upper-only must rank below no-evidence");
}

// {
//   責務: [test_opponent_perspective: 相手視点の評価は符号と境界の向きを反転して手番側へ揃える],
//   処理: [1: 相手視点の負けの点数を手番側の勝ちとして比べる] [2: 相手視点の下界が上界として扱われることを確かめる]
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [失敗時 runtime_error]
// }
void test_opponent_perspective() {
    const auto moves = legal();
    const std::vector<ExpertSpec> experts{make_expert("ab", "alpha_beta", false), make_expert("x", "x", false)};
    RootEvidence opp = make_point("ab", "7g7f", -200.0, 10);
    opp.perspective = Perspective::Opponent;
    const std::vector<RootEvidence> evidences{opp, make_point("x", "2g2f", 10.0, 10)};
    const FusionDecision d = fuse_root_evidence(moves, experts, evidences, FusionPolicy{});
    require(d.move_usi.has_value() && *d.move_usi == "7g7f", "opponent -200 must be +200 for side to move");

    // 相手視点の下界は、手番側から見ると上界になる。点推定が無ければ下界より上界の方が悪い。
    RootEvidence opp_lower = make_point("ab", "7g7f", 300.0, 10);
    opp_lower.kind = ScoreKind::LowerBound;
    opp_lower.perspective = Perspective::Opponent;
    const std::vector<RootEvidence> only_flip{opp_lower};
    const FusionDecision f = fuse_root_evidence(moves, experts, only_flip, FusionPolicy{});
    require(f.assessments[0].candidate_class == CandidateClass::UpperBoundOnly, "flipped lower must be upper");
    require(f.assessments[0].value == -300.0, "flipped value sign");
}

// {
//   責務: [test_proven_loss_is_last: 検証済みの負けは証拠なしの手より下になる],
//   処理: [1: 負けの証明がある手と証拠なしの手を比べる]
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [失敗時 runtime_error]
// }
void test_proven_loss_is_last() {
    const auto moves = legal();
    const std::vector<ExpertSpec> experts{make_expert("prover", "proof", true)};
    RootEvidence loss = make_point("prover", "7g7f", 0.0, 30);
    loss.kind = ScoreKind::Exact;
    loss.claim = ProofClaim::Loss;
    loss.check = ProofCheck::Verified;
    const FusionDecision d = fuse_root_evidence(moves, experts, std::vector<RootEvidence>{loss}, FusionPolicy{});
    require(d.move_usi.has_value() && *d.move_usi == "2g2f", "no-evidence move must outrank proven loss");
    require(d.reason == DecisionReason::LegalFallback, "fallback reason");

    const std::vector<std::string> one{"7g7f"};
    const FusionDecision only = fuse_root_evidence(one, experts, std::vector<RootEvidence>{loss}, FusionPolicy{});
    require(only.reason == DecisionReason::ProvenLossOnly, "all proven loss reason");
}

// {
//   責務: [test_timeout_and_mixed_scale: 時間切れ・異尺度・未知の専門AI・不正な手は統合から外し、理由を残す],
//   処理: [1: 各種の不正な証拠を入れる] [2: 有効な証拠だけで決まり、外した理由が記録されることを確かめる]
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [失敗時 runtime_error]
// }
void test_timeout_and_mixed_scale() {
    const auto moves = legal();
    const std::vector<ExpertSpec> experts{make_expert("ab", "alpha_beta", false)};
    RootEvidence timed_out = make_point("ab", "7g7f", 9999.0, 3);
    timed_out.status = EvidenceStatus::TimedOut;
    RootEvidence wdl = make_point("ab", "7g7f", 0.9, 3);
    wdl.scale = ScoreScale::WinDrawLoss;
    RootEvidence unknown = make_point("ghost", "7g7f", 9999.0, 3);
    RootEvidence illegal = make_point("ab", "1a1b", 9999.0, 3);
    RootEvidence nan_score = make_point("ab", "7g7f", std::numeric_limits<double>::quiet_NaN(), 3);
    RootEvidence valid = make_point("ab", "2g2f", 12.0, 3);
    const std::vector<RootEvidence> evidences{timed_out, wdl, unknown, illegal, nan_score, valid};
    const FusionDecision d = fuse_root_evidence(moves, experts, evidences, FusionPolicy{});
    require(d.move_usi.has_value() && *d.move_usi == "2g2f", "only valid evidence must be used");
    require(d.rejected.size() == 5, "five evidences must be rejected");
    require(d.rejected[0].reason == RejectReason::NotCompleted, "timeout reason");
    require(d.rejected[1].reason == RejectReason::ScaleMismatch, "scale reason");
    require(d.rejected[2].reason == RejectReason::UnknownExpert, "unknown expert reason");
    require(d.rejected[3].reason == RejectReason::IllegalMove, "illegal move reason");
    require(d.rejected[4].reason == RejectReason::NonFiniteScore, "non-finite reason");
}

// {
//   責務: [test_all_failed_falls_back: 全専門AIが失敗しても合法手へ戻し、合法手が無ければ空を返す],
//   処理: [1: 証拠なしで先頭の合法手へ戻る] [2: 合法手が空なら NoLegalMove を返す]
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [失敗時 runtime_error]
// }
void test_all_failed_falls_back() {
    const auto moves = legal();
    const std::vector<ExpertSpec> experts{make_expert("ab", "alpha_beta", false)};
    RootEvidence failed = make_point("ab", "2g2f", 0.0, 0);
    failed.status = EvidenceStatus::Failed;
    const FusionDecision d = fuse_root_evidence(moves, experts, std::vector<RootEvidence>{failed}, FusionPolicy{});
    require(d.move_usi.has_value() && *d.move_usi == "7g7f", "fallback must be first legal move");
    require(d.reason == DecisionReason::LegalFallback, "fallback reason");

    const std::vector<std::string> none;
    const FusionDecision empty = fuse_root_evidence(none, experts, std::vector<RootEvidence>{}, FusionPolicy{});
    require(!empty.move_usi.has_value(), "no legal move must give no move");
    require(empty.reason == DecisionReason::NoLegalMove, "no legal move reason");
}

// {
//   責務: [test_deterministic: 同じ入力は同じ結果を返し、同点は入力順で先の手を選ぶ],
//   処理: [1: 同点の2手を入れて2回統合する] [2: 先の手が選ばれ、両回とも同じになることを確かめる]
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [失敗時 runtime_error]
// }
void test_deterministic() {
    const auto moves = legal();
    const std::vector<ExpertSpec> experts{make_expert("ab", "alpha_beta", false), make_expert("x", "x", false)};
    const std::vector<RootEvidence> evidences{make_point("ab", "2g2f", 7.0, 5), make_point("x", "7g7f", 7.0, 5)};
    const FusionDecision first = fuse_root_evidence(moves, experts, evidences, FusionPolicy{});
    const FusionDecision second = fuse_root_evidence(moves, experts, evidences, FusionPolicy{});
    require(first.move_usi == second.move_usi, "repeat must be identical");
    require(first.move_usi.has_value() && *first.move_usi == "7g7f", "tie must keep the earlier legal move");
}

// {
//   責務: [test_invalid_inputs: 不正な宣言と合法手の重複・空欄・負の深さを例外で拒否する],
//   処理: [1: 宣言の識別子の重複、取消不可、合法手の重複、空欄、負の深さを入れて例外を確かめる]
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [失敗時 runtime_error]
// }
void test_invalid_inputs() {
    const auto moves = legal();
    const std::vector<ExpertSpec> dup{make_expert("ab", "a", false), make_expert("ab", "b", false)};
    bool thrown = false;
    try {
        [[maybe_unused]] const auto result =
            fuse_root_evidence(moves, dup, std::vector<RootEvidence>{}, FusionPolicy{});
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "duplicate expert id must throw");

    ExpertSpec no_cancel = make_expert("nc", "n", false);
    no_cancel.cancellable = false;
    thrown = false;
    try {
        [[maybe_unused]] const auto result =
            fuse_root_evidence(moves, std::vector<ExpertSpec>{no_cancel}, std::vector<RootEvidence>{}, FusionPolicy{});
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "non-cancellable expert must throw");

    const std::vector<std::string> dup_moves{"7g7f", "7g7f"};
    thrown = false;
    try {
        [[maybe_unused]] const auto result =
            fuse_root_evidence(dup_moves, std::vector<ExpertSpec>{}, std::vector<RootEvidence>{}, FusionPolicy{});
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "duplicate legal move must throw");

    const std::vector<ExpertSpec> ok{make_expert("ab", "a", false)};
    RootEvidence negative = make_point("ab", "7g7f", 1.0, -1);
    thrown = false;
    try {
        [[maybe_unused]] const auto result =
            fuse_root_evidence(moves, ok, std::vector<RootEvidence>{negative}, FusionPolicy{});
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "negative depth must throw");
}

// {
//   責務: [test_evidence_metadata: 読み筋・ノード数・時間が統合を通り、読み筋の先頭と経過時間の不正、出自の空を拒否することを検証する],
//   処理: [1: 正しい読み筋と時間を持つ証拠が受理され、選ばれることを確かめる] [2: 読み筋の先頭が候補手と違う場合に拒否することを確かめる] [3: 経過時間が負・非有限の場合に拒否することを確かめる] [4: 出自が空の宣言を拒否することを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [失敗時は例外で終了する],
//   エラー: [検証が外れた場合は例外で終了する]
// }
void test_evidence_metadata() {
    const auto moves = legal();
    const std::vector<ExpertSpec> ok{make_expert("ab", "a", false)};

    RootEvidence good = make_point("ab", "7g7f", 30.0, 8);
    good.pv = {"7g7f", "3c3d"};
    good.nodes = 1000;
    good.elapsed_ms = 12.5;
    const auto decision = fuse_root_evidence(moves, ok, std::vector<RootEvidence>{good}, FusionPolicy{});
    require(decision.move_usi.has_value() && *decision.move_usi == "7g7f", "evidence with pv must be accepted");

    auto expect_throw = [&](const RootEvidence& evidence, const std::vector<ExpertSpec>& experts, const char* message) {
        bool thrown = false;
        try {
            [[maybe_unused]] const auto result =
                fuse_root_evidence(moves, experts, std::vector<RootEvidence>{evidence}, FusionPolicy{});
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        require(thrown, message);
    };

    RootEvidence other_pv = good;
    other_pv.pv = {"2g2f", "3c3d"};
    expect_throw(other_pv, ok, "pv must start with the root move");

    RootEvidence empty_pv_move = good;
    empty_pv_move.pv = {"7g7f", ""};
    expect_throw(empty_pv_move, ok, "empty pv move must throw");

    RootEvidence negative_time = good;
    negative_time.elapsed_ms = -1.0;
    expect_throw(negative_time, ok, "negative elapsed_ms must throw");

    RootEvidence infinite_time = good;
    infinite_time.elapsed_ms = std::numeric_limits<double>::infinity();
    expect_throw(infinite_time, ok, "non-finite elapsed_ms must throw");

    ExpertSpec no_provenance = make_expert("ab", "a", false);
    no_provenance.provenance.clear();
    expect_throw(good, std::vector<ExpertSpec>{no_provenance}, "empty provenance must throw");
}

} // namespace

int main() {
    try {
        test_point_best();
        test_same_family_counts_once();
        test_verified_proof_beats_estimate();
        test_refuted_win_is_not_proof();
        test_contradictory_proof();
        test_bound_is_not_point();
        test_opponent_perspective();
        test_proven_loss_is_last();
        test_timeout_and_mixed_scale();
        test_all_failed_falls_back();
        test_deterministic();
        test_invalid_inputs();
        test_evidence_metadata();
    } catch (const std::exception& error) {
        std::cerr << "merry_slime_fusion_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "merry_slime_fusion_test passed\n";
    return 0;
}
