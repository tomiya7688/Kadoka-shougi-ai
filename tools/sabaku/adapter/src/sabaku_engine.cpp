#include "kadoka/sabaku/sabaku_engine.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/sabaku/sabaku_core.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

namespace kadoka::sabaku {

// {
//   責務: [SabakuEngine: 設定を保持して adapter を作る],
//   引数: [config: 評価関数と seed],
//   戻り値: [],
//   エラー: [評価関数が空なら std::invalid_argument]
// }
SabakuEngine::SabakuEngine(SabakuEngineConfig config) : config_(std::move(config)) {
    if (!config_.score)
        throw std::invalid_argument("sabaku engine requires a score function");
}

// {
//   責務: [name: Engine の表示名を返す],
//   引数: [],
//   戻り値: [name: 「砂漠のおてんば姫」],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string SabakuEngine::name() const {
    return "砂漠のおてんば姫";
}

// {
//   責務: [search: 合法手を採点し、選んだ1手を返す。終局（合法手なし）は投了として返す],
//   処理: [1: 合法手を生成する] [2: 合法手が無ければ Resign を返す] [3: 各手を評価して候補を作る]
//         [4: select_move で1手を選ぶ（node_limit を予算とし、無ければ1）] [5: Completed 以外は runtime_error]
//   引数: [position: 探索対象の局面] [limits: 制限（node_limit のみ予算に使う）],
//   戻り値: [result: 選んだ手と評価値（センチポーン相当に丸めた値）、検討数],
//   副作用: [評価関数を呼ぶ],
//   エラー: [評価が1手も無い場合は runtime_error、評価関数が非有限値を返すと invalid_argument]
// }
shogi::SearchResult SabakuEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    const std::vector<shogi::Move> moves = shogi::generate_legal_moves(position);

    // 合法手が無いのは終局（詰みなど）なので、投了として返す
    if (moves.empty()) {
        shogi::SearchResult terminal;
        terminal.action = shogi::EngineAction::Resign;
        terminal.info = "sabaku: terminal position";
        return terminal;
    }

    std::vector<CandidateMove> candidates;
    candidates.reserve(moves.size());
    for (std::size_t index = 0; index < moves.size(); ++index) {
        const std::optional<double> score = config_.score(position, moves[index]);
        if (score.has_value() && !std::isfinite(*score))
            throw std::invalid_argument("sabaku score function must return finite values");
        CandidateMove candidate;
        candidate.move_id = static_cast<std::int32_t>(index);
        candidate.score = score;
        candidate.legal = true;
        candidates.push_back(candidate);
    }

    SelectionRequest request;
    request.candidates = candidates;
    request.terminal = false;
    request.side_to_move = Side::First;
    request.seed = config_.seed;
    // 予算は1以上にする。node_limit が無い、または0なら1とする
    const std::uint64_t node_limit = limits.node_limit.value_or(1);
    request.node_budget = node_limit == 0 ? 1 : node_limit;
    request.version = "sabaku_stage2_v1";

    const SelectionResult selected = select_move(request);
    if (selected.trace.stop_reason != StopReason::Completed || !selected.move_id.has_value())
        throw std::runtime_error("sabaku engine could not select a move: no scored candidate");

    shogi::SearchResult result;
    result.best_move = moves[static_cast<std::size_t>(*selected.move_id)];
    // 評価値はセンチポーン相当の整数に丸める。範囲外は int32 の上下限に収める
    const double clamped = std::max(
        static_cast<double>(std::numeric_limits<std::int32_t>::min()),
        std::min(static_cast<double>(std::numeric_limits<std::int32_t>::max()), std::round(selected.best_score)));
    result.score_cp = static_cast<std::int32_t>(clamped);
    result.nodes = selected.trace.considered;
    result.depth = 1;
    result.info = "sabaku stage2: guided candidate selection";
    return result;
}

} // namespace kadoka::sabaku
