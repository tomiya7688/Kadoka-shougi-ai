#include "kadoka/mamba/mamba_engine.hpp"

#include "kadoka/movegen.hpp"

#include <cmath>
#include <limits>
#include <stdexcept>
#include <vector>

namespace kadoka::mamba {

MambaEngine::MambaEngine(MambaConfig config) : model_(config) {}

std::string MambaEngine::name() const {
    return "mamba_ssm_v0";
}

shogi::SearchResult MambaEngine::search(const shogi::Position& position, const shogi::SearchLimits&) {
    // 履歴なしの基準では、現局面だけを履歴として再生する
    const std::vector<shogi::Position> history{position};
    const ReplayResult replay = model_.replay(history);
    return choose(position, replay.output, "history=none");
}

shogi::SearchResult MambaEngine::search(const shogi::SearchRequest& request) {
    if (request.history.positions.empty()) {
        throw std::invalid_argument("search request history must not be empty");
    }
    if (!shogi::detail::same_position(request.history.positions.back(), request.position)) {
        throw std::invalid_argument("search request history must end at the searched position");
    }
    // 履歴を再生して、最後の出力から指し手を選ぶ
    const ReplayResult replay = model_.replay(request.history.positions);
    return choose(request.position, replay.output, "history=replayed");
}

shogi::SearchResult MambaEngine::choose(const shogi::Position& position, std::span<const float> output,
                                        const std::string& info) const {
    shogi::SearchResult result{};
    result.info = info;
    result.depth = 1;

    // 合法手が無ければ投了を返す
    const std::vector<shogi::Move> legal = shogi::generate_legal_moves(position);
    if (legal.empty()) {
        result.action = shogi::EngineAction::Resign;
        result.info += " no_legal_moves";
        return result;
    }

    // Policy ロジットが最大の手を選ぶ（同点は生成順で先の手）
    float best_logit = -std::numeric_limits<float>::infinity();
    std::size_t best_index = 0;
    for (std::size_t index = 0; index < legal.size(); ++index) {
        const float logit = model_.policy_logit(output, position, legal[index]);
        // NaN を比べると最初の手が黙って選ばれるため、有限でない logit は拒否する
        if (!std::isfinite(logit)) {
            throw std::invalid_argument("policy logit must be finite");
        }
        if (logit > best_logit) {
            best_logit = logit;
            best_index = index;
        }
    }

    result.best_move = legal[best_index];
    result.nodes = legal.size();
    result.score_cp = model_.score_cp(model_.wdl(output));
    return result;
}

} // namespace kadoka::mamba
