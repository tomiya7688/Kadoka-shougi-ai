#include "kadoka/obake_kadoka/kadoka_perception.hpp"

#include <array>
#include <cstddef>
#include <span>

namespace kadoka::shogi::obake_kadoka {
namespace {

// 方向表の1要素。file は右が正、forward は手番から見て前が正
struct Step {
    int file;
    int forward;
    bool slide;
};

constexpr std::array<Step, 1> kPawnSteps{{{0, 1, false}}};
constexpr std::array<Step, 1> kLanceSteps{{{0, 1, true}}};
constexpr std::array<Step, 2> kKnightSteps{{{-1, 2, false}, {1, 2, false}}};
constexpr std::array<Step, 5> kSilverSteps{
    {{0, 1, false}, {-1, 1, false}, {1, 1, false}, {-1, -1, false}, {1, -1, false}}};
constexpr std::array<Step, 6> kGoldSteps{
    {{0, 1, false}, {-1, 1, false}, {1, 1, false}, {-1, 0, false}, {1, 0, false}, {0, -1, false}}};
constexpr std::array<Step, 4> kBishopSteps{{{-1, 1, true}, {1, 1, true}, {-1, -1, true}, {1, -1, true}}};
constexpr std::array<Step, 4> kRookSteps{{{0, 1, true}, {0, -1, true}, {-1, 0, true}, {1, 0, true}}};
constexpr std::array<Step, 8> kKingSteps{{{-1, -1, false},
                                          {0, -1, false},
                                          {1, -1, false},
                                          {-1, 0, false},
                                          {1, 0, false},
                                          {-1, 1, false},
                                          {0, 1, false},
                                          {1, 1, false}}};
constexpr std::array<Step, 8> kHorseSteps{{{-1, 1, true},
                                           {1, 1, true},
                                           {-1, -1, true},
                                           {1, -1, true},
                                           {0, 1, false},
                                           {0, -1, false},
                                           {-1, 0, false},
                                           {1, 0, false}}};
constexpr std::array<Step, 8> kDragonSteps{{{0, 1, true},
                                            {0, -1, true},
                                            {-1, 0, true},
                                            {1, 0, true},
                                            {-1, 1, false},
                                            {1, 1, false},
                                            {-1, -1, false},
                                            {1, -1, false}}};

/* {
  "責務": { "steps_of": "駒の種類に対応する素朴な方向表を返す（成駒は成った後の動き）" },
  "処理": ["種類ごとの固定の表を選ぶ", "表にない種類は空の表を返す"],
  "引数": { "type": "駒の種類" },
  "戻り値": { "steps": "方向表の列" },
  "補足": ["規則表そのものではなく、Kadoka が持つ不完全な理解を表す"]
} */
std::span<const Step> steps_of(PieceType type) {
    switch (type) {
    case PieceType::Pawn:
    case PieceType::ProLance:
        return kPawnSteps;
    case PieceType::Lance:
        return kLanceSteps;
    case PieceType::Knight:
        return kKnightSteps;
    case PieceType::Silver:
        return kSilverSteps;
    case PieceType::Gold:
    case PieceType::ProPawn:
    case PieceType::ProKnight:
    case PieceType::ProSilver:
        return kGoldSteps;
    case PieceType::Bishop:
        return kBishopSteps;
    case PieceType::Rook:
        return kRookSteps;
    case PieceType::King:
        return kKingSteps;
    case PieceType::Horse:
        return kHorseSteps;
    case PieceType::Dragon:
        return kDragonSteps;
    default:
        return {};
    }
}

/* {
  "責務": { "index_of": "マスを盤面配列の添字へ変換する" },
  "処理": ["段は1始まり、筋は1始まりとして 9 * (段-1) + (筋-1) を返す"],
  "引数": { "square": "変換するマス（1〜9）" },
  "戻り値": { "index": "盤面配列の添字（0〜80）" },
  "補足": ["Position の内部配置と同じ式にする"]
} */
std::size_t index_of(Square square) {
    return (static_cast<std::size_t>(square.rank) - 1U) * 9U + (static_cast<std::size_t>(square.file) - 1U);
}

} // namespace

KadokaPerception::KadokaPerception(const Position& position)
    : board_(position.board()), hands_(position.hands()), side_(position.side_to_move()) {}

std::vector<PerceivedPiece> KadokaPerception::own_pieces() const {
    std::vector<PerceivedPiece> pieces;
    // 盤面順（段、筋）に見る。生成順を決定的にするため
    for (std::uint8_t rank = 1; rank <= 9; ++rank) {
        for (std::uint8_t file = 1; file <= 9; ++file) {
            const Square square{file, rank};
            if (is_own(square)) {
                pieces.push_back(PerceivedPiece{square, piece_at(square).type});
            }
        }
    }
    return pieces;
}

std::vector<PieceType> KadokaPerception::hand_kinds() const {
    const auto& hand = side_ == Color::Black ? hands_.black : hands_.white;
    std::vector<PieceType> kinds;
    // 持ち駒の並びは 歩 香 桂 銀 金 角 飛 の順
    for (std::size_t index = 0; index < hand.size(); ++index) {
        if (hand[index] > 0U) {
            kinds.push_back(static_cast<PieceType>(index + 1U));
        }
    }
    return kinds;
}

std::vector<Square> KadokaPerception::empty_squares() const {
    std::vector<Square> squares;
    for (std::uint8_t rank = 1; rank <= 9; ++rank) {
        for (std::uint8_t file = 1; file <= 9; ++file) {
            const Square square{file, rank};
            if (piece_at(square).empty()) {
                squares.push_back(square);
            }
        }
    }
    return squares;
}

std::vector<ReachedSquare> KadokaPerception::reach(const PerceivedPiece& piece, KadokaRandom& rng,
                                                   std::uint32_t miss_per_10000) const {
    std::vector<ReachedSquare> reached;
    // 前が正の段差を、手番に応じて盤上の段の増減へ直す
    const int rank_sign = side_ == Color::Black ? -1 : 1;
    for (const Step& step : steps_of(piece.type)) {
        int file = piece.square.file;
        int rank = piece.square.rank;
        int distance = 0;
        while (true) {
            const int next_file = file + step.file;
            const int next_rank = rank + rank_sign * step.forward;
            if (next_file < 1 || next_file > 9 || next_rank < 1 || next_rank > 9) {
                break;
            }
            file = next_file;
            rank = next_rank;
            ++distance;
            const Square to{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
            if (piece_at(to).empty()) {
                reached.push_back(ReachedSquare{to, false, step.file, step.forward, distance});
                if (!step.slide) {
                    break;
                }
                continue;
            }
            if (!step.slide) {
                // 跳び駒や歩は、移動先が相手駒なら取れると見える。味方駒なら行けない
                if (is_enemy(to)) {
                    reached.push_back(ReachedSquare{to, true, step.file, step.forward, distance});
                }
                break;
            }
            // 滑る駒の遮蔽。見落とし確率で先へ進んだと誤認する
            if (rng.roll_per_10000(miss_per_10000)) {
                continue;
            }
            if (is_enemy(to)) {
                reached.push_back(ReachedSquare{to, true, step.file, step.forward, distance});
            }
            break;
        }
    }
    return reached;
}

bool KadokaPerception::is_own(Square square) const {
    const Piece& piece = piece_at(square);
    return !piece.empty() && piece.color == side_;
}

bool KadokaPerception::is_enemy(Square square) const {
    const Piece& piece = piece_at(square);
    return !piece.empty() && piece.color != side_;
}

const Piece& KadokaPerception::piece_at(Square square) const {
    return board_[index_of(square)];
}

} // namespace kadoka::shogi::obake_kadoka
