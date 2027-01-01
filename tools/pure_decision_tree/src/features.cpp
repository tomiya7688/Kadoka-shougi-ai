#include "kadoka/decision_tree/features.hpp"

#include <cstddef>

namespace kadoka::shogi::decision_tree {

/*
{
  "責務": { "extract_features": "局面を手番視点の固定特徴ベクトルにする" },
  "処理": [
    "盤上の駒を手番側と相手側に分け、駒の種類（1〜14）ごとに枚数を数える",
    "持駒を手番側・相手側の順に 7 種類ずつ入れる",
    "手番が後手なら最後の index を 1 にする"
  ],
  "引数": { "position": "特徴を作る局面（変更しない）" },
  "戻り値": { "features": "kFeatureCount 件の特徴" },
  "副作用": { "なし": "局面は変更しない" },
  "エラー": { "なし": "例外は出ない" }
}
*/
std::array<double, kFeatureCount> extract_features(const Position& position) {
    constexpr std::size_t kPieceKinds = 14;
    constexpr std::size_t kHandKinds = 7;
    constexpr std::size_t kOwnHandOffset = 2 * kPieceKinds;
    constexpr std::size_t kOpponentHandOffset = kOwnHandOffset + kHandKinds;
    constexpr std::size_t kSideIndex = kOpponentHandOffset + kHandKinds;
    static_assert(kSideIndex + 1 == kFeatureCount, "feature layout must fill kFeatureCount");

    std::array<double, kFeatureCount> features{};
    const Color mover = position.side_to_move();
    for (const Piece& piece : position.board()) {
        if (piece.empty()) {
            continue;
        }
        // PieceType::None は 0 なので、種類 1 以上を 0 始まりの index にする
        const auto kind = static_cast<std::size_t>(piece.type) - 1;
        const std::size_t side_offset = piece.color == mover ? 0 : kPieceKinds;
        features[side_offset + kind] += 1.0;
    }

    const Hands& hands = position.hands();
    const auto& own_hand = mover == Color::Black ? hands.black : hands.white;
    const auto& opponent_hand = mover == Color::Black ? hands.white : hands.black;
    for (std::size_t kind = 0; kind < kHandKinds; ++kind) {
        features[kOwnHandOffset + kind] = static_cast<double>(own_hand[kind]);
        features[kOpponentHandOffset + kind] = static_cast<double>(opponent_hand[kind]);
    }
    features[kSideIndex] = mover == Color::White ? 1.0 : 0.0;
    return features;
}

} // namespace kadoka::shogi::decision_tree
