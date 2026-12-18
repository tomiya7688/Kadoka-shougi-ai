#include "kadoka/katai/bad_move_evaluator.hpp"

#include "kadoka/movegen.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <set>

namespace kadoka::katai {

namespace {

// {
//   責務: [kMaterialScale: 素材差・取られた価値を [0,1] に正規化する除数（暫定（#200）値）],
//   補足: [歩1枚分の価値を 1/20 とみなす。#200 で実測後に定義する]
// }
constexpr double kMaterialScale = 20.0; // #200 の仮値

// {
//   責務: [kShallowConfidence: 1手先だけを見る評価の信頼度（暫定（#200）値）],
//   補足: [読みの深さが1手分なので半分とする。#200 で実測後に定義する]
// }
constexpr double kShallowConfidence = 0.5; // #200 の仮値

// {
//   責務: [kCollapseScale: 取られた升の数を collapse の [0,1] へ正規化する除数（暫定（#200）値）],
//   補足: [2升以上取られたら崩壊とみなす。#200 で実測後に定義する]
// }
constexpr double kCollapseScale = 2.0; // #200 の仮値

// {
//   責務: [clamp_unit: 値を [0,1] の範囲へ収める],
//   処理: [1: 0未満は0にする] [2: 1を超えたら1にする],
//   引数: [value: 有限の値],
//   戻り値: [clamped: [0,1] の値],
//   副作用: [なし],
//   エラー: [なし]
// }
double clamp_unit(double value) {
    return std::clamp(value, 0.0, 1.0);
}

// {
//   責務: [square_key: 升を一意な整数に変換し、取られた升の集合に使う],
//   引数: [square: 升],
//   戻り値: [key: 筋と段から作る整数],
//   副作用: [なし],
//   エラー: [なし]
// }
int square_key(const shogi::Square& square) {
    return square.file * 10 + square.rank;
}

} // namespace

bool is_valid_score(const BadMoveScore& score) {
    const double values[] = {score.badness, score.risk, score.collapse, score.confidence};
    for (const double value : values) {
        if (!std::isfinite(value) || value < 0.0 || value > 1.0)
            return false;
    }
    return true;
}

double piece_value(const PieceType type) {
    switch (type) {
    case PieceType::Pawn:
    case PieceType::ProPawn:
        return 1.0;
    case PieceType::Lance:
    case PieceType::Knight:
        return 3.0;
    case PieceType::Silver:
        return 5.0;
    case PieceType::Gold:
    case PieceType::ProLance:
    case PieceType::ProKnight:
    case PieceType::ProSilver:
        return 6.0;
    case PieceType::Bishop:
        return 8.0;
    case PieceType::Rook:
        return 10.0;
    case PieceType::Horse:
        return 9.0;
    case PieceType::Dragon:
        return 12.0;
    case PieceType::King:
    case PieceType::None:
        return 0.0;
    }
    return 0.0;
}

double material_balance(const Position& position, const shogi::Color color) {
    const shogi::Color other = shogi::opposite(color);
    double balance = 0.0;
    for (const auto& piece : position.board()) {
        if (piece.empty())
            continue;
        if (piece.color == color)
            balance += piece_value(piece.type);
        else if (piece.color == other)
            balance -= piece_value(piece.type);
    }
    // 持ち駒は基本の駒種だけが入る（歩から飛車まで）。
    const PieceType hand_types[] = {PieceType::Pawn, PieceType::Lance,  PieceType::Knight, PieceType::Silver,
                                    PieceType::Gold, PieceType::Bishop, PieceType::Rook};
    for (const PieceType type : hand_types) {
        balance += piece_value(type) * (static_cast<double>(position.hand_count(color, type)) -
                                        static_cast<double>(position.hand_count(other, type)));
    }
    return balance;
}

std::string ShallowBadMoveEvaluator::name() const {
    return "shallow_bad_move";
}

std::vector<BadMoveScore> ShallowBadMoveEvaluator::evaluate(const Position& position,
                                                            std::span<const Move> moves) const {
    const shogi::Color mover = position.side_to_move();
    std::vector<BadMoveScore> scores;
    scores.reserve(moves.size());

    for (const Move& move : moves) {
        const Position after = position.after_move(move);
        const std::vector<Move> replies = shogi::generate_legal_moves(after);

        double max_loss = 0.0;
        std::size_t capturing_replies = 0;
        std::set<int> captured_squares;
        for (const Move& reply : replies) {
            // 応手の行き先に自分の駒があれば、その駒を取られる。
            const shogi::Piece& target = after.at(reply.to);
            if (target.empty() || target.color != mover)
                continue;
            ++capturing_replies;
            max_loss = std::max(max_loss, piece_value(target.type));
            captured_squares.insert(square_key(reply.to));
        }

        BadMoveScore score;
        score.badness = clamp_unit(max_loss / kMaterialScale);
        score.risk = replies.empty()
                         ? 0.0
                         : clamp_unit(static_cast<double>(capturing_replies) / static_cast<double>(replies.size()));
        score.collapse = clamp_unit(static_cast<double>(captured_squares.size()) / kCollapseScale);
        score.confidence = kShallowConfidence;
        scores.push_back(score);
    }
    return scores;
}

} // namespace kadoka::katai
