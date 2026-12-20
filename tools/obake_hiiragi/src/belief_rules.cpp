#include "kadoka/obake_hiiragi/belief_rules.hpp"

#include <cstdint>
#include <optional>

namespace kadoka::obake_hiiragi {

namespace {

using shogi::Color;
using shogi::Move;
using shogi::PieceType;
using shogi::Position;
using shogi::Square;

// 盤外判定に使う段と筋の上限・下限
constexpr int kFirst = 1;
constexpr int kLast = 9;

// 手番側の陣地（敵陣）に入っているかを判定する。先手は1〜3段、後手は7〜9段
// 引数: color 手番側の色, rank 判定する段
// 戻り値: 敵陣なら true
bool in_promotion_zone(Color color, int rank) {
    return color == Color::Black ? rank <= 3 : rank >= 7;
}

// 成れる駒種かを判定する（金・玉・成駒・馬・龍は成れない）
// 引数: type 判定する駒種
// 戻り値: 成れるなら true
bool promotable(PieceType type) {
    switch (type) {
    case PieceType::Pawn:
    case PieceType::Lance:
    case PieceType::Knight:
    case PieceType::Silver:
    case PieceType::Bishop:
    case PieceType::Rook:
        return true;
    default:
        return false;
    }
}

// 段の差分を先後の向きで実際の盤上の段の差分へ変換する
// 引数: color 手番側の色, forward_delta 前進方向の差分
// 戻り値: 盤上の段の差分（先手は段が減る向きが前）
int rank_delta(Color color, int forward_delta) {
    return color == Color::Black ? -forward_delta : forward_delta;
}

// 方向集合の作成を短く書くための小さな関数
// 引数: file_delta 筋の差分, forward_delta 前進の差分, slide 滑走の有無
// 戻り値: 作った移動方向
MoveStep step(int file_delta, int forward_delta, bool slide = false) {
    return MoveStep{file_delta, forward_delta, slide};
}

// 盤上の駒1つ分の候補手を、方向集合に従って追加する
// 引数: position 局面, from 元の升, color 手番側, steps 移動方向, moves 追加先
// 処理: 味方の駒の升は除外し、滑走は空いている限り進め、敵の駒の升で止める
// 戻り値: なし
void add_board_moves(const Position& position, Square from, Color color, const std::vector<MoveStep>& steps,
                     std::vector<Move>& moves) {
    const PieceType type = position.at(from).type;
    for (const MoveStep& move_step : steps) {
        const int dr = rank_delta(color, move_step.forward_delta);
        // 滑走しない方向は1マスだけ、滑走する方向は盤外まで伸ばす
        for (int distance = 1; distance <= kLast; ++distance) {
            const int file = static_cast<int>(from.file) + move_step.file_delta * distance;
            const int rank = static_cast<int>(from.rank) + dr * distance;
            if (file < kFirst || file > kLast || rank < kFirst || rank > kLast) {
                break;
            }
            const Square to{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
            const shogi::Piece& target = position.at(to);
            if (!target.empty() && target.color == color) {
                break;
            }
            // 成りと不成の両方を候補にする。成れない駒は不成のみ
            const bool can_promote =
                promotable(type) && (in_promotion_zone(color, from.rank) || in_promotion_zone(color, to.rank));
            moves.push_back(Move{from, to, PieceType::None, false});
            if (can_promote) {
                moves.push_back(Move{from, to, PieceType::None, true});
            }
            if (!move_step.slide || !target.empty()) {
                break;
            }
        }
    }
}

} // namespace

std::vector<MoveStep> belief_steps(PieceType type) {
    switch (type) {
    case PieceType::Lance:
        // 香車は前へ1マスだけ進むと信じている
        return {step(0, 1)};
    case PieceType::Silver:
        // 銀は後方成分（斜め後ろ）を持たないと信じている
        return {step(0, 1), step(-1, 1), step(1, 1)};
    case PieceType::Gold:
        // 金は後方成分（真後ろ）を持たないと信じている
        return {step(0, 1), step(-1, 1), step(1, 1), step(-1, 0), step(1, 0)};
    case PieceType::Bishop:
        // 角は斜め1マスだけ動けると信じている
        return {step(-1, 1), step(1, 1), step(-1, -1), step(1, -1)};
    case PieceType::Rook:
        // 飛車は縦横1マスだけ動けると信じている
        return {step(0, 1), step(0, -1), step(-1, 0), step(1, 0)};
    case PieceType::Knight:
        // 桂馬は拒否経験により通常の候補から除外する
        return {};
    default:
        // 歩・玉・成駒・馬・龍は通常の規則を使う（初期案。成駒は #470 で承認待ち）
        return normal_steps(type);
    }
}

std::vector<MoveStep> normal_steps(PieceType type) {
    switch (type) {
    case PieceType::Pawn:
        return {step(0, 1)};
    case PieceType::Lance:
        return {step(0, 1, true)};
    case PieceType::Knight:
        return {step(-1, 2), step(1, 2)};
    case PieceType::Silver:
        return {step(0, 1), step(-1, 1), step(1, 1), step(-1, -1), step(1, -1)};
    case PieceType::Gold:
    case PieceType::ProPawn:
    case PieceType::ProLance:
    case PieceType::ProKnight:
    case PieceType::ProSilver:
        return {step(0, 1), step(-1, 1), step(1, 1), step(-1, 0), step(1, 0), step(0, -1)};
    case PieceType::King:
        return {step(0, 1), step(0, -1), step(-1, 0), step(1, 0), step(-1, 1), step(1, 1), step(-1, -1), step(1, -1)};
    case PieceType::Bishop:
        return {step(-1, 1, true), step(1, 1, true), step(-1, -1, true), step(1, -1, true)};
    case PieceType::Rook:
        return {step(0, 1, true), step(0, -1, true), step(-1, 0, true), step(1, 0, true)};
    case PieceType::Horse:
        return {step(-1, 1, true), step(1, 1, true), step(-1, -1, true), step(1, -1, true),
                step(0, 1),        step(0, -1),      step(-1, 0),        step(1, 0)};
    case PieceType::Dragon:
        return {step(0, 1, true), step(0, -1, true), step(-1, 0, true), step(1, 0, true),
                step(-1, 1),      step(1, 1),        step(-1, -1),      step(1, -1)};
    default:
        return {};
    }
}

std::vector<Move> generate_belief_candidates(const Position& position) {
    std::vector<Move> moves;
    const Color color = position.side_to_move();

    // 盤上の手番側の駒を筋・段の順に走査して候補を作る
    for (std::uint8_t file = 9; file >= 1; --file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const Square from{file, rank};
            const shogi::Piece& piece = position.at(from);
            if (piece.empty() || piece.color != color) {
                continue;
            }
            add_board_moves(position, from, color, belief_steps(piece.type), moves);
        }
    }

    // 持ち駒は桂馬を除いて、空いている全マスへの打ちを候補にする（打ちの規則は #470 で承認待ち）
    const PieceType hand_types[] = {
        PieceType::Pawn, PieceType::Lance, PieceType::Silver, PieceType::Gold, PieceType::Bishop, PieceType::Rook,
    };
    for (const PieceType type : hand_types) {
        if (position.hand_count(color, type) == 0) {
            continue;
        }
        for (std::uint8_t file = 1; file <= 9; ++file) {
            for (std::uint8_t rank = 1; rank <= 9; ++rank) {
                const Square to{file, rank};
                if (!position.at(to).empty()) {
                    continue;
                }
                moves.push_back(Move{std::nullopt, to, type, false});
            }
        }
    }
    return moves;
}

} // namespace kadoka::obake_hiiragi
