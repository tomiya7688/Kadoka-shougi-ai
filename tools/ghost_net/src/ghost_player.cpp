#include "kadoka/ghost/ghost_player.hpp"

#include "kadoka/movegen.hpp"

#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::ghost {

namespace {

/*
{
  "責務": { "legal_logits": "合法手ごとの policy logit を取り出す" },
  "引数": { "net": "モデル", "position": "局面", "moves": "合法手", "encoder": "特徴面の変換", "indexer": "着手番号", "intrinsic_only": "ghost を切るか" },
  "戻り値": { "logits": "合法手と同じ順の logit" },
  "エラー": "接続口が空なら std::invalid_argument、番号が範囲外なら std::out_of_range"
}
*/
std::vector<float> legal_logits(const BoardGhostNet& net, const Position& position, const std::vector<Move>& moves,
                                const PlanesEncoder& encoder, const ActionIndexer& indexer, bool intrinsic_only) {
    if (!encoder || !indexer) {
        throw std::invalid_argument("encoder と indexer が必要");
    }
    const BoardGhostOutput output = net.forward(encoder(position), {.intrinsic_only = intrinsic_only});
    std::vector<float> logits;
    logits.reserve(moves.size());
    for (const Move& move : moves) {
        logits.push_back(output.policy_logits.at(indexer(position, move)));
    }
    return logits;
}

} // namespace

GhostEvaluator::GhostEvaluator(const BoardGhostNet& net, PlanesEncoder encoder, bool intrinsic_only)
    : net_(net), encoder_(std::move(encoder)), intrinsic_only_(intrinsic_only) {
    if (!encoder_) {
        throw std::invalid_argument("encoder が必要");
    }
}

int GhostEvaluator::evaluate(const Position& position) const {
    const BoardGhostOutput output = net_.forward(encoder_(position), {.intrinsic_only = intrinsic_only_});
    return static_cast<int>(std::lround(static_cast<double>(output.value) * kValueScale));
}

std::optional<Move> ghost_raw_move(const BoardGhostNet& net, const Position& position, const PlanesEncoder& encoder,
                                   const ActionIndexer& indexer, bool intrinsic_only) {
    const std::vector<Move> moves = generate_legal_moves(position);
    if (moves.empty()) {
        return std::nullopt;
    }
    const std::vector<float> logits = legal_logits(net, position, moves, encoder, indexer, intrinsic_only);
    std::size_t best = 0;
    for (std::size_t i = 1; i < moves.size(); ++i) {
        if (logits[i] > logits[best]) {
            best = i;
        }
    }
    return moves[best];
}

std::optional<Move> ghost_integrated_move(const BoardGhostNet& net, const Position& position,
                                          const PlanesEncoder& encoder, const ActionIndexer& indexer,
                                          double prior_weight, bool intrinsic_only) {
    const std::vector<Move> moves = generate_legal_moves(position);
    if (moves.empty()) {
        return std::nullopt;
    }
    if (!encoder) {
        throw std::invalid_argument("encoder が必要");
    }
    std::vector<double> prior(moves.size(), 0.0);
    if (prior_weight != 0.0) {
        const std::vector<float> logits = legal_logits(net, position, moves, encoder, indexer, intrinsic_only);
        double top = logits.front();
        for (const float v : logits) {
            top = std::max(top, static_cast<double>(v));
        }
        double sum = 0.0;
        for (std::size_t i = 0; i < moves.size(); ++i) {
            prior[i] = std::exp(logits[i] - top);
            sum += prior[i];
        }
        for (double& v : prior) {
            v /= sum;
        }
    }
    std::size_t best = 0;
    double best_score = -std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < moves.size(); ++i) {
        const Position child = position.after_move(moves[i]);
        const double value =
            generate_legal_moves(child).empty()
                ? 1.0
                : -static_cast<double>(net.forward(encoder(child), {.intrinsic_only = intrinsic_only}).value);
        const double score = value + prior_weight * prior[i];
        if (score > best_score) {
            best_score = score;
            best = i;
        }
    }
    return moves[best];
}

alpha_beta::SearchResult ghost_full_search(const BoardGhostNet& net, const Position& position,
                                           const PlanesEncoder& encoder, const alpha_beta::SearchOptions& options,
                                           bool intrinsic_only) {
    const GhostEvaluator evaluator(net, encoder, intrinsic_only);
    return alpha_beta::AlphaBetaSearch(evaluator).search(position, options);
}

std::optional<Move> ghost_reference_move(const GhostReferenceVariant& variant, const BoardGhostNet& net,
                                         const Position& position, const PlanesEncoder& encoder,
                                         const ActionIndexer& indexer, const alpha_beta::SearchOptions& options) {
    if (variant.module_only) {
        throw std::invalid_argument("Ghost Module 単体の参照は着手を選ばない");
    }
    if (variant.search) {
        return ghost_full_search(net, position, encoder, options, variant.intrinsic_only).best_move;
    }
    if (!variant.uses_value) {
        return ghost_raw_move(net, position, encoder, indexer, variant.intrinsic_only);
    }
    const double prior_weight = variant.uses_policy ? 1.0 : 0.0; // 仮の値 #401
    return ghost_integrated_move(net, position, encoder, indexer, prior_weight, variant.intrinsic_only);
}

} // namespace kadoka::shogi::ghost
