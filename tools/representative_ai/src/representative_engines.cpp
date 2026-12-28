#include "kadoka/representative_ai/representative_engines.hpp"

#include "kadoka/ai_contracts/context_lifecycle.hpp"
#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/specialty/flow_objective.hpp"
#include "kadoka/specialty/flow_state.hpp"
#include "kadoka/usi.hpp"

#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace kadoka::representative_ai {

// {"責務": "name: 名前を返す", "戻り値": "flow_episode_v0"}
std::string FlowEpisodeEngine::name() const {
    return "flow_episode_v0";
}

// {"責務": "search: 現在局面だけの履歴で探索する", "引数": {"position": "局面", "limits": "制限"}, "戻り値": "結果"}
shogi::SearchResult FlowEpisodeEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    const shogi::Position history[] = {position};
    return search(shogi::SearchRequest{position, limits, shogi::SearchHistoryView{history}});
}

// {
//   "責務": "search: 履歴を再生して Episode を作り、各合法手を採点する",
//   "処理": ["履歴の隣り合う局面をつなぐ合法手を探して commit する", "駒の価値と流れの評価の和が最大の手を選ぶ（同点は生成順で先）"],
//   "引数": {"request": "要求"},
//   "戻り値": "結果"
// }
shogi::SearchResult FlowEpisodeEngine::search(const shogi::SearchRequest& request) {
    const auto history = request.history.positions;
    if (history.empty() || !shogi::detail::same_position(history.back(), request.position))
        throw std::invalid_argument("history must end at the searched position");

    specialty::FlowStateV0 episode;
    ai_contracts::ContextLifecycle lifecycle{episode};
    lifecycle.begin_game(history.front());
    for (std::size_t i = 1; i < history.size(); ++i) {
        const auto turn = lifecycle.begin_turn();
        bool linked = false;
        for (const auto& move : turn.legal_moves) {
            if (!shogi::detail::same_position(turn.position.after_move(move), history[i]))
                continue;
            lifecycle.commit(move);
            linked = true;
            break;
        }
        if (!linked)
            throw std::invalid_argument("history is not connected by legal moves");
    }

    const auto turn = lifecycle.begin_turn();
    const specialty::FlowObjective objective;
    const alpha_beta::MaterialEvaluator material;
    shogi::SearchResult result;
    result.action = shogi::EngineAction::Resign;
    int best = std::numeric_limits<int>::min();
    for (const auto& move : turn.legal_moves) {
        specialty::CandidateContext candidate{&turn.position, move, turn.position.after_move(move), std::nullopt};
        const auto flow = objective.evaluate(candidate, episode);
        const int score = -material.evaluate(candidate.after) +
                          static_cast<int>(std::lround(flow.score * flow.confidence * kFlowBonusCp));
        ++result.nodes;
        if (score > best) {
            best = score;
            result.best_move = move;
            result.score_cp = score;
            result.depth = 1;
            result.action = shogi::EngineAction::Move;
        }
    }
    return result;
}

// {"責務": "LeagueFrequencyEngine: null を拒否して保持する", "引数": {"snapshot": "集計", "fallback": "基準 Engine"}}
LeagueFrequencyEngine::LeagueFrequencyEngine(std::shared_ptr<const ai_contracts::LeagueDBSnapshot> snapshot,
                                             std::unique_ptr<shogi::Engine> fallback)
    : snapshot_(std::move(snapshot)), fallback_(std::move(fallback)) {
    if (!snapshot_ || !fallback_)
        throw std::invalid_argument("snapshot and fallback must not be null");
}

// {"責務": "name: identity を作る", "戻り値": "名前"}
std::string LeagueFrequencyEngine::name() const {
    return "league_frequency_v0(" + snapshot_->identity() + "," + fallback_->name() + ")";
}

// {"責務": "search: 最頻の合法手、無ければ基準 Engine", "引数": {"position": "局面", "limits": "制限"}, "戻り値": "結果"}
shogi::SearchResult LeagueFrequencyEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    if (const auto* stats = snapshot_->find(position)) {
        shogi::SearchResult result;
        std::uint64_t best = 0;
        // moves は USI の辞書順なので、より多い時だけ更新すれば同数は先の手になる
        for (const auto& [text, move_stats] : stats->moves) {
            const auto move = shogi::move_from_usi(position, text);
            if (move && move_stats.count > best) {
                best = move_stats.count;
                result.best_move = *move;
            }
        }
        if (best > 0) {
            result.info = "league_db count=" + std::to_string(best);
            return result;
        }
    }
    return fallback_->search(position, limits);
}

} // namespace kadoka::representative_ai
