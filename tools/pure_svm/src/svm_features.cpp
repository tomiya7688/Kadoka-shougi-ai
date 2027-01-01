#include "kadoka/svm/svm_features.hpp"

#include "kadoka/svm/svm_model.hpp"

#include <cstddef>
#include <cstdint>

namespace kadoka::shogi::svm {

namespace {

inline constexpr std::uint8_t kFirstHandPieceType = 1;
inline constexpr std::uint8_t kHandPieceTypeCount = 7;

} // namespace

/*
{
  "責務": { "extract_board_features": "局面を手番視点の固定盤面特徴 pure_svm_board_v1 に写す" },
  "処理": [
    "盤面の 81 マスを rank の小さい行から順に走査し、符号付き駒種を書く",
    "持ち駒は手番側、相手側の順に 7 種ずつ書く"
  ],
  "引数": { "position": "特徴を取る局面" },
  "戻り値": { "features": "次元 kBoardFeatureDimension の実数列" },
  "副作用": { "状態": "なし" }
}
*/
std::vector<double> extract_board_features(const Position& position) {
    const Color me = position.side_to_move();
    const Color opponent = opposite(me);
    std::vector<double> features;
    features.reserve(kBoardFeatureDimension);

    for (std::uint8_t rank = 1; rank <= 9; ++rank) {
        for (std::uint8_t file = 1; file <= 9; ++file) {
            const Piece& piece = position.at(Square{file, rank});
            if (piece.empty()) {
                features.push_back(0.0);
                continue;
            }
            const double code = static_cast<double>(static_cast<std::uint8_t>(piece.type));
            features.push_back(piece.color == me ? code : -code);
        }
    }

    for (std::uint8_t offset = 0; offset < kHandPieceTypeCount; ++offset) {
        const auto type = static_cast<PieceType>(kFirstHandPieceType + offset);
        features.push_back(static_cast<double>(position.hand_count(me, type)));
    }
    for (std::uint8_t offset = 0; offset < kHandPieceTypeCount; ++offset) {
        const auto type = static_cast<PieceType>(kFirstHandPieceType + offset);
        features.push_back(static_cast<double>(position.hand_count(opponent, type)));
    }
    return features;
}

} // namespace kadoka::shogi::svm
