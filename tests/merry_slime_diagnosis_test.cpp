#include "kadoka/merry_slime/position_diagnosis.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::merry_slime::BudgetRequest;
using kadoka::merry_slime::diagnose_position;
using kadoka::merry_slime::EvidenceStatus;
using kadoka::merry_slime::Perspective;
using kadoka::merry_slime::ProofCheck;
using kadoka::merry_slime::ProofClaim;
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
//   責務: [make_budget: 残り時間・予約を指定した予算要求を作る],
//   処理: [1: 残り1000ミリ秒・1000ノードを設定する] [2: 予約を設定して返す],
//   引数: [reserve_ms: 予約時間],
//   戻り値: [budget: 予算要求],
//   副作用: [なし],
//   エラー: [なし]
// }
BudgetRequest make_budget(double reserve_ms) {
    BudgetRequest budget;
    budget.remaining_ms = 1000.0;
    budget.remaining_nodes = 1000;
    budget.reserve_ms = reserve_ms;
    budget.reserve_nodes = 0;
    return budget;
}

// {
//   責務: [make_point: 完了した点推定の根の評価を作る],
//   処理: [1: 手・評価値・視点・深さを設定する] [2: 完了した評価として返す],
//   引数: [move: 手] [score: 評価値] [perspective: 視点] [depth: 完了深さ],
//   戻り値: [evidence: 根の評価],
//   副作用: [なし],
//   エラー: [なし]
// }
RootEvidence make_point(const std::string& move, double score, Perspective perspective, int depth) {
    RootEvidence evidence;
    evidence.expert_id = "a";
    evidence.move_usi = move;
    evidence.scale = ScoreScale::CentiPawn;
    evidence.kind = ScoreKind::Estimate;
    evidence.perspective = perspective;
    evidence.score = score;
    evidence.completed_depth = depth;
    evidence.status = EvidenceStatus::Completed;
    return evidence;
}

// {
//   責務: [test_forced_and_available_time: 合法手が1手以下なら forced となり、利用可能時間は残りから予約を引いた値になることを検証する],
//   処理: [1: 合法手1手で診断する] [2: forced と利用可能時間を確かめる] [3: 合法手3手では forced でないことを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えば runtime_error]
// }
void test_forced_and_available_time() {
    const std::vector<std::string> one{"7g7f"};
    const auto single =
        diagnose_position(one, std::span<const RootEvidence>{}, make_budget(200.0), ScoreScale::CentiPawn);
    require(single.forced && single.legal_move_count == 1, "one legal move must be forced");
    require(std::abs(single.available_ms - 800.0) < 1e-9, "available time must exclude the reserve");
    require(!single.top_gap.has_value() && !single.proof_found, "no evidence means no gap and no proof");

    const std::vector<std::string> three{"7g7f", "2g2f", "6g6f"};
    const auto many =
        diagnose_position(three, std::span<const RootEvidence>{}, make_budget(0.0), ScoreScale::CentiPawn);
    require(!many.forced && many.legal_move_count == 3, "three legal moves must not be forced");
}

// {
//   責務: [test_top_gap_uses_side_to_move: 相手視点の点推定の符号を反転して上位差を求めることを検証する],
//   処理: [1: 手番側視点の30と、相手視点の-50（手番側から見て50）を与える] [2: 上位差が20（50と30の差）であることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えば runtime_error]
// }
void test_top_gap_uses_side_to_move() {
    const std::vector<std::string> legal{"7g7f", "2g2f"};
    const std::vector<RootEvidence> evidences{
        make_point("7g7f", 30.0, Perspective::SideToMove, 4),
        make_point("2g2f", -50.0, Perspective::Opponent, 4),
    };
    const auto diagnosis = diagnose_position(legal, evidences, make_budget(0.0), ScoreScale::CentiPawn);
    require(diagnosis.top_gap.has_value(), "two point moves must give a gap");
    require(std::abs(*diagnosis.top_gap - 20.0) < 1e-9, "gap must use side-to-move values");
}

// {
//   責務: [test_deepest_point_per_move: 同じ手の点推定は完了深さが最大のものだけを使うことを検証する],
//   処理: [1: 同じ手に浅い値と深い値を与える] [2: 深い値だけが使われ、点推定が1手分であれば上位差は無いことを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えば runtime_error]
// }
void test_deepest_point_per_move() {
    const std::vector<std::string> legal{"7g7f", "2g2f"};
    const std::vector<RootEvidence> evidences{
        make_point("7g7f", 10.0, Perspective::SideToMove, 2),
        make_point("7g7f", 40.0, Perspective::SideToMove, 6),
    };
    const auto diagnosis = diagnose_position(legal, evidences, make_budget(0.0), ScoreScale::CentiPawn);
    require(!diagnosis.top_gap.has_value(), "one move with points must not give a gap");
}

// {
//   責務: [test_proof_and_scale: 検証済みの証明の有無を求め、基準と違う尺度・非有限値・境界を点推定に使わないことを検証する],
//   処理: [1: 検証済みの勝ちを含めると proof_found になる] [2: 異尺度・非有限・下界の評価は上位差に使わないことを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えば runtime_error]
// }
void test_proof_and_scale() {
    const std::vector<std::string> legal{"7g7f", "2g2f", "6g6f"};
    RootEvidence proof = make_point("7g7f", 10.0, Perspective::SideToMove, 4);
    proof.kind = ScoreKind::Exact;
    proof.claim = ProofClaim::Win;
    proof.check = ProofCheck::Verified;

    RootEvidence wdl = make_point("2g2f", 90.0, Perspective::SideToMove, 4);
    wdl.scale = ScoreScale::WinDrawLoss;

    RootEvidence broken = make_point("6g6f", std::numeric_limits<double>::quiet_NaN(), Perspective::SideToMove, 4);

    RootEvidence bound = make_point("6g6f", 70.0, Perspective::SideToMove, 9);
    bound.kind = ScoreKind::LowerBound;

    const std::vector<RootEvidence> evidences{proof, wdl, broken, bound};
    const auto diagnosis = diagnose_position(legal, evidences, make_budget(0.0), ScoreScale::CentiPawn);
    require(diagnosis.proof_found, "verified proof must be reported");
    require(!diagnosis.top_gap.has_value(), "only one usable point move must not give a gap");
}

// {
//   責務: [test_invalid_inputs: 合法手の空欄・重複、予約超過、負の時間を拒否することを検証する],
//   処理: [1: 合法手の重複を拒否する] [2: 合法手の空欄を拒否する] [3: 予約超過を拒否する] [4: 負の残り時間を拒否する],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えば runtime_error]
// }
void test_invalid_inputs() {
    const auto rejects = [](const std::vector<std::string>& legal, const BudgetRequest& budget) {
        try {
            static_cast<void>(diagnose_position(legal, std::span<const RootEvidence>{}, budget, ScoreScale::CentiPawn));
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    require(rejects({"7g7f", "7g7f"}, make_budget(0.0)), "duplicate legal moves must be rejected");
    require(rejects({"7g7f", ""}, make_budget(0.0)), "empty legal move must be rejected");
    require(rejects({"7g7f"}, make_budget(1001.0)), "reserve above remaining must be rejected");
    BudgetRequest negative = make_budget(0.0);
    negative.remaining_ms = -1.0;
    require(rejects({"7g7f"}, negative), "negative remaining time must be rejected");
}

} // namespace

int main() {
    try {
        test_forced_and_available_time();
        test_top_gap_uses_side_to_move();
        test_deepest_point_per_move();
        test_proof_and_scale();
        test_invalid_inputs();
    } catch (const std::exception& error) {
        std::cerr << "merry_slime_diagnosis_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "merry_slime_diagnosis_test passed\n";
    return 0;
}
