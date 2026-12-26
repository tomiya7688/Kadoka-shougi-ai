#include "kadoka/expert_connection/expert_connection.hpp"
#include "kadoka/expert_connection/yukimura_adapter.hpp"
#include "kadoka/position.hpp"
#include "kadoka/usi.hpp"
#include "kadoka/yukimura/expert.hpp"
#include "kadoka/yukimura/yukimura.hpp"

#include <chrono>
#include <cstdint>
#include <iostream>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::expert_connection::Bound;
using kadoka::expert_connection::FusionStatus;
using kadoka::expert_connection::RootEvidence;
using kadoka::expert_connection::ScoreScale;
using kadoka::expert_connection::StopReason;
using kadoka::shogi::Position;
using kadoka::yukimura::YukiExpert;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [make_mock_evidence: 試験用の別 expert の根の証拠を作る（異尺度の検証用）],
//   処理: [1: 指定の尺度・根手・評価値で完了した証拠を作る],
//   引数: [scale: 評価値の尺度] [move: 根手（USI）],
//   戻り値: [item: 試験用の根の証拠],
//   副作用: [なし],
//   エラー: [なし]
// }
RootEvidence make_mock_evidence(const ScoreScale scale, const std::string& move) {
    RootEvidence item;
    item.expert_id = "mock";
    item.move = move;
    item.scale = scale;
    item.bound = Bound::Exact;
    item.score = scale == ScoreScale::WinRate ? 0.5 : 10.0;
    item.completed_depth = 3;
    item.nodes = 100;
    item.stop = StopReason::Completed;
    item.fallback = false;
    item.model_version = "mock";
    return item;
}

// {
//   責務: [test_yukimura_evidence_is_legal: 実際の YukiExpert から作った根の証拠が、規則どおりの形と合法手を持つことを検証する],
//   処理: [1: 乱数の重みの YukiExpert で startpos の1手を作る] [2: 種別・尺度・版・停止理由を確かめる] [3: 根手が合法手として解釈できることを確かめる],
//   エラー: [条件が違えば runtime_error]
// }
void test_yukimura_evidence_is_legal() {
    const auto network = kadoka::yukimura::make_random_network(5);
    const YukiExpert expert(network);
    const Position position = Position::startpos();

    const RootEvidence item = kadoka::expert_connection::make_yukimura_root_evidence(expert, position, 1);
    require(item.expert_id == "yukimura", "expert_id must be yukimura #305");
    require(item.stop == StopReason::Completed || item.stop == StopReason::Deadline,
            "a searched evidence must be Completed or Deadline");
    require(item.bound == Bound::Estimate, "NNUE evaluation must be Estimate, not Exact");
    require(item.scale == ScoreScale::Centipawn, "scale must be Centipawn (#518 provisional)");
    require(item.model_version == "1", "model_version must be the network version #305");
    require(!item.fallback, "yukimura evidence is not a fallback");
    require(!item.move.empty(), "a searched evidence must have a root move");
    require(kadoka::shogi::move_from_usi(position, item.move).has_value(),
            "root move must be a legal move from startpos");
}

// {
//   責務: [test_zero_budget_is_failed: 予算が 0 以下の時は探索せず、失敗の根の証拠を返すことを検証する],
//   処理: [1: 予算 0 で根の証拠を作る] [2: 停止理由が Failed で根手が空であることを確かめる],
//   エラー: [条件が違えば runtime_error]
// }
void test_zero_budget_is_failed() {
    const auto network = kadoka::yukimura::make_random_network(3);
    const YukiExpert expert(network);
    const RootEvidence item = kadoka::expert_connection::make_yukimura_root_evidence(expert, Position::startpos(), 0);
    require(item.stop == StopReason::Failed, "zero budget must be Failed");
    require(item.move.empty(), "failed evidence must have no move");
}

// {
//   責務: [test_fusion_excludes_failed_and_rejects_mixed_scale: 失敗した YukiExpert の証拠を外し、異尺度の証拠と混ぜないことを検証する],
//   処理: [1: 成功した YukiExpert と失敗した YukiExpert を統合し、成功の証拠が採用されることを確かめる]
//   [2: 尺度の違う別 expert の証拠と混ぜると MixedScale になることを確かめる] [3: 全部失敗なら AllFailed になることを確かめる],
//   エラー: [条件が違えば runtime_error]
// }
void test_fusion_excludes_failed_and_rejects_mixed_scale() {
    const auto network = kadoka::yukimura::make_random_network(7);
    const YukiExpert expert(network);
    const Position position = Position::startpos();
    const RootEvidence searched = kadoka::expert_connection::make_yukimura_root_evidence(expert, position, 1);
    const RootEvidence failed = kadoka::expert_connection::make_yukimura_root_evidence(expert, position, 0);

    const std::vector<RootEvidence> with_failed{failed, searched};
    const auto adopted = kadoka::expert_connection::fuse_root_evidence(with_failed);
    require(adopted.status == FusionStatus::Adopted, "a searched yukimura evidence must be adopted");
    require(adopted.chosen.has_value() && adopted.chosen->move == searched.move,
            "the failed evidence must not be chosen");

    const RootEvidence win_rate = make_mock_evidence(ScoreScale::WinRate, searched.move);
    const std::vector<RootEvidence> mixed{searched, win_rate};
    const auto mixed_result = kadoka::expert_connection::fuse_root_evidence(mixed);
    require(mixed_result.status == FusionStatus::MixedScale, "different scales must not be fused");

    const std::vector<RootEvidence> all_failed{failed, failed};
    const auto all_result = kadoka::expert_connection::fuse_root_evidence(all_failed);
    require(all_result.status == FusionStatus::AllFailed, "all failed experts must give AllFailed");
}

// {
//   責務: [test_budget_to_yukimura_evidence: 予算配分から SearchLimits までの経路が YukiExpert の証拠に繋がることを検証する],
//   処理: [1: 残り 1000ms を1つの expert に割り当てる] [2: 割当時間で YukiExpert に探索させる] [3: 完了か期限切れの証拠になることを確かめる],
//   エラー: [条件が違えば runtime_error]
// }
void test_budget_to_yukimura_evidence() {
    using kadoka::expert_connection::BudgetInput;
    using kadoka::expert_connection::plan_budget;
    const auto plan = plan_budget(BudgetInput{std::chrono::milliseconds(1000), std::nullopt, 1});
    require(plan.experts.size() == 1, "one expert must receive one budget");
    const auto limits = kadoka::expert_connection::to_search_limits(plan.experts.front());
    require(limits.time_limit.has_value(), "time limit must be set from the budget");

    const auto network = kadoka::yukimura::make_random_network(9);
    const YukiExpert expert(network);
    const auto budget_ms = plan.experts.front().time.count();
    require(budget_ms > 0, "budget must be positive");
    const RootEvidence item =
        kadoka::expert_connection::make_yukimura_root_evidence(expert, Position::startpos(), budget_ms);
    require(item.stop == StopReason::Completed || item.stop == StopReason::Deadline,
            "a budgeted search must be Completed or Deadline");
}

} // namespace

int main() {
    try {
        test_yukimura_evidence_is_legal();
        test_zero_budget_is_failed();
        test_fusion_excludes_failed_and_rejects_mixed_scale();
        test_budget_to_yukimura_evidence();
    } catch (const std::exception& error) {
        std::cerr << "expert_yukimura_adapter_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "expert_yukimura_adapter_test passed\n";
    return 0;
}
