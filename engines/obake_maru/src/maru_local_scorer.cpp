#include "kadoka/obake_maru/maru_local_scorer.hpp"

#include "kadoka/attack.hpp"

#include <cmath>
#include <utility>

namespace kadoka::shogi::obake_maru {
namespace {

/*
{
  "責務": { "is_hand_capable": "持ち駒にできる種類かを判定する（玉と成り駒を除く）" },
  "引数": { "type": "判定する駒の種類" },
  "戻り値": { "capable": "歩から飛までの基本の種類なら真" }
}
*/
bool is_hand_capable(PieceType type) {
    return type == PieceType::Pawn || type == PieceType::Lance || type == PieceType::Knight ||
           type == PieceType::Silver || type == PieceType::Gold || type == PieceType::Bishop || type == PieceType::Rook;
}

/*
{
  "責務": { "count_own_visible": "手番側が見えている同種の駒の枚数（盤上と持ち駒）を数える" },
  "処理": [
    "盤上の同色・同種の駒を数える",
    "持ち駒にできる種類なら、持ち駒の枚数を足す"
  ],
  "引数": {
    "position": "観測した局面",
    "side": "手番側の色",
    "type": "数える駒の種類"
  },
  "戻り値": { "count": "見えている枚数" }
}
*/
std::uint32_t count_own_visible(const Position& position, Color side, PieceType type) {
    std::uint32_t count = 0;
    for (const Piece& piece : position.board()) {
        if (piece.type == type && piece.color == side) {
            ++count;
        }
    }
    if (is_hand_capable(type)) {
        count += position.hand_count(side, type);
    }
    return count;
}

/*
{
  "責務": { "is_adjacent_to": "マスの 8 近傍に、条件を満たす駒があるかを判定する" },
  "処理": ["移動先の周囲 8 マスを調べ、条件に合う駒が 1 つでもあれば真を返す"],
  "引数": {
    "position": "観測した局面",
    "square": "中心のマス",
    "color": "探す駒の色",
    "king_only": "真なら玉だけを探す"
  },
  "戻り値": { "adjacent": "条件に合う駒が隣接していれば真" }
}
*/
bool is_adjacent_to(const Position& position, Square square, Color color, bool king_only) {
    for (int df = -1; df <= 1; ++df) {
        for (int dr = -1; dr <= 1; ++dr) {
            if (df == 0 && dr == 0) {
                continue;
            }
            const int file = square.file + df;
            const int rank = square.rank + dr;
            if (file < 1 || file > 9 || rank < 1 || rank > 9) {
                continue;
            }
            const Piece piece = position.at(Square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)});
            if (piece.empty() || piece.color != color) {
                continue;
            }
            if (!king_only || piece.type == PieceType::King) {
                return true;
            }
        }
    }
    return false;
}

} // namespace

/*
{
  "責務": { "MaruLocalScorer::MaruLocalScorer": "設定を写して採点器を作る" },
  "引数": { "config": "係数と知識の範囲を含む設定" }
}
*/
MaruLocalScorer::MaruLocalScorer(MaruConfig config) : config_(std::move(config)) {}

/*
{
  "責務": { "MaruLocalScorer::score": "候補 1 件の寄与・合計・理由を計算する" },
  "処理": [
    "移動先の状態から取る・成る・前進・接近・玉への接近を判定する",
    "同種の駒の枚数からたくさん・希少を判定する",
    "seed 由来のノイズを 1 回引く",
    "寄与の絶対値が最大の特徴を理由にする（同値なら一覧の先頭）"
  ],
  "引数": {
    "position": "観測した局面",
    "candidate": "採点する候補",
    "rng": "ノイズに使う乱数"
  },
  "戻り値": { "score": "寄与一覧・合計・ノイズ・理由" },
  "副作用": { "rng": "1 回進む" },
  "エラー": {},
  "補足": ["取った駒の種類は見ない。どの取りも同じ capture_bonus"]
}
*/
MaruScore MaruLocalScorer::score(const Position& position, const MaruCandidate& candidate, MaruRandom& rng) const {
    const Color side = position.side_to_move();
    const Move& move = candidate.move;
    const MaruWeights& w = config_.weights;

    // 移動先の状態を調べる
    const Piece target = position.at(move.to);
    const bool capture = !target.empty() && target.color != side;
    const bool adjacent_enemy = is_adjacent_to(position, move.to, opposite(side), false);
    const bool adjacent_enemy_king = is_adjacent_to(position, move.to, opposite(side), true);

    // 前進は、盤上の移動で前（敵陣の向き）へ進む場合
    bool forward = false;
    if (!candidate.is_drop && move.from.has_value()) {
        forward = side == Color::Black ? move.to.rank < move.from->rank : move.to.rank > move.from->rank;
    }

    // 王手の認識。自玉が攻撃されているかを見て、その手で攻撃が解けるかを試す（加点のみ）
    // 王手の認識は完全に行う。ピンや王手解消の一般的な制限は知らない（設計上の不完全な理解）
    bool resolves_check = false;
    if (is_in_check(position, side)) {
        resolves_check = !is_in_check(position.after_move(move), side);
    }

    // 同種の駒の枚数。たくさん・希少の感覚だけに使い、駒価値にはしない
    const std::uint32_t count = count_own_visible(position, side, candidate.moved_type);
    const double abundance = count >= config_.abundance_threshold ? w.abundance_bias : 0.0;
    const double scarcity = count == 1 ? w.scarcity_bias : 0.0;

    // seed 由来のノイズは、寄与の計算より先に 1 回だけ引く（候補順で再現させるため）
    const double noise = (rng.next_unit() * 2.0 - 1.0) * w.intuition_amplitude;

    MaruScore result;
    result.contributions = {
        {MaruFeature::CaptureBonus, capture ? w.capture_bonus : 0.0},
        {MaruFeature::PromotionBonus, move.promote ? w.promotion_bonus : 0.0},
        {MaruFeature::ForwardBonus, forward ? w.forward_bonus : 0.0},
        {MaruFeature::AttackBonus, adjacent_enemy ? w.attack_bonus : 0.0},
        {MaruFeature::AbundanceBias, abundance},
        {MaruFeature::ScarcityBias, scarcity},
        {MaruFeature::KingPressureBonus, adjacent_enemy_king ? w.king_pressure_bonus : 0.0},
        {MaruFeature::SelfLossPenalty,
         (candidate.moved_type != PieceType::King && adjacent_enemy) ? -w.self_loss_penalty : 0.0},
        {MaruFeature::KingDangerPenalty,
         (candidate.moved_type == PieceType::King && adjacent_enemy) ? -w.king_danger_penalty : 0.0},
        {MaruFeature::CheckResponseBonus, resolves_check ? w.check_response_bonus : 0.0},
        {MaruFeature::MaruIntuition, noise},
    };
    result.noise = noise;

    // 合計と理由（寄与の絶対値が最大の特徴）
    double best_abs = 0.0;
    for (const MaruFeatureContribution& contribution : result.contributions) {
        result.total += contribution.value;
        if (std::fabs(contribution.value) > best_abs) {
            best_abs = std::fabs(contribution.value);
            switch (contribution.feature) {
            case MaruFeature::CaptureBonus:
                result.reason = MaruReasonCode::Capture;
                break;
            case MaruFeature::PromotionBonus:
                result.reason = MaruReasonCode::Promotion;
                break;
            case MaruFeature::ForwardBonus:
                result.reason = MaruReasonCode::Forward;
                break;
            case MaruFeature::AttackBonus:
                result.reason = MaruReasonCode::Attack;
                break;
            case MaruFeature::AbundanceBias:
                result.reason = MaruReasonCode::Abundance;
                result.reason_piece = candidate.moved_type;
                break;
            case MaruFeature::ScarcityBias:
                result.reason = MaruReasonCode::Scarcity;
                result.reason_piece = candidate.moved_type;
                break;
            case MaruFeature::KingPressureBonus:
                result.reason = MaruReasonCode::KingPressure;
                break;
            case MaruFeature::SelfLossPenalty:
                result.reason = MaruReasonCode::SelfLoss;
                break;
            case MaruFeature::KingDangerPenalty:
                result.reason = MaruReasonCode::KingDanger;
                break;
            case MaruFeature::CheckResponseBonus:
                result.reason = MaruReasonCode::CheckResponse;
                break;
            case MaruFeature::MaruIntuition:
                result.reason = MaruReasonCode::Intuition;
                break;
            }
        }
    }
    if (best_abs == 0.0) {
        result.reason = MaruReasonCode::Fallback;
    }
    return result;
}

/*
{
  "責務": { "feature_name": "特徴の安定した名前（JSON の名前）を返す" },
  "引数": { "feature": "名前を返す特徴" },
  "戻り値": { "name": "例 capture_bonus。文言とは独立" }
}
*/
std::string feature_name(MaruFeature feature) {
    switch (feature) {
    case MaruFeature::CaptureBonus:
        return "capture_bonus";
    case MaruFeature::PromotionBonus:
        return "promotion_bonus";
    case MaruFeature::ForwardBonus:
        return "forward_bonus";
    case MaruFeature::AttackBonus:
        return "attack_bonus";
    case MaruFeature::AbundanceBias:
        return "abundance_bias";
    case MaruFeature::ScarcityBias:
        return "scarcity_bias";
    case MaruFeature::KingPressureBonus:
        return "king_pressure_bonus";
    case MaruFeature::SelfLossPenalty:
        return "self_loss_penalty";
    case MaruFeature::KingDangerPenalty:
        return "king_danger_penalty";
    case MaruFeature::CheckResponseBonus:
        return "check_response_bonus";
    case MaruFeature::MaruIntuition:
        return "maru_intuition";
    }
    return "unknown";
}

/*
{
  "責務": { "reason_name": "理由コードの安定した名前を返す" },
  "引数": { "reason": "名前を返す理由コード" },
  "戻り値": { "name": "例 capture。発話変換の入力になる" }
}
*/
std::string reason_name(MaruReasonCode reason) {
    switch (reason) {
    case MaruReasonCode::Capture:
        return "capture";
    case MaruReasonCode::Promotion:
        return "promotion";
    case MaruReasonCode::Forward:
        return "forward";
    case MaruReasonCode::Attack:
        return "attack";
    case MaruReasonCode::Abundance:
        return "abundance";
    case MaruReasonCode::Scarcity:
        return "scarcity";
    case MaruReasonCode::KingPressure:
        return "king_pressure";
    case MaruReasonCode::SelfLoss:
        return "self_loss";
    case MaruReasonCode::KingDanger:
        return "king_danger";
    case MaruReasonCode::CheckResponse:
        return "check_response";
    case MaruReasonCode::Intuition:
        return "intuition";
    case MaruReasonCode::Fallback:
        return "fallback";
    }
    return "unknown";
}

} // namespace kadoka::shogi::obake_maru
