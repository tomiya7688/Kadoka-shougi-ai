#include "kadoka/fate/fate_core_adapter.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"

#include <cstdint>
#include <cstdlib>
#include <optional>
#include <set>
#include <stdexcept>
#include <vector>

namespace kadoka::fate {
namespace {

using shogi::Color;
using shogi::Move;
using shogi::Piece;
using shogi::PieceType;
using shogi::Position;
using shogi::Square;

// 大きな駒得とみなす取る駒の価値の下限（歩=1の目盛りで銀相当）。仮の値（#387）
constexpr int kMajorGainValue = 5; // #387 仮の値。対局での測定で定める

/*
{
  "責務": { "piece_value_of": "駒種の価値を歩=1の目盛りで返す（dynamic_machine の目盛りと同じ）" },
  "引数": { "type": "駒種" },
  "戻り値": { "value": "駒の価値。玉と空は0" },
  "処理": ["1: 駒種ごとの固定値を選ぶ"],
  "副作用": "なし",
  "エラー": "なし"
}
*/
int piece_value_of(PieceType type) {
    switch (type) {
    case PieceType::Pawn:
        return 1;
    case PieceType::Lance:
    case PieceType::Knight:
        return 3;
    case PieceType::Silver:
        return 5;
    case PieceType::Gold:
    case PieceType::ProPawn:
    case PieceType::ProLance:
    case PieceType::ProKnight:
    case PieceType::ProSilver:
        return 6;
    case PieceType::Bishop:
        return 8;
    case PieceType::Rook:
        return 10;
    case PieceType::Horse:
        return 10;
    case PieceType::Dragon:
        return 12;
    case PieceType::King:
    case PieceType::None:
        return 0;
    }
    return 0;
}

/*
{
  "責務": { "same_move": "2つの手が同じ手（移動元・移動先・打つ駒・成り）かを判定する" },
  "引数": { "a": "1つ目の手", "b": "2つ目の手" },
  "戻り値": { "same": "同じ手なら true" },
  "処理": ["1: 移動元（打ちは空）、移動先、打つ駒、成りの有無を比べる"],
  "副作用": "なし",
  "エラー": "なし"
}
*/
bool same_move(const Move& a, const Move& b) {
    return a.from == b.from && a.to == b.to && a.drop_piece == b.drop_piece && a.promote == b.promote;
}

/*
{
  "責務": { "find_king": "指定の色の玉の位置を盤上から探す" },
  "引数": { "position": "探す局面", "color": "玉の色" },
  "戻り値": { "square": "玉のマス。無ければ空" },
  "処理": ["1: 9×9 の全マスを見て、その色の玉を探す"],
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::optional<Square> find_king(const Position& position, Color color) {
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const Square square{file, rank};
            const Piece& piece = position.at(square);
            if (piece.type == PieceType::King && piece.color == color) {
                return square;
            }
        }
    }
    return std::nullopt;
}

/*
{
  "責務": { "is_next_to": "2つのマスが縦横斜めに隣り合うかを判定する（同じマスは含まない）" },
  "引数": { "a": "1つ目のマス", "b": "2つ目のマス" },
  "戻り値": { "adjacent": "隣り合えば true" },
  "処理": ["1: 筋と段の差がどちらも1以下で、同じマスでないことを見る"],
  "副作用": "なし",
  "エラー": "なし"
}
*/
bool is_next_to(Square a, Square b) {
    const int file_gap = std::abs(static_cast<int>(a.file) - static_cast<int>(b.file));
    const int rank_gap = std::abs(static_cast<int>(a.rank) - static_cast<int>(b.rank));
    return file_gap <= 1 && rank_gap <= 1 && !(file_gap == 0 && rank_gap == 0);
}

} // namespace

std::vector<DetectedFutureEvent> detect_future_events(const Position& position) {
    const Color opponent = position.side_to_move();
    const Color me = shogi::opposite(opponent);
    const auto king = find_king(position, me);
    if (!king.has_value()) {
        throw std::invalid_argument("自玉が盤上に無い");
    }

    std::vector<DetectedFutureEvent> events;
    for (const Move& move : shogi::generate_legal_moves(position)) {
        const Piece& captured = position.at(move.to);
        const int captured_value = captured.empty() ? 0 : piece_value_of(captured.type);

        if (move.promote) {
            events.push_back({FutureEventType::Promotion, move, 0});
        }
        if (captured_value >= kMajorGainValue) {
            events.push_back({FutureEventType::MajorMaterialGain, move, captured_value});
        }

        const Position next = position.after_move(move);
        if (shogi::is_in_check(next, me)) {
            const bool escapes = !shogi::generate_legal_moves(next).empty();
            events.push_back({escapes ? FutureEventType::KingZoneInvasion : FutureEventType::MateAttack, move, 0});
        } else if (is_next_to(move.to, *king)) {
            events.push_back({FutureEventType::KingZoneInvasion, move, 0});
        }
    }
    return events;
}

double destroy_cost_of_move(const Position& before, const Move& my_move) {
    const auto legal = shogi::generate_legal_moves(before);
    bool found = false;
    for (const Move& legal_move : legal) {
        if (same_move(legal_move, my_move)) {
            found = true;
            break;
        }
    }
    if (!found) {
        throw std::invalid_argument("候補手が合法手でない");
    }

    const Position after = before.after_move(my_move);
    const Color me = before.side_to_move();
    std::set<std::pair<std::uint8_t, std::uint8_t>> taken;
    for (const Move& reply : shogi::generate_legal_moves(after)) {
        const Piece& target = after.at(reply.to);
        if (!target.empty() && target.color == me) {
            taken.emplace(reply.to.file, reply.to.rank);
        }
    }

    double cost = 0.0;
    for (const auto& [file, rank] : taken) {
        cost += static_cast<double>(piece_value_of(after.at(Square{file, rank}).type));
    }
    return cost;
}

} // namespace kadoka::fate
