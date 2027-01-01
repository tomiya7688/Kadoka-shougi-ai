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
// 中央の要所（5五周辺の3×3）の筋と段の範囲。仮の値（#387）
constexpr int kCenterFileMin = 4; // #387 仮の値。対局での測定で定める
constexpr int kCenterFileMax = 6; // #387 仮の値。対局での測定で定める
constexpr int kCenterRankMin = 4; // #387 仮の値。対局での測定で定める
constexpr int kCenterRankMax = 6; // #387 仮の値。対局での測定で定める
// 自陣とみなす手前からの段の数。仮の値（#387）
constexpr int kCampDepth = 3; // #387 仮の値。対局での測定で定める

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

/*
{
  "責務": { "in_center": "マスが中央の要所（5五周辺の3×3）に入るかを判定する" },
  "引数": { "square": "判定するマス" },
  "戻り値": { "inside": "中央の範囲に入れば true" },
  "処理": ["1: 筋と段がそれぞれ kCenterFileMin〜kCenterFileMax、kCenterRankMin〜kCenterRankMax に入るかを見る"],
  "副作用": "なし",
  "エラー": "なし",
  "補足": ["範囲は仮の値（#387）"]
}
*/
bool in_center(Square square) {
    return square.file >= kCenterFileMin && square.file <= kCenterFileMax && square.rank >= kCenterRankMin &&
           square.rank <= kCenterRankMax;
}

/*
{
  "責務": { "in_camp_of": "マスが指定の色の自陣（手前から kCampDepth 段）に入るかを判定する" },
  "引数": { "square": "判定するマス", "color": "自陣の持ち主の色" },
  "戻り値": { "inside": "自陣に入れば true" },
  "処理": [
    "1: 黒の自陣は 7〜9 段（段が 9 - kCampDepth より大きい）、白の自陣は 1〜3 段（段が kCampDepth 以下）とみる",
    "2: 段だけで判定する"
  ],
  "副作用": "なし",
  "エラー": "なし",
  "補足": ["段の数は仮の値（#387）。黒は段の数字が大きい側が手前（盤の下側）"]
}
*/
bool in_camp_of(Square square, Color color) {
    return color == Color::Black ? square.rank > 9 - kCampDepth : square.rank <= kCampDepth;
}

/*
{
  "責務": { "slider_reaches": "相手の駒が、玉へ向かう向きに distance 離れた位置から玉へ届くかを判定する" },
  "引数": {
    "type": "相手の駒の種類",
    "vf": "駒から玉へ向かう筋の向き（-1, 0, 1）",
    "vr": "駒から玉へ向かう段の向き（-1, 0, 1）",
    "distance": "駒と玉の距離（1以上）",
    "forward": "相手の前進の段の向き（黒は -1、白は 1）"
  },
  "戻り値": { "reaches": "届けば true" },
  "処理": [
    "1: 縦横の向き（直線）と斜めの向き（斜線）を分ける",
    "2: 飛車は直線、角は斜線へ距離の制限なしで届く",
    "3: 竜は直線と距離1の斜め、馬は斜線と距離1の直線へ届く",
    "4: 香は前進の直線へ距離の制限なしで届く",
    "5: それ以外の駒は届かない"
  ],
  "副作用": "なし",
  "エラー": "なし",
  "補足": ["長い駒の届く範囲は遮る駒が無いことを呼び出し側（king_line_open）が確かめる"]
}
*/
bool slider_reaches(PieceType type, int vf, int vr, int distance, int forward) {
    const bool straight = (vf == 0) != (vr == 0);
    const bool diagonal = vf != 0 && vr != 0;
    switch (type) {
    case PieceType::Rook:
        return straight;
    case PieceType::Bishop:
        return diagonal;
    case PieceType::Dragon:
        return straight || (diagonal && distance == 1);
    case PieceType::Horse:
        return diagonal || (straight && distance == 1);
    case PieceType::Lance:
        return vf == 0 && vr == forward;
    default:
        return false;
    }
}

/*
{
  "責務": { "king_line_open": "相手の長い駒が、玉の筋・斜線を遮る駒なしで玉へ届く線があるかを判定する（筋の開通）" },
  "引数": {
    "position": "判定する局面",
    "king": "玉のマス",
    "opponent": "相手の色"
  },
  "戻り値": { "open": "玉へ届く相手の駒の線が1本でもあれば true" },
  "処理": [
    "1: 玉から8方向へ順に空のマスを進む",
    "2: 最初に当たった駒が相手の駒で、玉へ向かう向きに届くなら true",
    "3: 最初に当たった駒が届かない駒なら、その方向は閉じているとして次の方向へ進む"
  ],
  "副作用": "なし",
  "エラー": "なし",
  "補足": ["筋の開通は、直線上に味方の利きが途切れず玉へ届く状態の、相手側の駒による版（#387 の既定値）"]
}
*/
bool king_line_open(const Position& position, Square king, Color opponent) {
    const int forward = opponent == Color::Black ? -1 : 1;
    for (int df = -1; df <= 1; ++df) {
        for (int dr = -1; dr <= 1; ++dr) {
            if (df == 0 && dr == 0) {
                continue;
            }
            int file = king.file;
            int rank = king.rank;
            int distance = 0;
            while (true) {
                file += df;
                rank += dr;
                ++distance;
                if (file < 1 || file > 9 || rank < 1 || rank > 9) {
                    break;
                }
                const Piece& piece =
                    position.at(Square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)});
                if (piece.empty()) {
                    continue;
                }
                if (piece.color == opponent && slider_reaches(piece.type, -df, -dr, distance, forward)) {
                    return true;
                }
                break;
            }
        }
    }
    return false;
}

/*
{
  "責務": { "king_escape_count": "玉の隣接8マスのうち、自駒が無く相手の利きも無いマスの数を数える（玉の逃げ道）" },
  "引数": {
    "position": "判定する局面",
    "king": "玉のマス",
    "me": "自分の色（玉の持ち主）",
    "opponent": "相手の色"
  },
  "戻り値": { "count": "逃げられるマスの数（0以上8以下）" },
  "処理": [
    "1: 玉の隣接8マスを順に見る。盤外は除く",
    "2: 自駒がいるマスは除く",
    "3: 相手の利きがあるマスは除く（玉を取り除いた盤での利きは見ない）",
    "4: 残ったマスを数える"
  ],
  "副作用": "なし",
  "エラー": "なし",
  "補足": ["玉を取り除いた盤での利きは見ないため、王手の線の延長にあるマスは逃げ道と数えうる（v0 の近似）"]
}
*/
int king_escape_count(const Position& position, Square king, Color me, Color opponent) {
    int count = 0;
    for (int df = -1; df <= 1; ++df) {
        for (int dr = -1; dr <= 1; ++dr) {
            if (df == 0 && dr == 0) {
                continue;
            }
            const int file = king.file + df;
            const int rank = king.rank + dr;
            if (file < 1 || file > 9 || rank < 1 || rank > 9) {
                continue;
            }
            const Square square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
            const Piece& piece = position.at(square);
            if (!piece.empty() && piece.color == me) {
                continue;
            }
            if (shogi::is_square_attacked(position, square, opponent)) {
                continue;
            }
            ++count;
        }
    }
    return count;
}

} // namespace

std::vector<DetectedFutureEvent> detect_future_events(const Position& position) {
    const Color opponent = position.side_to_move();
    const Color me = shogi::opposite(opponent);
    const auto king = find_king(position, me);
    if (!king.has_value()) {
        throw std::invalid_argument("自玉が盤上に無い");
    }

    // 手の前の筋の開通と玉の逃げ道は、相手の手ごとに比べるため1回だけ求める
    const bool line_open_before = king_line_open(position, *king, opponent);
    const int escape_before = king_escape_count(position, *king, me, opponent);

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
        const bool checks = shogi::is_in_check(next, me);
        if (checks) {
            const bool escapes = !shogi::generate_legal_moves(next).empty();
            events.push_back({escapes ? FutureEventType::KingZoneInvasion : FutureEventType::MateAttack, move, 0});
        } else if (is_next_to(move.to, *king)) {
            events.push_back({FutureEventType::KingZoneInvasion, move, 0});
        }

        // 筋の開通: 手の前は玉へ届く相手の長い駒の線が無く、手の後に届くようになった
        if (!line_open_before && king_line_open(next, *king, opponent)) {
            events.push_back({FutureEventType::LineOpening, move, 0});
        }

        // 突破・要所の占有: 駒が自陣・中央へ入り、入った先が自分の利きに入っていない（#387 の既定値）
        const bool from_camp = move.from.has_value() && in_camp_of(*move.from, me);
        const bool from_center = move.from.has_value() && in_center(*move.from);
        const bool safe_here = !shogi::is_square_attacked(next, move.to, me);
        if (!from_camp && in_camp_of(move.to, me) && safe_here) {
            events.push_back({FutureEventType::Breakthrough, move, 0});
        }
        if (!from_center && in_center(move.to) && safe_here) {
            events.push_back({FutureEventType::ImportantSquareOccupation, move, 0});
        }

        // 玉の逃げ道の除去: 手の前に逃げ道があり、手の後は0になった。王手の局面は詰み・王手の分類に任せる
        if (escape_before > 0 && !checks && king_escape_count(next, *king, me, opponent) == 0) {
            events.push_back({FutureEventType::EscapeSquareRemoval, move, 0});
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
