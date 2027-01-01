#include "kadoka/seismic/seismic_board_adapter.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace kadoka::seismic {

namespace {

/* {
  "責務": "[square_of_index: 升の添字（0以上80以下）から Core の升を作る]",
  "処理": "[1: 添字の筋（1以上9以下）と段（1以上9以下）を求める] [2: 升を返す]",
  "引数": "[index: 升の添字（(段-1)*9 + (筋-1)）]",
  "戻り値": "[square: Core の升]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
shogi::Square square_of_index(std::size_t index) {
    return shogi::Square{static_cast<std::uint8_t>(index % 9 + 1), static_cast<std::uint8_t>(index / 9 + 1)};
}

} // namespace

std::vector<BoardCell> board_cells_from_position(const shogi::Position& position) {
    std::vector<BoardCell> cells(81);
    for (std::size_t index = 0; index < cells.size(); ++index) {
        const shogi::Square square = square_of_index(index);
        const shogi::Piece piece = position.at(square);
        if (piece.empty())
            continue;
        BoardCell& cell = cells[index];
        cell.occupied = true;
        cell.side = static_cast<int>(piece.color);
        cell.defended = shogi::is_square_attacked(position, square, piece.color);
        cell.attacked = shogi::is_square_attacked(position, square, shogi::opposite(piece.color));
    }
    return cells;
}

StructuralGraph structural_graph_from_position(const shogi::Position& position) {
    return build_structural_graph(board_cells_from_position(position));
}

KingProbeFeatures king_probe_features(const shogi::Position& position) {
    const shogi::Color side = position.side_to_move();

    bool found = false;
    shogi::Square king{};
    for (std::size_t index = 0; index < 81 && !found; ++index) {
        const shogi::Square square = square_of_index(index);
        const shogi::Piece piece = position.at(square);
        if (piece.type == shogi::PieceType::King && piece.color == side) {
            king = square;
            found = true;
        }
    }
    if (!found) {
        throw std::invalid_argument("手番側の玉が盤上に無い局面は扱えません");
    }

    // 玉の8近傍のうち、駒がある数と、自陣の駒が無く玉が行けうる数
    int occupied_neighbours = 0;
    int free_moves = 0;
    for (int df = -1; df <= 1; ++df) {
        for (int dr = -1; dr <= 1; ++dr) {
            if (df == 0 && dr == 0)
                continue;
            const int file = static_cast<int>(king.file) + df;
            const int rank = static_cast<int>(king.rank) + dr;
            if (file < 1 || file > 9 || rank < 1 || rank > 9)
                continue;
            const shogi::Square square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
            const shogi::Piece piece = position.at(square);
            if (!piece.empty())
                ++occupied_neighbours;
            if (piece.empty() || piece.color != side)
                ++free_moves;
        }
    }

    // 手番側の合法手のうち、玉を動かす手の数
    int legal_king_moves = 0;
    for (const shogi::Move& move : shogi::generate_legal_moves(position)) {
        if (move.from.has_value() && *move.from == king)
            ++legal_king_moves;
    }

    KingProbeFeatures features;
    features.key_square_occupation = key_square_occupation_sensitivity(occupied_neighbours);
    features.mobility_reduction = mobility_reduction_sensitivity(free_moves, legal_king_moves);
    return features;
}

} // namespace kadoka::seismic
