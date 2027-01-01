#include "kadoka/latent_jepa/jepa_features.hpp"

#include "kadoka/movegen.hpp"

#include <cstddef>
#include <cstdint>
#include <stdexcept>

namespace kadoka::latent_jepa {

namespace {

/* {
  "責務": {"square_index": "マスを 0 から 80 の番号に直す（(rank − 1) × 9 + (file − 1)）"},
  "引数": {"square": "変換するマス（1 から 9 の段と筋）"},
  "戻り値": {"index": "マス番号"},
  "副作用": {"なし": "純粋関数"}
} */
std::size_t square_index(shogi::Square square) {
    return static_cast<std::size_t>(square.rank - 1) * 9 + static_cast<std::size_t>(square.file - 1);
}

/* {
  "責務": {"same_move": "2 つの手が同じ手（移動元・移動先・打つ駒・成り）かを判定する"},
  "引数": {"lhs": "比較する手", "rhs": "比較する手"},
  "戻り値": {"same": "同じなら true"},
  "副作用": {"なし": "純粋関数"}
} */
bool same_move(const shogi::Move& lhs, const shogi::Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

} // namespace

/* {
  "責務": {"observation_features": "局面を観測特徴ベクトル（kObservationFeatureDim 件）に変換する"},
  "処理": [
    "1: 盤面の各マスについて、駒が無ければ 0、有れば先後と駒種の位置を 1 にする",
    "2: 持ち駒の枚数を先手・後手の順に並べる"
  ],
  "引数": {"position": "変換する局面（手番情報は含めない）"},
  "戻り値": {"features": "観測特徴ベクトル（double）"},
  "副作用": {"なし": "純粋関数（局面を変更しない）"},
  "エラー": {"なし": "局面の値は Core が保証する前提で、例外は送出しない"}
} */
std::vector<double> observation_features(const shogi::Position& position) {
    std::vector<double> features(kObservationFeatureDim, 0.0);

    // 盤面: 駒がある位置だけ 1 を立てる
    for (std::uint8_t rank = 1; rank <= 9; ++rank) {
        for (std::uint8_t file = 1; file <= 9; ++file) {
            const shogi::Square square{file, rank};
            const shogi::Piece& piece = position.at(square);
            if (piece.empty()) {
                continue;
            }
            const std::size_t color = piece.color == shogi::Color::Black ? 0 : 1;
            const std::size_t type = static_cast<std::size_t>(piece.type) - 1;
            features[square_index(square) * 28 + color * 14 + type] = 1.0;
        }
    }

    // 持ち駒: 先手の歩から飛、後手の歩から飛の順に枚数を入れる
    for (std::size_t color_index = 0; color_index < 2; ++color_index) {
        const shogi::Color color = color_index == 0 ? shogi::Color::Black : shogi::Color::White;
        for (std::size_t hand = 0; hand < 7; ++hand) {
            const auto type = static_cast<shogi::PieceType>(hand + 1);
            features[kBoardFeatureDim + color_index * 7 + hand] = static_cast<double>(position.hand_count(color, type));
        }
    }
    return features;
}

/* {
  "責務": {"action_features": "局面の合法手を行動特徴ベクトル（kActionFeatureDim 件）に変換する"},
  "処理": [
    "1: 手が局面の合法手生成（generate_legal_moves）に含まれるかを確かめる",
    "2: 移動元（打ち駒では無し）、移動先、打つ駒の種類、成りの有無を one-hot または 0/1 にする"
  ],
  "引数": {
    "position": "手を指す前の局面",
    "move": "合法手であること"
  },
  "戻り値": {"features": "行動特徴ベクトル（double）"},
  "副作用": {"なし": "純粋関数（局面と手を変更しない）"},
  "エラー": {"invalid_argument": "手が局面の合法手に含まれない場合（擬似的な手や不正な手を観測に入れない）"}
} */
std::vector<double> action_features(const shogi::Position& position, const shogi::Move& move) {
    // 合法性は Core の合法手生成で確かめる（この層では判定の正本を持たない）
    bool legal = false;
    for (const shogi::Move& candidate : shogi::generate_legal_moves(position)) {
        if (same_move(candidate, move)) {
            legal = true;
            break;
        }
    }
    if (!legal) {
        throw std::invalid_argument("action_features: 手が局面の合法手ではありません");
    }

    std::vector<double> features(kActionFeatureDim, 0.0);
    if (move.from.has_value()) {
        features[square_index(*move.from)] = 1.0;
    }
    features[81 + square_index(move.to)] = 1.0;
    if (move.is_drop()) {
        // 打つ駒は歩（1）から飛（7）の 7 件に入れる
        features[162 + static_cast<std::size_t>(move.drop_piece) - 1] = 1.0;
    }
    features[169] = move.promote ? 1.0 : 0.0;
    return features;
}

} // namespace kadoka::latent_jepa
