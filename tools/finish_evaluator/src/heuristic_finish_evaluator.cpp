#include "kadoka/finish_evaluator/heuristic_finish_evaluator.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <optional>
#include <string>

namespace kadoka::finish_evaluator {
namespace {

using shogi::Color;
using shogi::PieceType;
using shogi::Square;

/* {"責務": "find_king: 指定色の玉の升を探す", "引数": {"position": "局面", "color": "玉の色"}, "戻り値": {"square": "玉の升。無ければ nullopt"}, "副作用": "なし", "エラー": "なし"} */
std::optional<Square> find_king(const Position& position, const Color color) {
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const Square square{file, rank};
            const auto& piece = position.at(square);
            if (piece.type == PieceType::King && piece.color == color)
                return square;
        }
    }
    return std::nullopt;
}

/* {"責務": "distance: 2升の王の歩数（チェビシェフ距離）を返す", "引数": {"lhs": "升", "rhs": "升"}, "戻り値": {"distance": "0以上8以下"}, "副作用": "なし", "エラー": "なし"} */
int distance(const Square lhs, const Square rhs) {
    return std::max(std::abs(lhs.file - rhs.file), std::abs(lhs.rank - rhs.rank));
}

/* {"責務": "pass_turn: 盤と持駒を変えず手番だけを入れ替えた局面を作る（詰めろと利きの判定用）", "引数": {"position": "元の局面"}, "戻り値": {"passed": "手番を入れ替えた局面"}, "副作用": "なし", "エラー": "なし（to_sfen の出力は常に読み戻せる）"} */
Position pass_turn(const Position& position) {
    std::string sfen = position.to_sfen();
    const std::size_t side = sfen.find(' ') + 1;
    sfen[side] = sfen[side] == 'b' ? 'w' : 'b';
    return Position::from_sfen(sfen);
}

/* {"責務": "has_mate_in_one: 手番側に1手詰があるかを調べる", "処理": ["1: 王手になる合法手のうち、相手の合法手が無くなる手を探す"], "引数": {"position": "局面"}, "戻り値": {"found": "1手詰があれば true"}, "副作用": "なし", "エラー": "なし"} */
bool has_mate_in_one(const Position& position) {
    for (const Move& move : shogi::generate_legal_moves(position)) {
        const Position next = position.after_move(move);
        if (shogi::is_in_check(next, next.side_to_move()) && shogi::generate_legal_moves(next).empty())
            return true;
    }
    return false;
}

/* {"責務": "prove_short: 候補手の後の局面を、3手以内の範囲で確定する", "処理": ["1: 応手が無ければ1手の勝ち", "2: 全応手の後に1手詰があれば3手以内の勝ち（王手でない必至も含む）", "3: 相手に1手詰があれば否定"], "引数": {"after_move": "候補手の後の局面", "replies": "その局面の合法手"}, "戻り値": {"score": "確定した証明状態と評価値（勝ちは短いほど大きい）。未確定は nullopt"}, "副作用": "なし", "エラー": "なし"} */
std::optional<FinishScore> prove_short(const Position& after_move, const std::vector<Move>& replies) {
    if (replies.empty())
        return FinishScore{ProofStatus::ProvenWin, 2.0};
    const bool win = std::all_of(replies.begin(), replies.end(), [&after_move](const Move& reply) {
        return has_mate_in_one(after_move.after_move(reply));
    });
    if (win)
        return FinishScore{ProofStatus::ProvenWin, 1.0};
    if (has_mate_in_one(after_move))
        return FinishScore{ProofStatus::ProvenLoss, 0.0};
    return std::nullopt;
}

} /* namespace */

/* {"責務": "compute_finish_features: 候補手を指した後の局面から寄せの特徴を求める", "処理": ["1: 相手の合法手から応手数と玉の逃走先を数える", "2: 周囲8升の利きから退路封鎖を数える", "3: 手番を戻した局面の指し手から攻め駒数を数える", "4: 王手でなければ詰めろを調べ、駒の近さを合計する"], "引数": {"after_move": "候補手の後の局面（相手の手番）"}, "戻り値": {"features": "寄せの特徴"}, "副作用": "なし", "エラー": "なし"} */
FinishFeatures compute_finish_features(const Position& after_move) {
    FinishFeatures features;
    const Color defender = after_move.side_to_move();
    const Color attacker = shogi::opposite(defender);
    const auto replies = shogi::generate_legal_moves(after_move);
    features.replies = static_cast<int>(replies.size());
    const auto king = find_king(after_move, defender);
    if (!king)
        return features;
    features.king_escapes = static_cast<int>(
        std::count_if(replies.begin(), replies.end(), [&king](const Move& reply) { return reply.from == king; }));

    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const Square square{file, rank};
            const int steps = distance(square, *king);
            if (steps == 1 && shogi::is_square_attacked(after_move, square, attacker))
                ++features.sealed;
            const auto& piece = after_move.at(square);
            if (!piece.empty() && piece.color == attacker && piece.type != PieceType::King)
                features.proximity += std::max(0, 5 - steps) / 4.0;
        }
    }

    const Position passed = pass_turn(after_move);
    std::array<bool, 81> used{};
    for (const Move& move : shogi::generate_pseudo_legal_moves(passed)) {
        if (move.from && distance(move.to, *king) <= 1)
            used[static_cast<std::size_t>((move.from->file - 1) * 9 + move.from->rank - 1)] = true;
    }
    features.attackers = static_cast<int>(std::count(used.begin(), used.end(), true));

    /* 王手中は手番を渡せないため、詰めろは王手でない手だけで調べる。 */
    if (!shogi::is_in_check(after_move, defender))
        features.threat = has_mate_in_one(passed) ? 1 : 0;
    return features;
}

/* {"責務": "score_finish_features: 特徴の加重和を求める", "引数": {"features": "寄せの特徴", "weights": "重み"}, "戻り値": {"score": "評価値"}, "副作用": "なし", "エラー": "なし"} */
double score_finish_features(const FinishFeatures& features, const FinishWeights& weights) noexcept {
    return -weights.escape * features.king_escapes - weights.reply * features.replies / 10.0 +
           weights.sealed * features.sealed + weights.attacker * features.attackers + weights.threat * features.threat +
           weights.proximity * features.proximity;
}

/* {"責務": "HeuristicFinishEvaluator::evaluate: 合法手ごとに証明状態と評価値を求める", "処理": ["1: 短手数の証明を試す", "2: 未確定なら prover に問い合わせる", "3: 特徴の加重和を評価値にする"], "引数": {"position": "現在の局面", "legal_moves": "評価する合法手"}, "戻り値": {"scores": "合法手と同じ順の評価"}, "副作用": "なし", "エラー": "prover の定義に従う"} */
std::vector<FinishScore> HeuristicFinishEvaluator::evaluate(const Position& position,
                                                            std::span<const Move> legal_moves) const {
    std::vector<FinishScore> scores;
    scores.reserve(legal_moves.size());
    for (const Move& move : legal_moves) {
        const Position next = position.after_move(move);
        if (use_short_proof_) {
            if (const auto proven = prove_short(next, shogi::generate_legal_moves(next))) {
                scores.push_back(*proven);
                continue;
            }
        }
        const ProofStatus status = prover_ != nullptr ? prover_->prove(next) : ProofStatus::Unknown;
        const double score = score_finish_features(compute_finish_features(next), weights_);
        scores.push_back(FinishScore{status, score});
    }
    return scores;
}

} /* namespace kadoka::finish_evaluator */
