#include "kadoka/amber_forest/features.hpp"

#include "kadoka/attack.hpp"

#include <array>

namespace kadoka::amber_forest {
namespace {

using shogi::Color;
using shogi::PieceType;
using shogi::Position;
using shogi::Square;

// PieceType の順（None を含む 15 種）の駒価値。αβ の駒価値評価と同じ値を使う。
constexpr std::array<std::int32_t, 15> kPieceValues{0, 100, 300, 400, 500, 600,  800, 1000,
                                                    0, 600, 600, 600, 600, 1000, 1200};

// 持ち駒の並び（歩・香・桂・銀・金・角・飛）。
constexpr std::array<PieceType, 7> kHandTypes{PieceType::Pawn, PieceType::Lance,  PieceType::Knight, PieceType::Silver,
                                              PieceType::Gold, PieceType::Bishop, PieceType::Rook};

/*
{
  "責務": { "king_info": "指定した側の玉の段・筋と、隣接8マスの味方の数を返す" },
  "処理": ["段と筋は先手の向きにそろえる。玉が盤上に無ければすべて 0"],
  "引数": { "position": "局面", "color": "玉の側" },
  "戻り値": { "info": "段、筋、味方の数の順" }
}
*/
std::array<std::int32_t, 3> king_info(const Position& position, Color color) {
    for (int file = 1; file <= 9; ++file) {
        for (int rank = 1; rank <= 9; ++rank) {
            const auto& piece = position.at(Square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)});
            if (piece.type != PieceType::King || piece.color != color) {
                continue;
            }
            std::int32_t guards = 0;
            for (int df = -1; df <= 1; ++df) {
                for (int dr = -1; dr <= 1; ++dr) {
                    const int f = file + df;
                    const int r = rank + dr;
                    if ((df == 0 && dr == 0) || f < 1 || f > 9 || r < 1 || r > 9) {
                        continue;
                    }
                    const auto& near = position.at(Square{static_cast<std::uint8_t>(f), static_cast<std::uint8_t>(r)});
                    guards += !near.empty() && near.color == color ? 1 : 0;
                }
            }
            const bool black = color == Color::Black;
            return {black ? rank : 10 - rank, black ? file : 10 - file, guards};
        }
    }
    return {0, 0, 0};
}

} // namespace

FeatureVector position_features(const Position& position, Color view) {
    FeatureVector out(kPositionFeatureCount, 0);
    std::int32_t material = 0;
    for (const auto& piece : position.board()) {
        if (piece.empty()) {
            continue;
        }
        const auto type = static_cast<std::size_t>(piece.type);
        const bool own = piece.color == view;
        ++out[(own ? 0 : 14) + type - 1];
        material += own ? kPieceValues[type] : -kPieceValues[type];
    }
    const Color other = shogi::opposite(view);
    for (std::size_t i = 0; i < kHandTypes.size(); ++i) {
        const std::int32_t own = position.hand_count(view, kHandTypes[i]);
        const std::int32_t opp = position.hand_count(other, kHandTypes[i]);
        out[28 + i] = own;
        out[35 + i] = opp;
        material += (own - opp) * kPieceValues[static_cast<std::size_t>(kHandTypes[i])];
    }
    out[42] = material;
    const auto own_king = king_info(position, view);
    const auto opp_king = king_info(position, other);
    out[43] = own_king[0];
    out[44] = own_king[1];
    out[45] = opp_king[0];
    out[46] = opp_king[1];
    out[47] = own_king[2];
    out[48] = opp_king[2];
    out[49] = own_king[0] != 0 && shogi::is_in_check(position, view) ? 1 : 0;
    out[50] = static_cast<std::int32_t>(position.ply());
    return out;
}

FeatureVector move_features(const Position& position, const shogi::Move& move) {
    const Color mover = position.side_to_move();
    const Position child = position.after_move(move);
    const FeatureVector before = position_features(position, mover);
    FeatureVector out = position_features(child, mover);
    for (std::size_t i = 0; i < out.size(); ++i) {
        out[i] -= before[i];
    }
    const bool black = mover == Color::Black;
    out.push_back(move.is_drop() ? 1 : 0);
    out.push_back(move.promote ? 1 : 0);
    out.push_back(kPieceValues[static_cast<std::size_t>(position.at(move.to).type)]);
    out.push_back(shogi::is_in_check(child, shogi::opposite(mover)) ? 1 : 0);
    out.push_back(black ? move.to.rank : 10 - move.to.rank);
    out.push_back(black ? move.to.file : 10 - move.to.file);
    return out;
}

std::vector<double> to_real(const FeatureVector& features) {
    return std::vector<double>(features.begin(), features.end());
}

} // namespace kadoka::amber_forest
