#include "kadoka/lyrical_slime/core_adapter.hpp"

#include <algorithm>
#include <cstdlib>
#include <stdexcept>

namespace kadoka::lyrical_slime {

namespace {

/*
{
  "責務": { "canonical": "手番側を手前にそろえたマス（後手番は180度回転）を返す" },
  "引数": { "square": "盤上のマス", "side": "手番側" },
  "戻り値": "回転後のマス"
}
*/
shogi::Square canonical(shogi::Square square, shogi::Color side) {
    if (side == shogi::Color::White) {
        square.file = static_cast<std::uint8_t>(10 - square.file);
        square.rank = static_cast<std::uint8_t>(10 - square.rank);
    }
    return square;
}

/*
{
  "責務": { "cell_of": "マスを特徴面の中の位置（0..80）へ変換する" },
  "引数": { "square": "手番側にそろえたマス" },
  "戻り値": "行優先の位置"
}
*/
std::size_t cell_of(shogi::Square square) {
    return static_cast<std::size_t>((square.rank - 1) * kBoardSide + (9 - square.file));
}

} // namespace

std::vector<float> encode_planes(const shogi::Position& position, std::span<const shogi::Position> history) {
    std::vector<float> planes(static_cast<std::size_t>(kFeaturePlanes) * kBoardArea, 0.0f);
    const shogi::Color side = position.side_to_move();
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const shogi::Square square{file, rank};
            const shogi::Piece& piece = position.at(square);
            if (piece.empty()) {
                continue;
            }
            const std::size_t plane = static_cast<std::size_t>(piece.type) - 1 + (piece.color == side ? 0 : 14);
            planes[plane * kBoardArea + cell_of(canonical(square, side))] = 1.0f;
        }
    }
    // 持ち駒の面は枚数を歩の最大18枚で割った値で全マスを埋める。
    for (std::size_t owner = 0; owner < 2; ++owner) {
        const shogi::Color color = owner == 0 ? side : shogi::opposite(side);
        for (std::size_t type = 0; type < 7; ++type) {
            const float count = position.hand_count(color, static_cast<shogi::PieceType>(type + 1));
            const std::size_t plane = 28 + owner * 7 + type;
            std::fill_n(planes.begin() + static_cast<std::ptrdiff_t>(plane * kBoardArea), kBoardArea, count / 18.0f);
        }
    }
    // 反復回数の面: 同じ局面（手数を除く）が履歴の中で現れた回数を4で割る。
    std::size_t seen = 0;
    for (const shogi::Position& past : history) {
        if (shogi::detail::same_position(past, position)) {
            ++seen;
        }
    }
    std::fill_n(planes.begin() + static_cast<std::ptrdiff_t>(42 * kBoardArea), kBoardArea,
                static_cast<float>(std::min<std::size_t>(seen, 4)) / 4.0f);
    return planes;
}

std::size_t action_index(const shogi::Move& move, shogi::Color side) {
    const shogi::Square to = canonical(move.to, side);
    std::size_t channel = 0;
    if (move.is_drop()) {
        const auto type = static_cast<int>(move.drop_piece);
        if (type < 1 || type > 7) {
            throw std::invalid_argument("打てない駒種です");
        }
        channel = 132 + static_cast<std::size_t>(type - 1);
    } else {
        const shogi::Square from = canonical(*move.from, side);
        const int dx = to.file - from.file;
        const int dy = to.rank - from.rank;
        if (std::abs(dx) == 1 && dy == -2) {
            channel = 64 + (dx > 0 ? 1 : 0);
        } else {
            const int distance = std::max(std::abs(dx), std::abs(dy));
            if (distance == 0 || (dx != 0 && dy != 0 && std::abs(dx) != std::abs(dy))) {
                throw std::invalid_argument("着手の方向を表せません");
            }
            const int sx = (dx > 0) - (dx < 0);
            const int sy = (dy > 0) - (dy < 0);
            int direction = (sy + 1) * 3 + (sx + 1);
            direction -= direction > 4 ? 1 : 0;
            channel = static_cast<std::size_t>(direction * 8 + distance - 1);
        }
        channel += move.promote ? 66 : 0;
    }
    return channel * kBoardArea + cell_of(to);
}

BoardMobileNetConfig engine_config(LyricalScale scale) {
    BoardMobileNetConfig config = preset_config(scale, kFeaturePlanes);
    config.policy_channels = kActionChannels;
    return config;
}

} // namespace kadoka::lyrical_slime
