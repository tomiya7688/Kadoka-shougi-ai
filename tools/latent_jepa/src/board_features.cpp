/* {
  "責務": {"board_features.cpp": "Core の局面と合法手を固定長の特徴量へ変換する adapter の実装"},
  "依存": ["kadoka/latent_jepa/board_features.hpp", "kadoka_shogi_core"]
} */

#include "kadoka/latent_jepa/board_features.hpp"

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace kadoka::latent_jepa {

namespace {

// 持ち駒として扱う駒種（歩・香・桂・銀・金・角・飛）の数
constexpr std::size_t kHandTypeCount = 7;
// 持ち駒の正規化に使う上限（歩18枚が理論上の最大のため 18 で割る）
constexpr double kHandNormalizer = 18.0;
// マス数（9 × 9）
constexpr std::size_t kSquareCount = 81;
// マスごとの観測チャネル数（空 1 + 先手の駒種 14 + 後手の駒種 14）
constexpr std::size_t kChannelsPerSquare = 29;

/* 筋と段（1..9）を 0..80 の添字にする */
std::size_t square_index(const shogi::Square& square) {
    if (!square.valid()) {
        throw std::invalid_argument("board_features: 盤外のマスは扱えません");
    }
    return static_cast<std::size_t>(square.file - 1) * 9 + static_cast<std::size_t>(square.rank - 1);
}

/* 歩〜飛の駒種を 0..6 の添字にする（それ以外は例外） */
std::size_t hand_type_index(shogi::PieceType type) {
    const auto value = static_cast<std::size_t>(type);
    if (value < 1 || value > kHandTypeCount) {
        throw std::invalid_argument("board_features: 持ち駒にできない駒種です");
    }
    return value - 1;
}

} // namespace

/* 局面を観測特徴に変換する（盤・持ち駒・手番を順に連結する） */
std::vector<double> encode_position(const shogi::Position& position) {
    std::vector<double> features(kBoardObservationDim, 0.0);

    // 盤の各マスを空または駒種・色の one-hot にする
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const shogi::Square square{file, rank};
            const shogi::Piece& piece = position.at(square);
            std::size_t channel = 0;
            if (!piece.empty()) {
                const auto type_value = static_cast<std::size_t>(piece.type); // 1..14
                const std::size_t color_offset = piece.color == shogi::Color::Black ? 0 : 14;
                channel = 1 + color_offset + (type_value - 1);
            }
            features[square_index(square) * kChannelsPerSquare + channel] = 1.0;
        }
    }

    // 持ち駒は先手7種・後手7種の枚数を上限で割る
    const std::size_t hand_offset = kSquareCount * kChannelsPerSquare;
    for (std::size_t i = 0; i < kHandTypeCount; ++i) {
        const auto type = static_cast<shogi::PieceType>(i + 1);
        features[hand_offset + i] =
            static_cast<double>(position.hand_count(shogi::Color::Black, type)) / kHandNormalizer;
        features[hand_offset + kHandTypeCount + i] =
            static_cast<double>(position.hand_count(shogi::Color::White, type)) / kHandNormalizer;
    }

    // 手番（先手 0、後手 1）
    features[kBoardObservationDim - 1] = position.side_to_move() == shogi::Color::Black ? 0.0 : 1.0;
    return features;
}

/* 合法手を行動特徴に変換する（移動元・移動先・打つ駒種・成りを連結する） */
std::vector<double> encode_move(const shogi::Move& move) {
    std::vector<double> features(kBoardActionDim, 0.0);

    // 移動元は打ちの場合 0 のまま、通常の手では one-hot にする
    if (move.from.has_value()) {
        features[square_index(*move.from)] = 1.0;
    }
    features[kSquareCount + square_index(move.to)] = 1.0;

    // 打つ駒種は歩〜飛の one-hot にする（打ちの時だけ）
    if (move.is_drop()) {
        features[2 * kSquareCount + hand_type_index(move.drop_piece)] = 1.0;
    }

    // 成りは 0 か 1
    features[2 * kSquareCount + kHandTypeCount] = move.promote ? 1.0 : 0.0;
    return features;
}

} // namespace kadoka::latent_jepa
