#include "kadoka/handcrafted_evaluator/handcrafted_evaluator.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <stdexcept>

namespace kadoka::handcrafted_evaluator {

namespace {

// 持ち駒になりうる駒種（玉と成駒は持ち駒にならない）。
constexpr std::array<shogi::PieceType, 7> kHandTypes{
    shogi::PieceType::Pawn, shogi::PieceType::Lance,  shogi::PieceType::Knight, shogi::PieceType::Silver,
    shogi::PieceType::Gold, shogi::PieceType::Bishop, shogi::PieceType::Rook};

} // namespace

int count_non_king_pieces(const shogi::Position& position) {
    int count = 0;
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const auto& piece = position.at(shogi::Square{file, rank});
            if (!piece.empty() && piece.type != shogi::PieceType::King)
                ++count;
        }
    }
    for (const shogi::Color color : {shogi::Color::Black, shogi::Color::White}) {
        for (const shogi::PieceType type : kHandTypes)
            count += static_cast<int>(position.hand_count(color, type));
    }
    return count;
}

double game_phase(const int non_king_piece_count, const GamePhaseConfig& config) {
    if (non_king_piece_count < 0)
        throw std::invalid_argument("non_king_piece_count must be 0 or more");
    if (config.endgame_piece_count < 0)
        throw std::invalid_argument("endgame_piece_count must be 0 or more");
    if (config.opening_piece_count <= config.endgame_piece_count)
        throw std::invalid_argument("opening_piece_count must be greater than endgame_piece_count");

    const double span = static_cast<double>(config.opening_piece_count - config.endgame_piece_count);
    const double raw = static_cast<double>(non_king_piece_count - config.endgame_piece_count) / span;
    return std::clamp(raw, 0.0, 1.0);
}

EvaluationBreakdown evaluate_breakdown(const shogi::Position& position) {
    const alpha_beta::MaterialEvaluator material_evaluator;
    const alpha_beta::KingSafetyEvaluator king_safety_evaluator;

    EvaluationBreakdown breakdown;
    breakdown.material = material_evaluator.evaluate(position);
    breakdown.total = king_safety_evaluator.evaluate(position);
    breakdown.king_safety = breakdown.total - breakdown.material;
    return breakdown;
}

} // namespace kadoka::handcrafted_evaluator
