#include "kadoka/specialty/flow_objective.hpp"

#include "kadoka/specialty/flow_state.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace kadoka::specialty {
namespace {

// 連続駒取りを正規化する基準の回数（この回数で score と confidence が上限に達する）
constexpr double kFlowFullCount = 5.0;

} // namespace

// {
//   責務: [evaluate: 候補1手を流れの観点で評価する],
//   処理: [1: episode を FlowStateV0 として読み、別種なら情報なしを返す] [2: 候補が駒取りかを移動先の駒の有無で判定する]
//         [3: 駒取りなら手番側の視点の連続回数を 5 で割り [-1,1] に収める] [4: confidence を min(1, |連続回数|/5) にする] [5: 結果を検査する],
//   引数: [candidate: 候補の文脈（before と move を使う）] [episode: 対局状態（FlowStateV0 として読む）],
//   戻り値: [result: score・confidence・metrics（capture_streak）],
//   副作用: [なし],
//   エラー: [candidate.before が空、または結果が範囲外なら invalid_argument]
// }
ObjectiveResult FlowObjective::evaluate(const CandidateContext& candidate, const EpisodeState& episode) const {
    const auto* flow = dynamic_cast<const FlowStateV0*>(&episode);
    if (flow == nullptr)
        return ObjectiveResult{0.0, 0.0, {}};
    if (candidate.before == nullptr)
        throw std::invalid_argument("candidate.before must not be null");

    const shogi::Position& before = *candidate.before;
    const bool capture = !before.at(candidate.move.to).empty();
    const double streak = static_cast<double>(flow->capture_streak);
    // 手番側の視点へ写す（先手なら streak、後手なら -streak）
    const double mover_view = before.side_to_move() == shogi::Color::Black ? streak : -streak;

    ObjectiveResult result;
    result.score = capture ? std::clamp(mover_view / kFlowFullCount, -1.0, 1.0) : 0.0;
    result.confidence = std::min(1.0, std::fabs(streak) / kFlowFullCount);
    result.metrics.push_back(Metric{"capture_streak", streak});
    validate_objective_result(result);
    return result;
}

} // namespace kadoka::specialty
