#include "kadoka/merry_slime/evidence_fusion.hpp"
#include "kadoka/merry_slime/expert_runner.hpp"
#include "kadoka/merry_slime/move_selector.hpp"

#include <iostream>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::merry_slime::BudgetPlan;
using kadoka::merry_slime::BudgetRequest;
using kadoka::merry_slime::DecisionReason;
using kadoka::merry_slime::EvidenceStatus;
using kadoka::merry_slime::ExpertCallResult;
using kadoka::merry_slime::ExpertRunner;
using kadoka::merry_slime::ExpertShare;
using kadoka::merry_slime::ExpertSpec;
using kadoka::merry_slime::FusionDecision;
using kadoka::merry_slime::FusionPolicy;
using kadoka::merry_slime::MoveSelector;
using kadoka::merry_slime::Perspective;
using kadoka::merry_slime::plan_expert_budget;
using kadoka::merry_slime::RootEvidence;
using kadoka::merry_slime::ScoreKind;
using kadoka::merry_slime::ScoreScale;
using kadoka::merry_slime::SelectionSource;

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
//   責務: [make_expert: 検証用の取消可能な専門AIの宣言を作る],
//   処理: [1: 識別子と系統と版を設定する] [2: 取消可能として返す],
//   引数: [id: 識別子],
//   戻り値: [spec: 専門AIの宣言],
//   副作用: [なし],
//   エラー: [なし]
// }
ExpertSpec make_expert(const std::string& id) {
    ExpertSpec spec;
    spec.id = id;
    spec.family = "family-" + id;
    spec.version = "v1";
    spec.cancellable = true;
    return spec;
}

// {
//   責務: [make_point: 完了した点推定の根の評価を作る],
//   処理: [1: 専門AI・手・評価値を設定する] [2: 完了・手番側視点の点推定として返す],
//   引数: [expert: 専門AIの識別子] [move: 手] [score: 評価値],
//   戻り値: [evidence: 根の評価],
//   副作用: [なし],
//   エラー: [なし]
// }
RootEvidence make_point(const std::string& expert, const std::string& move, double score) {
    RootEvidence evidence;
    evidence.expert_id = expert;
    evidence.move_usi = move;
    evidence.scale = ScoreScale::CentiPawn;
    evidence.kind = ScoreKind::Estimate;
    evidence.perspective = Perspective::SideToMove;
    evidence.score = score;
    evidence.completed_depth = 4;
    evidence.status = EvidenceStatus::Completed;
    return evidence;
}

// {
//   責務: [make_budget_plan: 2つの専門AIへ重み1:1で割り当てた予算配分を作る],
//   処理: [1: 専門AIの宣言を2つ作る] [2: 残り1000ミリ秒・1000ノードの予算で配分する],
//   引数: [なし],
//   戻り値: [plan: 予算配分],
//   副作用: [なし],
//   エラー: [配分が不正なら invalid_argument]
// }
BudgetPlan make_budget_plan() {
    const std::vector<ExpertSpec> experts{make_expert("a"), make_expert("b")};
    const std::vector<double> weights{1.0, 1.0};
    BudgetRequest request;
    request.remaining_ms = 1000.0;
    request.remaining_nodes = 1000;
    request.reserve_ms = 0.0;
    request.reserve_nodes = 0;
    return plan_expert_budget(request, experts, weights);
}

// {
//   責務: [test_runs_in_order_and_collects: 割り当ての宣言順に実行され、完了した評価だけが集まることを検証する],
//   処理: [1: 2つの専門AIを登録して実行する] [2: 記録が宣言順で両方完了することを確かめる] [3: 評価が宣言順に集まることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えば runtime_error]
// }
void test_runs_in_order_and_collects() {
    ExpertRunner runner;
    runner.register_expert(make_expert("a"), [](const ExpertShare& share) {
        ExpertCallResult result;
        result.evidences.push_back(make_point(share.expert_id, "7g7f", 30.0));
        result.elapsed_ms = 10.0;
        result.nodes_used = 100;
        return result;
    });
    runner.register_expert(make_expert("b"), [](const ExpertShare& share) {
        ExpertCallResult result;
        result.evidences.push_back(make_point(share.expert_id, "2g2f", 20.0));
        result.elapsed_ms = 10.0;
        result.nodes_used = 100;
        return result;
    });
    const auto report = runner.run(make_budget_plan());
    require(report.records.size() == 2, "runner must record every planned expert");
    require(report.records[0].expert_id == "a" && report.records[1].expert_id == "b", "records must follow plan order");
    require(report.records[0].status == EvidenceStatus::Completed &&
                report.records[1].status == EvidenceStatus::Completed,
            "both experts must complete");
    require(report.evidences.size() == 2, "completed evidences must be collected");
    require(report.evidences[0].move_usi == "7g7f" && report.evidences[1].move_usi == "2g2f",
            "evidences must follow plan order");
}

// {
//   責務: [test_timeout_drops_evidence: 時間超過の専門AIは TimedOut と記録され、その評価は採用されないことを検証する],
//   処理: [1: 割り当て時間を超える実行を登録する] [2: TimedOut で評価が無いことを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えば runtime_error]
// }
void test_timeout_drops_evidence() {
    ExpertRunner runner;
    runner.register_expert(make_expert("a"), [](const ExpertShare& share) {
        ExpertCallResult result;
        result.evidences.push_back(make_point(share.expert_id, "7g7f", 30.0));
        result.elapsed_ms = share.time_ms + 1.0;
        return result;
    });
    const auto report = runner.run(make_budget_plan());
    require(report.records[0].status == EvidenceStatus::TimedOut, "overrun must be TimedOut");
    require(report.evidences.empty(), "timed out evidence must not be collected");
}

// {
//   責務: [test_node_overrun_is_timeout: ノード数の超過が TimedOut になることを検証する],
//   処理: [1: 割り当てノード数を超える実行を登録する] [2: TimedOut で評価が無いことを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えば runtime_error]
// }
void test_node_overrun_is_timeout() {
    ExpertRunner runner;
    runner.register_expert(make_expert("a"), [](const ExpertShare& share) {
        ExpertCallResult result;
        result.evidences.push_back(make_point(share.expert_id, "7g7f", 30.0));
        result.elapsed_ms = 1.0;
        result.nodes_used = share.nodes + 1;
        return result;
    });
    const auto report = runner.run(make_budget_plan());
    require(report.records[0].status == EvidenceStatus::TimedOut, "node overrun must be TimedOut");
    require(report.evidences.empty(), "node overrun evidence must not be collected");
}

// {
//   責務: [test_exception_does_not_stop_others: 例外を送出した専門AIだけが Failed になり、他の専門AIは実行されることを検証する],
//   処理: [1: 1つ目が例外を送出し、2つ目が完了する実行を登録する] [2: 1つ目が Failed、2つ目が完了することを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えば runtime_error]
// }
void test_exception_does_not_stop_others() {
    ExpertRunner runner;
    runner.register_expert(make_expert("a"),
                           [](const ExpertShare&) -> ExpertCallResult { throw std::runtime_error("boom"); });
    runner.register_expert(make_expert("b"), [](const ExpertShare& share) {
        ExpertCallResult result;
        result.evidences.push_back(make_point(share.expert_id, "2g2f", 20.0));
        result.elapsed_ms = 1.0;
        return result;
    });
    const auto report = runner.run(make_budget_plan());
    require(report.records[0].status == EvidenceStatus::Failed, "exception must be Failed");
    require(report.records[0].reason.find("boom") != std::string::npos, "failure reason must keep the message");
    require(report.records[1].status == EvidenceStatus::Completed, "other experts must still run");
    require(report.evidences.size() == 1, "only completed evidence must be collected");
}

// {
//   責務: [test_mismatched_id_is_failed: 別の専門AIの評価を含む出力を Failed とすることを検証する],
//   処理: [1: 宣言と違う expert_id の評価を返す実行を登録する] [2: Failed で評価が無いことを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えば runtime_error]
// }
void test_mismatched_id_is_failed() {
    ExpertRunner runner;
    runner.register_expert(make_expert("a"), [](const ExpertShare&) {
        ExpertCallResult result;
        result.evidences.push_back(make_point("other", "7g7f", 30.0));
        result.elapsed_ms = 1.0;
        return result;
    });
    const auto report = runner.run(make_budget_plan());
    require(report.records[0].status == EvidenceStatus::Failed, "mismatched expert id must be Failed");
    require(report.evidences.empty(), "mismatched evidence must not be collected");
}

// {
//   責務: [test_unregistered_is_failed: 予算配分にあって登録の無い専門AIを Failed とすることを検証する],
//   処理: [1: 専門AI aだけを登録して、aとbの配分を実行する] [2: bが未登録として Failed になることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えば runtime_error]
// }
void test_unregistered_is_failed() {
    ExpertRunner runner;
    runner.register_expert(make_expert("a"), [](const ExpertShare& share) {
        ExpertCallResult result;
        result.evidences.push_back(make_point(share.expert_id, "7g7f", 30.0));
        result.elapsed_ms = 1.0;
        return result;
    });
    const auto report = runner.run(make_budget_plan());
    require(report.records[1].expert_id == "b", "unregistered expert must still be recorded");
    require(report.records[1].status == EvidenceStatus::Failed, "unregistered expert must be Failed");
    require(report.evidences.size() == 1, "registered expert must still complete");
}

// {
//   責務: [test_invalid_registration: 不正な登録（取消不可・識別子の空と重複・実行関数の空）を拒否することを検証する],
//   処理: [1: 取消不可の宣言を拒否する] [2: 識別子の空を拒否する] [3: 実行関数の空を拒否する] [4: 識別子の重複を拒否する],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えば runtime_error]
// }
void test_invalid_registration() {
    const auto noop = [](const ExpertShare&) { return ExpertCallResult{}; };
    bool thrown = false;

    thrown = false;
    try {
        ExpertSpec spec = make_expert("a");
        spec.cancellable = false;
        ExpertRunner{}.register_expert(spec, noop);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "non-cancellable expert must be rejected");

    thrown = false;
    try {
        ExpertRunner{}.register_expert(ExpertSpec{}, noop);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "empty id must be rejected");

    thrown = false;
    try {
        ExpertRunner{}.register_expert(make_expert("a"), {});
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "empty call must be rejected");

    thrown = false;
    try {
        ExpertRunner runner;
        runner.register_expert(make_expert("a"), noop);
        runner.register_expert(make_expert("a"), noop);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "duplicate id must be rejected");
}

// {
//   責務: [test_invalid_cost_and_elapsed: 費用の不正（負・非有限・空の系統と版）を登録で拒否し、使った時間の不正（負・非有限）を Failed として評価を採用しないことを検証する],
//   処理: [1: 負と非有限の費用を拒否する] [2: 空の系統と空の版を拒否する] [3: 負と非有限の使った時間を Failed とし、評価を集めないことを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えば runtime_error]
// }
void test_invalid_cost_and_elapsed() {
    const auto noop = [](const ExpertShare&) { return ExpertCallResult{}; };
    const double invalid_values[] = {-1.0, std::numeric_limits<double>::quiet_NaN(),
                                     std::numeric_limits<double>::infinity()};

    for (const double invalid : invalid_values) {
        bool thrown = false;
        try {
            ExpertSpec spec = make_expert("a");
            spec.cost_ms = invalid;
            ExpertRunner{}.register_expert(spec, noop);
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        require(thrown, "invalid cost_ms must be rejected");
    }

    bool thrown = false;
    try {
        ExpertSpec spec = make_expert("a");
        spec.family.clear();
        ExpertRunner{}.register_expert(spec, noop);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "empty family must be rejected");

    thrown = false;
    try {
        ExpertSpec spec = make_expert("a");
        spec.version.clear();
        ExpertRunner{}.register_expert(spec, noop);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "empty version must be rejected");

    for (const double invalid : invalid_values) {
        ExpertRunner runner;
        runner.register_expert(make_expert("a"), [invalid](const ExpertShare& share) {
            ExpertCallResult result;
            result.evidences.push_back(make_point(share.expert_id, "7g7f", 30.0));
            result.elapsed_ms = invalid;
            return result;
        });
        const auto report = runner.run(make_budget_plan());
        require(report.records[0].status == EvidenceStatus::Failed, "invalid elapsed time must be Failed");
        require(report.evidences.empty(), "evidence of an invalid elapsed run must not be collected");
    }
}

// {
//   責務: [test_all_failed_falls_back: 全専門AIが失敗したとき、統合と着手確定が合法手の先頭へ戻ることを検証する],
//   処理: [1: 全員が例外を送出する] [2: 空の評価で統合する] [3: 合法手の先頭が LegalFallback で選ばれることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えば runtime_error]
// }
void test_all_failed_falls_back() {
    ExpertRunner runner;
    const auto fail = [](const ExpertShare&) -> ExpertCallResult { throw std::runtime_error("fail"); };
    runner.register_expert(make_expert("a"), fail);
    runner.register_expert(make_expert("b"), fail);
    const auto report = runner.run(make_budget_plan());
    require(report.evidences.empty(), "all failed must leave no evidence");

    const std::vector<std::string> legal{"7g7f", "2g2f"};
    const std::vector<ExpertSpec> experts{make_expert("a"), make_expert("b")};
    const auto decision = kadoka::merry_slime::fuse_root_evidence(legal, experts, report.evidences, FusionPolicy{});
    require(decision.reason == DecisionReason::LegalFallback, "fusion must fall back when nothing completed");

    MoveSelector selector;
    const auto selection = selector.select(decision, legal, false);
    require(selection.move_usi.has_value() && *selection.move_usi == "7g7f", "fallback must pick the first legal move");
    require(selection.source == SelectionSource::Fusion, "fusion fallback move must be used as the decision");
    require(selection.fusion_reason == DecisionReason::LegalFallback, "fusion reason must be LegalFallback");

    // 統合の手が無い時は、合法手の先頭へ戻す（Issue #443）
    const auto first = selector.select(FusionDecision{}, legal, false);
    require(first.source == SelectionSource::FirstLegal && *first.move_usi == "7g7f",
            "without a decision move the first legal move must be used");
}

// {
//   責務: [test_selector_uses_fusion_and_records: 期限内は統合の手を使い、完了済みの手として記録することを検証する],
//   処理: [1: 統合の手を持つ結果で期限内に選ぶ] [2: Fusion と記録が残ることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えば runtime_error]
// }
void test_selector_uses_fusion_and_records() {
    FusionDecision decision;
    decision.move_usi = std::string("2g2f");
    decision.reason = DecisionReason::BestEvidence;
    const std::vector<std::string> legal{"7g7f", "2g2f"};

    MoveSelector selector;
    const auto selection = selector.select(decision, legal, false);
    require(selection.source == SelectionSource::Fusion, "in-time selection must use fusion");
    require(selection.fusion_reason == DecisionReason::BestEvidence, "fusion reason must be kept");
    require(selector.last_completed().has_value() && *selector.last_completed() == "2g2f",
            "in-time move must be recorded as last completed");
}

// {
//   責務: [test_deadline_returns_last_completed: 期限切れで完了済みの最後の手へ戻ることを検証する],
//   処理: [1: 期限内に7g7fを確定する] [2: 期限切れで別の統合結果を渡す] [3: 7g7fへ戻ることを確かめる] [4: 完了済みの記録を消すと戻る先が無くなることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えば runtime_error]
// }
void test_deadline_returns_last_completed() {
    const std::vector<std::string> legal{"7g7f", "2g2f"};
    FusionDecision first;
    first.move_usi = std::string("7g7f");
    first.reason = DecisionReason::BestEvidence;
    FusionDecision late;
    late.move_usi = std::string("2g2f");
    late.reason = DecisionReason::BestEvidence;

    MoveSelector selector;
    require(selector.select(first, legal, false).source == SelectionSource::Fusion, "in-time selection must be fusion");
    const auto selection = selector.select(late, legal, true);
    require(selection.source == SelectionSource::LastCompleted, "deadline must return the last completed move");
    require(selection.move_usi.has_value() && *selection.move_usi == "7g7f", "returned move must be 7g7f");

    selector.clear();
    require(!selector.last_completed().has_value(), "clear must forget the last completed move");
    const auto after_clear = selector.select(late, legal, true);
    require(after_clear.source == SelectionSource::Fusion, "without a record, deadline uses the fusion move");
    require(!selector.last_completed().has_value(), "a deadline result must not be recorded as completed");
}

// {
//   責務: [test_selector_rejects_illegal_and_empty: 合法手外の統合の手を拒否し、合法手が無ければ手を返さないことを検証する],
//   処理: [1: 合法手に無い手を含む統合結果を拒否する] [2: 合法手が空なら NoLegalMove を返す],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えば runtime_error]
// }
void test_selector_rejects_illegal_and_empty() {
    FusionDecision decision;
    decision.move_usi = std::string("9z9z");
    const std::vector<std::string> legal{"7g7f"};
    bool thrown = false;
    try {
        MoveSelector selector;
        static_cast<void>(selector.select(decision, legal, false));
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "illegal fusion move must be rejected");

    MoveSelector selector;
    const auto none = selector.select(FusionDecision{}, std::span<const std::string>{}, false);
    require(none.source == SelectionSource::NoLegalMove && !none.move_usi.has_value(),
            "empty legal moves must return no move");
}

} // namespace

int main() {
    try {
        test_runs_in_order_and_collects();
        test_timeout_drops_evidence();
        test_node_overrun_is_timeout();
        test_exception_does_not_stop_others();
        test_mismatched_id_is_failed();
        test_unregistered_is_failed();
        test_invalid_registration();
        test_invalid_cost_and_elapsed();
        test_all_failed_falls_back();
        test_selector_uses_fusion_and_records();
        test_deadline_returns_last_completed();
        test_selector_rejects_illegal_and_empty();
    } catch (const std::exception& error) {
        std::cerr << "merry_slime_runner_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "merry_slime_runner_test passed\n";
    return 0;
}
