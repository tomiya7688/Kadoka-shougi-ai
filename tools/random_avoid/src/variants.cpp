#include "kadoka/random_avoid/variants.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::random_avoid {
namespace {

/* 駒の価値（PieceType の順）。仮の値 #207。飛車10を割合1の基準にする */
constexpr std::array<double, 15> kPieceValue = {0, 1, 3, 3, 5, 6, 8, 10, 0, 6, 6, 6, 6, 11, 13};

/* 悪さが1になる駒の価値。仮の値 #207 */
constexpr double kFullLoss = 10.0;

/*
{
  "責務": "value_at: マスの駒の価値を返す",
  "引数": { "position": "局面", "square": "マス" },
  "戻り値": { "value": "駒の価値。空きマスは0" }
}
*/
double value_at(const shogi::Position& position, const shogi::Square square) {
    return kPieceValue.at(static_cast<std::size_t>(position.at(square).type));
}

/*
{
  "責務": "flip_side: 手番だけを入れ替えた局面を作る（自分の利きの数え上げに使う）",
  "引数": { "position": "局面" },
  "戻り値": { "flipped": "手番を入れ替えた局面" }
}
*/
shogi::Position flip_side(const shogi::Position& position) {
    std::string sfen = position.to_sfen();
    const std::size_t at = sfen.find(' ') + 1;
    sfen[at] = sfen[at] == 'b' ? 'w' : 'b';
    return shogi::Position::from_sfen(sfen);
}

} /* namespace */

/* { "責務": "variant_name: variantの表示名を返す（引数・戻り値・エラーは宣言を参照）" } */
std::string_view variant_name(const EvaluatorVariant variant) noexcept {
    switch (variant) {
    case EvaluatorVariant::material:
        return "material";
    case EvaluatorVariant::king_safety:
        return "king_safety";
    case EvaluatorVariant::tactical:
        return "tactical";
    case EvaluatorVariant::mobility:
        return "mobility";
    case EvaluatorVariant::balanced:
        return "balanced";
    }
    return "balanced";
}

/* { "責務": "parse_variant: 表示名からvariantを返す（引数・戻り値・エラーは宣言を参照）" } */
EvaluatorVariant parse_variant(const std::string_view name) {
    for (const auto variant : {EvaluatorVariant::material, EvaluatorVariant::king_safety, EvaluatorVariant::tactical,
                               EvaluatorVariant::mobility, EvaluatorVariant::balanced}) {
        if (variant_name(variant) == name)
            return variant;
    }
    throw std::invalid_argument("unknown evaluator variant: " + std::string(name));
}

/* { "責務": "variant_weights: 基準variantの重みを返す（引数・戻り値・エラーは宣言を参照）" } */
VariantWeights variant_weights(const EvaluatorVariant variant) noexcept {
    switch (variant) {
    case EvaluatorVariant::material:
        return {1, 0, 0, 0};
    case EvaluatorVariant::king_safety:
        return {0, 1, 0, 0};
    case EvaluatorVariant::tactical:
        return {0, 0, 1, 0};
    case EvaluatorVariant::mobility:
        return {0, 0, 0, 1};
    case EvaluatorVariant::balanced:
        break;
    }
    return {0.35, 0.35, 0.2, 0.1}; /* 仮の値 #207 */
}

/* { "責務": "compute_features: 1手の特徴量を求める（引数・戻り値・エラーは宣言を参照）" } */
MoveFeatures compute_features(const shogi::Position& position, const shogi::Move& move) {
    MoveFeatures features;
    const shogi::Color mover = position.side_to_move();
    const double gained = move.is_drop() ? 0.0 : value_at(position, move.to);
    const shogi::Position after = position.after_move(move);
    const std::vector<shogi::Move> replies = shogi::generate_legal_moves(after);
    features.capture = std::min(1.0, gained / kFullLoss);
    features.check = shogi::is_in_check(after, after.side_to_move()) ? 1.0 : 0.0;
    features.replies = std::min(1.0, static_cast<double>(replies.size()) / 100.0);

    double worst_loss = 0.0;
    double worst_exchange = 0.0;
    for (const shogi::Move& reply : replies) {
        const double lost = value_at(after, reply.to);
        const shogi::Position replied = after.after_move(reply);
        const bool checked = shogi::is_in_check(replied, mover);
        /* 合法手生成は重いため、王手か駒取りの応手だけで作る。 */
        if (!checked && lost <= 0.0)
            continue;
        const std::vector<shogi::Move> answers = shogi::generate_legal_moves(replied);
        if (checked)
            features.king = std::max(features.king, answers.empty() ? 1.0 : 0.5);
        if (lost <= 0.0)
            continue;
        worst_loss = std::max(worst_loss, lost);
        /* 同じマスを取り返せる場合は、取った駒の価値を損失から引く。 */
        double regained = 0.0;
        for (const shogi::Move& answer : answers) {
            if (answer.to == reply.to)
                regained = std::max(regained, value_at(replied, answer.to));
        }
        worst_exchange = std::max(worst_exchange, lost - regained);
    }
    features.material = std::min(1.0, worst_loss / kFullLoss);
    features.tactical = std::clamp((worst_exchange - gained) / kFullLoss, 0.0, 1.0);

    const auto before_count = shogi::generate_pseudo_legal_moves(position).size();
    const auto after_count = shogi::generate_pseudo_legal_moves(flip_side(after)).size();
    if (before_count > 0 && after_count < before_count)
        features.mobility = static_cast<double>(before_count - after_count) / static_cast<double>(before_count);
    return features;
}

/* { "責務": "combined_badness: 特徴量を重みで混合する（引数・戻り値・エラーは宣言を参照）" } */
double combined_badness(const MoveFeatures& features, const VariantWeights& weights) noexcept {
    if (weights.king > 0.0 && features.king >= 1.0)
        return 1.0;
    const double total = weights.material + weights.king + weights.tactical + weights.mobility;
    if (!(total > 0.0))
        return 0.0;
    const double sum = weights.material * features.material + weights.king * features.king +
                       weights.tactical * features.tactical + weights.mobility * features.mobility;
    return std::clamp(sum / total, 0.0, 1.0);
}

/* { "責務": "weights_text: 重みをカンマ区切りの文字列にする（引数・戻り値・エラーは宣言を参照）" } */
std::string weights_text(const VariantWeights& weights) {
    std::string text;
    for (const double value : {weights.material, weights.king, weights.tactical, weights.mobility}) {
        std::array<char, 32> buffer{};
        const auto end = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value).ptr;
        if (!text.empty())
            text += ',';
        text.append(buffer.data(), end);
    }
    return text;
}

/* { "責務": "WeightedVariantEvaluator: 重みを検査して評価器を作る（引数・戻り値・エラーは宣言を参照）" } */
WeightedVariantEvaluator::WeightedVariantEvaluator(std::string name, const VariantWeights weights)
    : name_(std::move(name)), weights_(weights) {
    double total = 0.0;
    for (const double value : {weights.material, weights.king, weights.tactical, weights.mobility}) {
        if (!std::isfinite(value) || value < 0.0)
            throw std::invalid_argument("variant weights must be finite and non-negative");
        total += value;
    }
    if (!(total > 0.0))
        throw std::invalid_argument("variant weights must have a positive sum");
}

/* { "責務": "name: 評価器名を返す（引数・戻り値・エラーは宣言を参照）" } */
std::string_view WeightedVariantEvaluator::name() const noexcept {
    return name_;
}

/* { "責務": "evaluate: 合法手ごとの悪さを返す（引数・戻り値・エラーは宣言を参照）" } */
bad_move::BadMoveEvaluation WeightedVariantEvaluator::evaluate(const shogi::Position& position,
                                                               std::span<const shogi::Move> legal_moves) const {
    bad_move::BadMoveEvaluation evaluation;
    for (const shogi::Move& move : legal_moves) {
        bad_move::BadMoveScore score;
        score.move = move;
        score.badness = combined_badness(compute_features(position, move), weights_);
        score.confidence = 1.0;
        evaluation.moves.push_back(score);
    }
    return evaluation;
}

/* { "責務": "make_variant_evaluator: 基準variantの評価器を作る（引数・戻り値・エラーは宣言を参照）" } */
std::unique_ptr<bad_move::BadMoveEvaluator> make_variant_evaluator(const EvaluatorVariant variant) {
    return std::make_unique<WeightedVariantEvaluator>("variant_" + std::string(variant_name(variant)),
                                                      variant_weights(variant));
}

} /* namespace kadoka::random_avoid */
