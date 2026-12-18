#include "kadoka/obake_kadoka/kadoka_candidate_generator.hpp"

#include "kadoka/obake_kadoka/kadoka_move_util.hpp"

namespace kadoka::shogi::obake_kadoka {

std::vector<KadokaCandidate> KadokaCandidateGenerator::generate(const KadokaPerception& perception, KadokaRandom& rng,
                                                                const KadokaConfig& config) const {
    std::vector<KadokaCandidate> candidates;
    const Color side = perception.side();

    // 盤上の駒の移動候補。成りは、動く前か後のどちらかが敵陣なら追加する
    for (const PerceivedPiece& piece : perception.own_pieces()) {
        const std::vector<ReachedSquare> reached = perception.reach(piece, rng, config.occlusion_miss_per_10000);
        const std::size_t mobility = reached.size();
        for (const ReachedSquare& target : reached) {
            KadokaCandidate plain{};
            plain.move = Move{piece.square, target.to, PieceType::None, false};
            plain.piece = piece.type;
            plain.capture = target.capture;
            plain.file_delta = target.file_delta;
            plain.forward_delta = target.forward_delta;
            plain.distance = target.distance;
            plain.mobility = mobility;
            candidates.push_back(plain);

            const bool zone = in_promotion_zone(side, piece.square.rank) || in_promotion_zone(side, target.to.rank);
            if (can_promote_kind(piece.type) && zone) {
                KadokaCandidate promoted = plain;
                promoted.move.promote = true;
                promoted.promote_attempt = true;
                candidates.push_back(promoted);
            }
        }
    }

    // 持ち駒の打つ候補。二歩や行き所のない段は見ない（#216 の許容する不完全理解）
    for (const PieceType kind : perception.hand_kinds()) {
        for (const Square square : perception.empty_squares()) {
            KadokaCandidate drop{};
            drop.move = Move{std::nullopt, square, kind, false};
            drop.piece = kind;
            drop.drop = true;
            candidates.push_back(drop);
        }
    }
    return candidates;
}

} // namespace kadoka::shogi::obake_kadoka
