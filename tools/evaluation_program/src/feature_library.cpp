#include "kadoka/evaluation_program/feature_library.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"

#include <sstream>
#include <string>
#include <vector>

namespace kadoka::evaluation_program {
namespace {

using shogi::Color;
using shogi::Piece;
using shogi::PieceType;
using shogi::Position;
using shogi::Square;

// 1側ぶんの特徴量の並び（kFeatureNames の先頭15項目の順）。
enum SideSlot : std::size_t {
    kPawn = 0,
    kLance,
    kKnight,
    kSilver,
    kGold,
    kBishop,
    kRook,
    kPromoted,
    kBoardPieces,
    kKingNeighbors,
    kControl,
    kHanging,
    kHandTotal,
    kLegalMoves,
    kInCheck,
    kSideSlotCount,
};

// 1側ぶんの特徴量の添字を返すための基準（相手側は kSideSlotCount ずらす）。
constexpr std::size_t kOppOffset = kSideSlotCount;

/*
{
  "責務": {
    "is_non_king": "駒が玉以外かを判定する"
  },
  "処理": [
    "1: 駒種が None と King 以外なら真を返す"
  ],
  "引数": {
    "piece": "判定する駒"
  },
  "戻り値": {
    "non_king": "玉以外の駒ならtrue"
  },
  "副作用": {},
  "エラー": {}
}
*/
bool is_non_king(const Piece& piece) {
    return !piece.empty() && piece.type != PieceType::King;
}

/*
{
  "責務": {
    "is_promoted_type": "駒種が成駒かを判定する"
  },
  "処理": [
    "1: ProPawn 以上の駒種を成駒として判定する"
  ],
  "引数": {
    "type": "駒種"
  },
  "戻り値": {
    "promoted": "成駒ならtrue"
  },
  "副作用": {},
  "エラー": {}
}
*/
bool is_promoted_type(const PieceType type) {
    return type == PieceType::ProPawn || type == PieceType::ProLance || type == PieceType::ProKnight ||
           type == PieceType::ProSilver || type == PieceType::Horse || type == PieceType::Dragon;
}

/*
{
  "責務": {
    "basic_slot": "基本の駒種（成っていない駒）に対応する1側の特徴量の位置を返す"
  },
  "処理": [
    "1: 駒種を基本の7種の並びへ写す"
  ],
  "引数": {
    "type": "駒種"
  },
  "戻り値": {
    "slot": "特徴量の位置。基本の駒種でなければ空"
  },
  "副作用": {},
  "エラー": {}
}
*/
std::optional<SideSlot> basic_slot(const PieceType type) {
    switch (type) {
    case PieceType::Pawn:
        return kPawn;
    case PieceType::Lance:
        return kLance;
    case PieceType::Knight:
        return kKnight;
    case PieceType::Silver:
        return kSilver;
    case PieceType::Gold:
        return kGold;
    case PieceType::Bishop:
        return kBishop;
    case PieceType::Rook:
        return kRook;
    default:
        return std::nullopt;
    }
}

/*
{
  "責務": {
    "find_king": "指定の側の玉の位置を探す"
  },
  "処理": [
    "1: 盤上の81マスを走査する",
    "2: 同じ色の玉の位置を返す"
  ],
  "引数": {
    "position": "局面（変更しない）",
    "color": "玉の色"
  },
  "戻り値": {
    "square": "玉の位置。盤上に無ければ空"
  },
  "副作用": {},
  "エラー": {}
}
*/
std::optional<Square> find_king(const Position& position, const Color color) {
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const Piece& piece = position.at(Square{file, rank});
            if (piece.type == PieceType::King && piece.color == color)
                return Square{file, rank};
        }
    }
    return std::nullopt;
}

/*
{
  "責務": {
    "pseudo_moves_for_opponent": "手番を反転した局面の疑似合法手の数を返す"
  },
  "処理": [
    "1: SFEN の手番の欄を入れ替える",
    "2: 反転した局面の疑似合法手を数える"
  ],
  "引数": {
    "position": "手番側の局面（変更しない）"
  },
  "戻り値": {
    "count": "相手側の疑似合法手の数"
  },
  "副作用": {},
  "エラー": {
    "std::invalid_argument": "SFEN の再読込に失敗した場合は"
  }
}
*/
std::size_t pseudo_moves_for_opponent(const Position& position) {
    std::istringstream input(position.to_sfen());
    std::vector<std::string> fields;
    for (std::string field; input >> field;)
        fields.push_back(field);
    // 手番の欄（2番目）を反転する。
    if (fields.size() >= 2)
        fields[1] = fields[1] == "b" ? "w" : "b";
    std::string flipped;
    for (std::size_t i = 0; i < fields.size(); ++i) {
        if (i > 0)
            flipped += ' ';
        flipped += fields[i];
    }
    return shogi::generate_pseudo_legal_moves(Position::from_sfen(flipped)).size();
}

} // namespace

/*
{
  "責務": {
    "feature_index": "特徴量の名前から添字を返す"
  },
  "処理": [
    "1: kFeatureNames を先頭から探す",
    "2: 見つかった添字を返す"
  ],
  "引数": {
    "name": "特徴量の名前"
  },
  "戻り値": {
    "index": "添字。名前が無ければ空"
  },
  "副作用": {},
  "エラー": {}
}
*/
std::optional<std::size_t> feature_index(const std::string_view name) {
    for (std::size_t i = 0; i < kFeatureNames.size(); ++i) {
        if (kFeatureNames[i] == name)
            return i;
    }
    return std::nullopt;
}

/*
{
  "責務": {
    "compute_features": "局面から33個の特徴量を計算する（手番側が own、相手側が opp）"
  },
  "処理": [
    "1: 盤上の駒を基本の駒種ごとに数える",
    "2: 利きと浮き駒を数える",
    "3: 玉周り・王手を数える",
    "4: 持ち駒と合法手数を数える",
    "5: 手数と終盤判定を足す"
  ],
  "引数": {
    "position": "手番が決まった局面（変更しない）"
  },
  "戻り値": {
    "features": "kFeatureNames の順の特徴量"
  },
  "副作用": {},
  "エラー": {},
  "補足": [
    "相手側の合法手数は疑似合法手で数える。#319"
  ]
}
*/
FeatureVector compute_features(const Position& position) {
    FeatureVector features{};
    const Color own = position.side_to_move();
    const Color opp = shogi::opposite(own);
    const std::array<Color, 2> sides{own, opp};

    for (std::size_t side_index = 0; side_index < sides.size(); ++side_index) {
        const Color color = sides[side_index];
        const std::size_t base = side_index == 0 ? 0 : kOppOffset;
        const auto slot = [&](const SideSlot s) -> std::int64_t& { return features[base + s]; };

        // 盤上の駒の枚数（基本の駒・成駒・玉以外の駒数）。
        std::int64_t board_count = 0;
        for (std::uint8_t file = 1; file <= 9; ++file) {
            for (std::uint8_t rank = 1; rank <= 9; ++rank) {
                const Square square{file, rank};
                const Piece& piece = position.at(square);
                if (!is_non_king(piece) || piece.color != color)
                    continue;
                ++board_count;
                if (is_promoted_type(piece.type)) {
                    ++slot(kPromoted);
                } else if (const auto s = basic_slot(piece.type)) {
                    ++slot(*s);
                }
            }
        }
        slot(kBoardPieces) = board_count;

        // 利きがあるマスの数と、相手の利きを受けて自分の利きが無い浮き駒の数。
        std::int64_t control = 0;
        std::int64_t hanging = 0;
        for (std::uint8_t file = 1; file <= 9; ++file) {
            for (std::uint8_t rank = 1; rank <= 9; ++rank) {
                const Square square{file, rank};
                if (shogi::is_square_attacked(position, square, color))
                    ++control;
                const Piece& piece = position.at(square);
                if (is_non_king(piece) && piece.color == color &&
                    shogi::is_square_attacked(position, square, shogi::opposite(color)) &&
                    !shogi::is_square_attacked(position, square, color))
                    ++hanging;
            }
        }
        slot(kControl) = control;
        slot(kHanging) = hanging;

        // 玉の隣接8マスにある、玉以外の味方の駒数。
        std::int64_t king_neighbors = 0;
        if (const auto king = find_king(position, color)) {
            for (int df = -1; df <= 1; ++df) {
                for (int dr = -1; dr <= 1; ++dr) {
                    if (df == 0 && dr == 0)
                        continue;
                    const int file = king->file + df;
                    const int rank = king->rank + dr;
                    if (file < 1 || file > 9 || rank < 1 || rank > 9)
                        continue;
                    const Piece& piece =
                        position.at(Square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)});
                    if (is_non_king(piece) && piece.color == color)
                        ++king_neighbors;
                }
            }
        }
        slot(kKingNeighbors) = king_neighbors;

        // 持ち駒の総数（歩から飛まで）。
        const auto& hand = color == Color::Black ? position.hands().black : position.hands().white;
        std::int64_t hand_total = 0;
        for (const auto count : hand)
            hand_total += count;
        slot(kHandTotal) = hand_total;

        // 王手と合法手数。手番側は合法手、相手側は疑似合法手で数える。
        slot(kInCheck) = shogi::is_in_check(position, color) ? 1 : 0;
        if (color == own) {
            slot(kLegalMoves) = static_cast<std::int64_t>(shogi::generate_legal_moves(position).size());
        } else {
            slot(kLegalMoves) = static_cast<std::int64_t>(pseudo_moves_for_opponent(position));
        }
    }

    // 局面全体の特徴量。
    std::int64_t non_king_pieces = 0;
    for (std::size_t i = 0; i < 2; ++i) {
        const std::size_t base = i == 0 ? 0 : kOppOffset;
        non_king_pieces += features[base + kBoardPieces];
    }
    features[2 * kOppOffset] = static_cast<std::int64_t>(position.ply());
    features[2 * kOppOffset + 1] = non_king_pieces;
    features[2 * kOppOffset + 2] = non_king_pieces <= kEndgameNonKingPieceLimit ? 1 : 0;
    return features;
}

} // namespace kadoka::evaluation_program
