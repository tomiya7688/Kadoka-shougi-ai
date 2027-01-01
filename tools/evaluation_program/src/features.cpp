#include "kadoka/evaluation_program/program.hpp"
#include "kadoka/movegen.hpp"

#include <cstdint>

namespace kadoka::evaluation_program {

namespace {

// { 責務: [count_board_pieces: 指定した手番の盤上の駒数を玉を除いて数える], 処理: ["全81マスを走査する", "玉を除外して手番の一致で数える"], 引数: {"position": "数える局面", "color": "数える側"}, 戻り値: {"count": "駒数"} }
double count_board_pieces(const shogi::Position& position, shogi::Color color) {
    double count = 0.0;
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const shogi::Piece& piece = position.at(shogi::Square{file, rank});
            if (piece.empty() || piece.type == shogi::PieceType::King) {
                continue;
            }
            if (piece.color == color) {
                count += 1.0;
            }
        }
    }
    return count;
}

// { 責務: [count_hand_pieces: 指定した側の持ち駒の総数を数える], 処理: ["種類ごとの枚数を足す"], 引数: {"hands": "持ち駒", "color": "数える側"}, 戻り値: {"count": "持ち駒の総数"} }
double count_hand_pieces(const shogi::Hands& hands, shogi::Color color) {
    const auto& counts = color == shogi::Color::Black ? hands.black : hands.white;
    double total = 0.0;
    for (const std::uint8_t count : counts) {
        total += static_cast<double>(count);
    }
    return total;
}

// { 責務: [king_free_squares: 指定した側の玉の周囲で、空または相手駒のマス数を数える], 処理: ["玉の位置を全マスから探す", "周囲8マスを走査し、空または相手駒を数える", "玉が無ければ0を返す"], 引数: {"position": "数える局面", "color": "玉の側"}, 戻り値: {"count": "周囲の利用できるマス数"} }
double king_free_squares(const shogi::Position& position, shogi::Color color) {
    bool found = false;
    int king_file = 0;
    int king_rank = 0;
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const shogi::Piece& piece = position.at(shogi::Square{file, rank});
            if (piece.type == shogi::PieceType::King && piece.color == color) {
                found = true;
                king_file = file;
                king_rank = rank;
            }
        }
    }
    if (!found) {
        return 0.0;
    }

    double count = 0.0;
    for (int df = -1; df <= 1; ++df) {
        for (int dr = -1; dr <= 1; ++dr) {
            if (df == 0 && dr == 0) {
                continue;
            }
            const int file = king_file + df;
            const int rank = king_rank + dr;
            if (file < 1 || file > 9 || rank < 1 || rank > 9) {
                continue;
            }
            const shogi::Piece& piece =
                position.at(shogi::Square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)});
            if (piece.empty() || piece.color != color) {
                count += 1.0;
            }
        }
    }
    return count;
}

} // namespace

// { 責務: [compute_features: 局面から Feature Library v1 の観測を計算する], 処理: ["手番側を自分側として数える", "玉を除く駒数と持ち駒を数える", "玉の周囲のマス数を数える", "合法手数を数える"], 引数: {"position": "評価する局面"}, 戻り値: {"features": "観測値の並び"}, 補足: ["副作用はない", "同じ局面には同じ値を返す"] }
FeatureVector compute_features(const shogi::Position& position) {
    const shogi::Color own = position.side_to_move();
    const shogi::Color opponent = shogi::opposite(own);

    FeatureVector features{};
    features[static_cast<std::size_t>(FeatureId::OwnBoardPieces)] = count_board_pieces(position, own);
    features[static_cast<std::size_t>(FeatureId::OpponentBoardPieces)] = count_board_pieces(position, opponent);
    features[static_cast<std::size_t>(FeatureId::OwnHandPieces)] = count_hand_pieces(position.hands(), own);
    features[static_cast<std::size_t>(FeatureId::OpponentHandPieces)] = count_hand_pieces(position.hands(), opponent);
    features[static_cast<std::size_t>(FeatureId::OwnLegalMoves)] =
        static_cast<double>(shogi::generate_legal_moves(position).size());
    features[static_cast<std::size_t>(FeatureId::OwnKingFreeSquares)] = king_free_squares(position, own);
    features[static_cast<std::size_t>(FeatureId::OpponentKingFreeSquares)] = king_free_squares(position, opponent);
    features[static_cast<std::size_t>(FeatureId::Ply)] = static_cast<double>(position.ply());
    return features;
}

} // namespace kadoka::evaluation_program
