#include "kadoka/finish_evaluator/positional_finish_evaluator.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::finish_evaluator {
namespace {

using shogi::Color;
using shogi::PieceType;
using shogi::Square;

/* 1手詰めの評価値。証明探索が返す他の勝ちより先に指すための順位用の値。 */
constexpr double immediate_mate_score = 1.0e6;

/* {"責務": "find_king: 指定した側の玉の位置を探す", "引数": {"position": "局面", "color": "玉の持ち主"}, "戻り値": {"square": "玉の位置。無ければ nullopt"}, "副作用": "なし", "エラー": "なし"} */
std::optional<Square> find_king(const Position& position, const Color color) {
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const auto& piece = position.at(Square{file, rank});
            if (piece.type == PieceType::King && piece.color == color)
                return Square{file, rank};
        }
    }
    return std::nullopt;
}

/* {"責務": "neighbours: 盤内の隣接マスを列挙する", "引数": {"center": "中心"}, "戻り値": {"squares": "盤内の隣接マス（最大8）"}, "副作用": "なし", "エラー": "なし"} */
std::vector<Square> neighbours(const Square center) {
    std::vector<Square> result;
    for (int df = -1; df <= 1; ++df) {
        for (int dr = -1; dr <= 1; ++dr) {
            const Square square{static_cast<std::uint8_t>(center.file + df),
                                static_cast<std::uint8_t>(center.rank + dr)};
            if ((df != 0 || dr != 0) && square.valid())
                result.push_back(square);
        }
    }
    return result;
}

/* {"責務": "attacker_to_move: 盤と持ち駒を変えず、手番を指定側にした局面を作る", "引数": {"position": "元の局面", "color": "手番にする側"}, "戻り値": {"position": "手番を替えた局面"}, "副作用": "なし", "エラー": "なし"} */
Position attacker_to_move(const Position& position, const Color color) {
    std::string sfen = position.to_sfen();
    const std::size_t side = sfen.find(' ') + 1;
    sfen[side] = color == Color::Black ? 'b' : 'w';
    return Position::from_sfen(sfen);
}

/* {"責務": "is_mated_in_one: 受け側の応手の中に、攻め側を1手で詰ます手があるかを調べる", "引数": {"after": "受け側が手番の局面", "replies": "受け側の合法手", "attacker": "攻め側"}, "戻り値": {"mated": "詰ます応手があれば true"}, "副作用": "なし", "エラー": "なし"} */
bool is_mated_in_one(const Position& after, std::span<const Move> replies, const Color attacker) {
    return std::any_of(replies.begin(), replies.end(), [&](const Move& reply) {
        const Position next = after.after_move(reply);
        return shogi::is_in_check(next, attacker) && shogi::generate_legal_moves(next).empty();
    });
}

/* {"責務": "features_from: 指した後の局面と受け側の合法手から特徴を組み立てる", "引数": {"after": "受け側が手番の局面", "replies": "受け側の合法手", "attacker": "攻め側"}, "戻り値": {"features": "寄せ特徴"}, "副作用": "なし", "エラー": "なし"} */
FinishFeatures features_from(const Position& after, std::span<const Move> replies, const Color attacker) {
    const Color defender = shogi::opposite(attacker);
    FinishFeatures features;
    features.replies = static_cast<unsigned>(replies.size());
    features.gives_check = shogi::is_in_check(after, defender);
    const std::optional<Square> king = find_king(after, defender);
    if (!king)
        return features;

    for (const Move& reply : replies) {
        if (reply.from != king)
            continue;
        ++features.king_escapes;
        const Position escaped = after.after_move(reply);
        unsigned room = 0;
        for (const Square square : neighbours(reply.to)) {
            const auto& piece = escaped.at(square);
            if ((piece.empty() || piece.color != defender) && !shogi::is_square_attacked(escaped, square, attacker))
                ++room;
        }
        features.escape_room = std::max(features.escape_room, room);
    }

    for (const Square square : neighbours(*king)) {
        if (shogi::is_square_attacked(after, square, attacker))
            ++features.sealed_squares;
    }

    /* 同じ駒が複数のマスへ動けても1つと数える。打つ駒は種類ごとに1つ。 */
    std::array<bool, 81 + 15> sources{};
    for (const Move& threat : shogi::generate_pseudo_legal_moves(attacker_to_move(after, attacker))) {
        if (std::abs(threat.to.file - king->file) > 1 || std::abs(threat.to.rank - king->rank) > 1)
            continue;
        const std::size_t key = threat.from
                                    ? static_cast<std::size_t>((threat.from->file - 1) * 9 + threat.from->rank - 1)
                                    : 81 + static_cast<std::size_t>(threat.drop_piece);
        sources[key] = true;
    }
    features.attacker_sources = static_cast<unsigned>(std::count(sources.begin(), sources.end(), true));

    std::vector<int> distances;
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const auto& piece = after.at(Square{file, rank});
            if (!piece.empty() && piece.color == attacker && piece.type != PieceType::King)
                distances.push_back(std::max(std::abs(file - king->file), std::abs(rank - king->rank)));
        }
    }
    std::sort(distances.begin(), distances.end());
    distances.resize(3, 8);
    features.attacker_distance = (distances[0] + distances[1] + distances[2]) / 3.0;
    return features;
}

} /* namespace */

/* {"責務": "compute_finish_features: 候補手を指した後の寄せ特徴を求める", "引数": {"position": "指す前の局面", "move": "合法手"}, "戻り値": {"features": "寄せ特徴"}, "副作用": "なし", "エラー": "move が適用できなければ std::invalid_argument"} */
FinishFeatures compute_finish_features(const Position& position, const Move& move) {
    const Position after = position.after_move(move);
    return features_from(after, shogi::generate_legal_moves(after), position.side_to_move());
}

/* {"責務": "score_finish_features: 特徴と重みの加重和を返す", "引数": {"features": "寄せ特徴", "weights": "重み"}, "戻り値": {"score": "評価値"}, "副作用": "なし", "エラー": "なし"} */
double score_finish_features(const FinishFeatures& features, const FinishWeights& weights) noexcept {
    return weights.sealed_squares * features.sealed_squares + weights.attacker_sources * features.attacker_sources -
           weights.king_escapes * features.king_escapes - weights.escape_room * features.escape_room -
           weights.attacker_distance * features.attacker_distance - weights.replies * features.replies;
}

/* {"責務": "PositionalFinishEvaluator: 重みと証明探索を受け取る", "引数": {"weights": "特徴の重み", "proof": "証明探索（nullptr は未接続）"}, "副作用": "なし", "エラー": "重みが非有限なら std::invalid_argument"} */
PositionalFinishEvaluator::PositionalFinishEvaluator(const FinishWeights weights, const ProofProvider* proof)
    : weights_(weights), proof_(proof) {
    for (const double value : {weights.king_escapes, weights.escape_room, weights.sealed_squares,
                               weights.attacker_sources, weights.attacker_distance, weights.replies}) {
        if (!std::isfinite(value))
            throw std::invalid_argument("寄せ評価の重みは有限の値である必要があります");
    }
}

/* {"責務": "name: 評価器の表示名を返す", "戻り値": {"name": "positional_finish_v1"}} */
std::string PositionalFinishEvaluator::name() const {
    return "positional_finish_v1";
}

/* {"責務": "evaluate: 合法手ごとに証明状態と評価値を返す", "処理": ["1: 1手詰めを判定する", "2: 1手で詰まされる形を判定する", "3: 証明探索に尋ね、特徴の加重和を付ける"], "引数": {"position": "現在の局面", "legal_moves": "評価する合法手"}, "戻り値": {"scores": "legal_moves と同じ順・件数"}, "副作用": "証明探索の定義に従う", "エラー": "適用できない手は std::invalid_argument"} */
std::vector<FinishScore> PositionalFinishEvaluator::evaluate(const Position& position,
                                                             std::span<const Move> legal_moves) const {
    const Color attacker = position.side_to_move();
    std::vector<FinishScore> scores;
    scores.reserve(legal_moves.size());
    for (const Move& move : legal_moves) {
        const Position after = position.after_move(move);
        const std::vector<Move> replies = shogi::generate_legal_moves(after);
        if (replies.empty()) {
            scores.push_back({ProofStatus::ProvenWin, immediate_mate_score});
            continue;
        }
        const double score = score_finish_features(features_from(after, replies, attacker), weights_);
        ProofStatus status = ProofStatus::Unknown;
        if (is_mated_in_one(after, replies, attacker))
            status = ProofStatus::ProvenLoss;
        else if (proof_ != nullptr)
            status = proof_->prove(after);
        scores.push_back({status, score});
    }
    return scores;
}

} /* namespace kadoka::finish_evaluator */
