#include "kadoka/handcrafted/handcrafted_evaluator.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>

namespace kadoka::handcrafted {
namespace {

using shogi::Color;
using shogi::PieceType;
using shogi::Position;

// 駒種の番号順の価値（None, 歩, 香, 桂, 銀, 金, 角, 飛, 玉, と, 成香, 成桂, 成銀, 馬, 龍）。MaterialEvaluator と同じ値。
constexpr std::array<int, 15> kValue{0, 100, 300, 400, 500, 600, 800, 1000, 0, 600, 600, 600, 600, 1000, 1200};
// 持ち駒（歩・香・桂・銀・金・角・飛）の段階の寄与。仮の値（Issue #206）。
constexpr std::array<double, 7> kHandPhase{0.25, 1.0, 1.0, 2.0, 2.0, 3.0, 3.0};
// 段階が 1 になる寄与の合計。仮の値（Issue #206）。
constexpr double kPhaseScale = 20.0;

/* {"責務": "1 回の走査で作る利きの情報を保持する",
    "フィールド": "[count: 色ごとのマスへの利きの数] [cheapest: 色ごとのマスへ利く最も安い駒の価値（玉は大きい値）] [mobility: 色ごとの玉以外の移動先の数]"} */
struct AttackMap {
    std::array<std::array<int, 81>, 2> count{};
    std::array<std::array<int, 81>, 2> cheapest{};
    std::array<int, 2> mobility{};
};

/* {"責務": "1 枚の駒の利きを利きの表へ加える（筋と段は 0 始まり、先手は段が減る向きが前）",
    "処理": "[1: 駒の動きの方向を選ぶ] [2: 1歩または走りで利くマスを数える] [3: 自分の駒が無いマスを移動先に数える]",
    "引数": "[position: 局面] [piece: 駒] [file: 筋] [rank: 段] [map: 利きの表]",
    "戻り値": "なし", "副作用": "map が変わる"} */
void add_attacks(const Position& position, const shogi::Piece& piece, const int file, const int rank, AttackMap& map) {
    const auto side = static_cast<std::size_t>(piece.color);
    const int forward = piece.color == Color::Black ? -1 : 1;
    const bool king = piece.type == PieceType::King;
    const int value = king ? 100000 : kValue[static_cast<std::size_t>(piece.type)];

    auto ray = [&](const int df, const int dr, const bool slide) {
        for (int f = file + df, r = rank + dr * forward; f >= 0 && f < 9 && r >= 0 && r < 9;
             f += df, r += dr * forward) {
            const shogi::Square square{static_cast<std::uint8_t>(f + 1), static_cast<std::uint8_t>(r + 1)};
            const auto target = static_cast<std::size_t>(r) * 9 + static_cast<std::size_t>(f);
            const auto& other = position.at(square);
            ++map.count[side][target];
            int& cheap = map.cheapest[side][target];
            if (cheap == 0 || value < cheap)
                cheap = value;
            if (!king && (other.empty() || other.color != piece.color))
                ++map.mobility[side];
            if (!slide || !other.empty())
                break;
        }
    };
    // dr は前向きを 1 とする。
    auto gold = [&] {
        for (const auto& [df, dr] : {std::pair{-1, 1}, {0, 1}, {1, 1}, {-1, 0}, {1, 0}, {0, -1}})
            ray(df, dr, false);
    };
    auto diagonals = [&](const bool slide) {
        for (const auto& [df, dr] : {std::pair{-1, 1}, {1, 1}, {-1, -1}, {1, -1}})
            ray(df, dr, slide);
    };
    auto straights = [&](const bool slide) {
        for (const auto& [df, dr] : {std::pair{0, 1}, {0, -1}, {-1, 0}, {1, 0}})
            ray(df, dr, slide);
    };
    switch (piece.type) {
    case PieceType::Pawn:
        ray(0, 1, false);
        break;
    case PieceType::Lance:
        ray(0, 1, true);
        break;
    case PieceType::Knight:
        ray(-1, 2, false);
        ray(1, 2, false);
        break;
    case PieceType::Silver:
        ray(0, 1, false);
        diagonals(false);
        break;
    case PieceType::Gold:
    case PieceType::ProPawn:
    case PieceType::ProLance:
    case PieceType::ProKnight:
    case PieceType::ProSilver:
        gold();
        break;
    case PieceType::Bishop:
        diagonals(true);
        break;
    case PieceType::Rook:
        straights(true);
        break;
    case PieceType::Horse:
        diagonals(true);
        straights(false);
        break;
    case PieceType::Dragon:
        straights(true);
        diagonals(false);
        break;
    case PieceType::King:
        straights(false);
        diagonals(false);
        break;
    case PieceType::None:
        break;
    }
}

/* {"責務": "序盤と終盤の倍率を段階で補間して寄与に掛ける",
    "引数": "[raw: 倍率前の値] [opening: 序盤の百分率] [endgame: 終盤の百分率] [phase: 段階]", "戻り値": "cp の寄与"} */
int tapered(const int raw, const int opening, const int endgame, const double phase) {
    return static_cast<int>(raw * (opening * (1.0 - phase) + endgame * phase) / 100.0);
}

} // namespace

double game_phase(const Position& position) {
    double total = 0.0;
    for (std::size_t type = 0; type < kHandPhase.size(); ++type)
        total += kHandPhase[type] * (position.hands().black[type] + position.hands().white[type]);
    for (const auto& piece : position.board()) {
        if (piece.type >= PieceType::ProPawn)
            total += 2.0;
    }
    return std::min(1.0, total / kPhaseScale);
}

std::map<std::string, std::string> weight_config(const Weights& weights) {
    std::map<std::string, std::string> config;
    auto add = [&](const std::string& prefix, const TermScales& s) {
        const std::array<std::pair<const char*, int>, 8> terms{{{"material", s.material},
                                                                {"hand_pieces", s.hand_pieces},
                                                                {"king_safety", s.king_safety},
                                                                {"mobility", s.mobility},
                                                                {"piece_activity", s.piece_activity},
                                                                {"pawn_structure", s.pawn_structure},
                                                                {"threats", s.threats},
                                                                {"tempo", s.tempo}}};
        for (const auto& [name, value] : terms)
            config.emplace(prefix + name, std::to_string(value));
    };
    add("opening.", weights.opening);
    add("endgame.", weights.endgame);
    return config;
}

int HandcraftedEvaluator::evaluate(const Position& position) const {
    return breakdown(position).total;
}

EvaluationBreakdown HandcraftedEvaluator::breakdown(const Position& position) const {
    AttackMap map;
    std::array<int, 2> king{-1, -1};
    for (std::uint8_t rank = 0; rank < 9; ++rank) {
        for (std::uint8_t file = 0; file < 9; ++file) {
            const auto& piece = position.at({static_cast<std::uint8_t>(file + 1), static_cast<std::uint8_t>(rank + 1)});
            if (piece.empty())
                continue;
            const auto index = static_cast<std::size_t>(rank) * 9 + file;
            add_attacks(position, piece, file, rank, map);
            if (piece.type == PieceType::King)
                king[static_cast<std::size_t>(piece.color)] = static_cast<int>(index);
        }
    }

    // 先手から後手を引いた生の値。
    int material = 0, hand = 0, safety = 0, activity = 0, pawns = 0, threats = 0;
    for (std::uint8_t rank = 0; rank < 9; ++rank) {
        for (std::uint8_t file = 0; file < 9; ++file) {
            const auto& piece = position.at({static_cast<std::uint8_t>(file + 1), static_cast<std::uint8_t>(rank + 1)});
            if (piece.empty())
                continue;
            const auto index = static_cast<std::size_t>(rank) * 9 + file;
            const auto side = static_cast<std::size_t>(piece.color);
            const int sign = piece.color == Color::Black ? 1 : -1;
            const int value = kValue[static_cast<std::size_t>(piece.type)];
            const int advance = piece.color == Color::Black ? 8 - rank : rank;
            material += sign * value;
            if (piece.type == PieceType::King)
                continue;
            activity += sign * (4 - std::abs(4 - file)) * 3;
            const int enemy = king[1 - side];
            if (enemy >= 0 && piece.type != PieceType::Pawn) {
                const int distance = std::max(std::abs(enemy % 9 - file), std::abs(enemy / 9 - rank));
                activity += sign * std::max(0, 5 - distance) * (piece.type >= PieceType::ProPawn ? 10 : 4);
            }
            if (piece.type == PieceType::Pawn)
                pawns += sign * std::max(0, advance - 2) * 5;
            if (map.count[1 - side][index] > 0) {
                if (map.count[side][index] == 0)
                    threats -= sign * value / 8;
                else if (map.cheapest[1 - side][index] < value)
                    threats -= sign * (value - map.cheapest[1 - side][index]) / 10;
            }
        }
    }
    for (std::size_t side = 0; side < 2; ++side) {
        if (king[side] < 0)
            continue;
        const int sign = side == 0 ? 1 : -1;
        for (int df = -1; df <= 1; ++df) {
            for (int dr = -1; dr <= 1; ++dr) {
                const int f = king[side] % 9 + df;
                const int r = king[side] / 9 + dr;
                if ((df == 0 && dr == 0) || f < 0 || f > 8 || r < 0 || r > 8)
                    continue;
                const auto& piece = position.at({static_cast<std::uint8_t>(f + 1), static_cast<std::uint8_t>(r + 1)});
                if (!piece.empty() && static_cast<std::size_t>(piece.color) == side)
                    safety += sign * 20;
                safety -= sign * 25 * std::min(3, map.count[1 - side][static_cast<std::size_t>(r) * 9 + f]);
            }
        }
    }
    for (std::size_t type = 0; type < kHandPhase.size(); ++type) {
        const int difference = position.hands().black[type] - position.hands().white[type];
        material += difference * kValue[type + 1];
        hand += difference * kValue[type + 1] / 10;
    }

    const int sign = position.side_to_move() == Color::Black ? 1 : -1;
    const auto& o = weights_.opening;
    const auto& e = weights_.endgame;
    EvaluationBreakdown out;
    out.phase = game_phase(position);
    out.material = tapered(sign * material, o.material, e.material, out.phase);
    out.hand_pieces = tapered(sign * hand, o.hand_pieces, e.hand_pieces, out.phase);
    out.king_safety = tapered(sign * safety, o.king_safety, e.king_safety, out.phase);
    out.mobility = tapered(sign * (map.mobility[0] - map.mobility[1]) * 2, o.mobility, e.mobility, out.phase);
    out.piece_activity = tapered(sign * activity, o.piece_activity, e.piece_activity, out.phase);
    out.pawn_structure = tapered(sign * pawns, o.pawn_structure, e.pawn_structure, out.phase);
    out.threats = tapered(sign * threats, o.threats, e.threats, out.phase);
    out.tempo = tapered(10, o.tempo, e.tempo, out.phase);
    out.total = out.material + out.hand_pieces + out.king_safety + out.mobility + out.piece_activity +
                out.pawn_structure + out.threats + out.tempo;
    return out;
}

} // namespace kadoka::handcrafted
