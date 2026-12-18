#include "kadoka/obake_kadoka/kadoka_candidate_generator.hpp"

#include "kadoka/obake_kadoka/kadoka_move_util.hpp"

#include <optional>

namespace kadoka::shogi::obake_kadoka {
namespace {

/* {
  "責務": { "annotate": "候補1つに、王手と玉の露出の特徴を付ける" },
  "処理": [
    "候補を指した後の知覚を作る",
    "相手玉に知覚上で届くなら王手の候補にする",
    "移動先に見える相手駒の価値を captured_value に入れる（打つ手は 0）",
    "指した後、玉の隣（玉以外）に見える自分の駒の数を king_guards に入れる（駒損と玉の安全度。#495 の考え方を、かどか自身の知覚で使う）",
    "王手の知覚を切った設定でも、上の 2 つは付ける",
    "玉が取られる形になりうる時だけ、玉の露出を見る（王手中・玉の移動・ピンされた駒の移動）"
  ],
  "引数": {
    "candidate": "付ける対象（gives_check と exposes_king を書き換える）",
    "perception": "指す前の知覚",
    "in_check": "指す前に自分の玉が取られうると見えているか",
    "pinned": "動かす駒を外すと玉が取られうると見えるか（ピンの目安）",
    "rng": "遮蔽の見落としに使う乱数",
    "config": "見落とし確率と王手の設定"
  },
  "副作用": { "rng": "判定で遮蔽に当たった回数だけ消費する" },
  "補足": ["王手の判定と玉の露出は知覚に基づき、遮蔽の見落としで外れることがある（不完全理解の一部）"]
} */
void annotate(KadokaCandidate& candidate, const KadokaPerception& perception, bool in_check, bool pinned,
              KadokaRandom& rng, const KadokaConfig& config) {
    const Color side = perception.side();
    const Color foe = side == Color::Black ? Color::White : Color::Black;
    const Move& move = candidate.move;
    const KadokaPerception after = perception.after_move(move);

    // 駒損の特徴: 移動先に見えた相手駒の価値（打つ手は取る駒が無いので 0）
    candidate.captured_value = 0;
    if (!candidate.drop) {
        for (const PerceivedPiece& enemy : perception.enemy_pieces()) {
            if (enemy.square == move.to) {
                candidate.captured_value = material_value(enemy.type);
                break;
            }
        }
    }

    // 玉の安全度の特徴: 指した後、玉の隣（玉以外）に見える自分の駒の数
    candidate.king_guards = 0;
    const std::optional<Square> own_king = after.king_square(side);
    if (own_king.has_value()) {
        for (const PerceivedPiece& own : after.own_pieces()) {
            if (own.type == PieceType::King || own.square == *own_king) {
                continue;
            }
            const int dfile = static_cast<int>(own.square.file) - static_cast<int>(own_king->file);
            const int drank = static_cast<int>(own.square.rank) - static_cast<int>(own_king->rank);
            if (dfile >= -1 && dfile <= 1 && drank >= -1 && drank <= 1) {
                ++candidate.king_guards;
            }
        }
    }

    // 王手の知覚を切った設定では、王手と玉の露出の特徴を付けない
    if (!config.check_awareness_enabled) {
        return;
    }
    const std::uint32_t miss = config.occlusion_miss_per_10000;

    // 成った手は成駒として動く。打つ手は打つ駒の種類で動く
    PieceType kind = candidate.piece;
    if (candidate.drop) {
        kind = move.drop_piece;
    } else if (move.promote) {
        kind = promoted_kind(candidate.piece);
    }

    // 王手: 指した後の駒が相手玉へ知覚上で届くか
    const std::optional<Square> foe_king = perception.king_square(foe);
    if (foe_king.has_value()) {
        for (const ReachedSquare& target : after.reach_as(PerceivedPiece{move.to, kind}, side, rng, miss)) {
            if (target.to == *foe_king) {
                candidate.gives_check = true;
                break;
            }
        }
    }

    // 玉の露出: 王手中、玉の移動、ピンされた駒の移動の時だけ指した後を調べる
    bool exact = in_check;
    if (!candidate.drop && !exact) {
        if (candidate.piece == PieceType::King) {
            exact = true;
        } else if (pinned) {
            exact = true;
        }
    }
    if (exact) {
        candidate.exposes_king = after.own_king_attacked(rng, miss);
    }
}

} // namespace

std::vector<KadokaCandidate> KadokaCandidateGenerator::generate(const KadokaPerception& perception, KadokaRandom& rng,
                                                                const KadokaConfig& config) const {
    std::vector<KadokaCandidate> candidates;
    const Color side = perception.side();
    const std::uint32_t miss = config.occlusion_miss_per_10000;
    // 王手の知覚は指す前に一度だけ見る
    const bool in_check = config.check_awareness_enabled && perception.own_king_attacked(rng, miss);

    // 盤上の駒の移動候補。成りは、動く前か後のどちらかが敵陣なら追加する。
    // 成らないと行き所がない駒（歩・香の最奥、桂の最奥2段）の不成は作らない
    for (const PerceivedPiece& piece : perception.own_pieces()) {
        // ピンの目安は駒ごとに1回だけ見る（候補ごとに見ると同じ判定を繰り返すため）
        const bool pinned = config.check_awareness_enabled && !in_check &&
                            perception.with_square_cleared(piece.square).own_king_attacked(rng, miss);
        const std::vector<ReachedSquare> reached = perception.reach(piece, rng, miss);
        const std::size_t mobility = reached.size();
        for (const ReachedSquare& target : reached) {
            const bool zone = in_promotion_zone(side, piece.square.rank) || in_promotion_zone(side, target.to.rank);
            if (!is_dead_square(side, piece.type, target.to.rank)) {
                KadokaCandidate plain{};
                plain.move = Move{piece.square, target.to, PieceType::None, false};
                plain.piece = piece.type;
                plain.capture = target.capture;
                plain.file_delta = target.file_delta;
                plain.forward_delta = target.forward_delta;
                plain.distance = target.distance;
                plain.mobility = mobility;
                annotate(plain, perception, in_check, pinned, rng, config);
                candidates.push_back(plain);
            }

            if (can_promote_kind(piece.type) && zone) {
                KadokaCandidate promoted{};
                promoted.move = Move{piece.square, target.to, PieceType::None, true};
                promoted.piece = piece.type;
                promoted.promote_attempt = true;
                promoted.capture = target.capture;
                promoted.file_delta = target.file_delta;
                promoted.forward_delta = target.forward_delta;
                promoted.distance = target.distance;
                promoted.mobility = mobility;
                annotate(promoted, perception, in_check, pinned, rng, config);
                candidates.push_back(promoted);
            }
        }
    }

    // 持ち駒の打つ候補。行き所のない段と、二歩（同じ筋に自分の歩がある歩打ち）は作らない
    for (const PieceType kind : perception.hand_kinds()) {
        for (const Square square : perception.empty_squares()) {
            if (is_dead_square(side, kind, square.rank)) {
                continue;
            }
            if (kind == PieceType::Pawn && perception.has_unpromoted_own_pawn_in_file(square.file)) {
                continue;
            }
            KadokaCandidate drop{};
            drop.move = Move{std::nullopt, square, kind, false};
            drop.piece = kind;
            drop.drop = true;
            annotate(drop, perception, in_check, false, rng, config);
            candidates.push_back(drop);
        }
    }
    return candidates;
}

} // namespace kadoka::shogi::obake_kadoka
