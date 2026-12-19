#include "kadoka/gaka/art_selector.hpp"

#include "kadoka/movegen.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>

namespace kadoka::gaka {
namespace {

// 理由の文字列
constexpr const char* kReasonNoLegalMoves = "no_legal_moves";
constexpr const char* kReasonSelected = "selected";

} // namespace

/* {
  "責務": "validate_artwork_intent: 作品の意図が目的と整合するか検査する",
  "処理": ["1: Target なら目標画像と識別子があるか確かめる", "2: Free なら目標画像と識別子が無いか確かめる"],
  "引数": "intent: 検査する意図",
  "戻り値": "なし（違反時は例外）",
  "副作用": "なし",
  "エラー": "違反は std::invalid_argument"
} */
void validate_artwork_intent(const ArtworkIntent& intent) {
    if (intent.mode == PaintingMode::Target) {
        if (!intent.target.has_value())
            throw std::invalid_argument("ArtworkIntent: Target Painting requires a target image");
        if (intent.target_id.empty())
            throw std::invalid_argument("ArtworkIntent: Target Painting requires a target_id");
        return;
    }
    if (intent.target.has_value() || !intent.target_id.empty())
        throw std::invalid_argument("ArtworkIntent: Free Painting must not have a target");
}

/* {
  "責務": "similarity_to_target: 画像と目標画像の類似度を [0,1] で求める",
  "処理": ["1: 全81マスの ink と tone の差の二乗を平均する", "2: 平方根を取る", "3: 1 から引き [0,1] に頭打ちにする"],
  "引数": ["image: 比べる画像", "target: 目標画像"],
  "戻り値": "類似度 [0,1]（同一なら1）",
  "副作用": "なし",
  "エラー": "なし"
} */
double similarity_to_target(const ArtImage& image, const ArtImage& target) {
    double sum = 0.0;
    for (std::size_t i = 0; i < kArtCellCount; ++i) {
        const double ink_diff = image.ink[i] - target.ink[i];
        const double tone_diff = image.tone[i] - target.tone[i];
        sum += ink_diff * ink_diff + tone_diff * tone_diff;
    }
    // ink と tone の 2 チャンネル分で割る
    const double rms = std::sqrt(sum / (2.0 * kArtCellCount));
    return std::clamp(1.0 - rms, 0.0, 1.0);
}

/* {
  "責務": "select_free_painting: 合法手のうち手後の ArtScore が最大の手を選ぶ（Free Painting）",
  "処理": ["1: 合法手を生成する", "2: 各手の後を描いて ArtScore を求める", "3: 厳密に大きい時だけ更新し同点は先の手を残す", "4: 結果を返す"],
  "引数": ["position: 現局面", "preset: 描画の preset", "config: 絵評価器の設定"],
  "戻り値": "SelectionResult（合法手が無ければ move は nullopt）",
  "副作用": "なし",
  "エラー": "設定が不正なら std::invalid_argument"
} */
SelectionResult select_free_painting(const shogi::Position& position, RenderPreset preset,
                                     const ArtEvaluatorConfig& config) {
    validate_art_evaluator_config(config);
    const std::vector<shogi::Move> moves = shogi::generate_legal_moves(position);

    SelectionResult result;
    result.candidates = moves.size();
    if (moves.empty()) {
        result.reason = kReasonNoLegalMoves;
        return result;
    }

    bool first = true;
    for (const shogi::Move& move : moves) {
        const shogi::Position after = position.after_move(move);
        const ArtScoreResult scored = art_score_of_position(after, preset, config);
        if (first || scored.score > result.value) {
            result.move = move;
            result.value = scored.score;
            result.art_score = scored.score;
            first = false;
        }
    }
    result.reason = kReasonSelected;
    return result;
}

/* {
  "責務": "select_target_painting: 合法手のうち手後の目標類似度が最大の手を選ぶ（Target Painting）",
  "処理": ["1: 意図を検査する", "2: 合法手を生成する", "3: 各手の後を描いて目標との類似度を求める", "4: 厳密に大きい時だけ更新し同点は先の手を残す", "5: 結果を返す"],
  "引数": ["position: 現局面", "preset: 描画の preset", "intent: 作品の意図（Target）", "config: 絵評価器の設定"],
  "戻り値": "SelectionResult（value と similarity は類似度）",
  "副作用": "なし",
  "エラー": "意図が不正なら std::invalid_argument"
} */
SelectionResult select_target_painting(const shogi::Position& position, RenderPreset preset,
                                       const ArtworkIntent& intent, const ArtEvaluatorConfig& config) {
    validate_artwork_intent(intent);
    if (intent.mode != PaintingMode::Target)
        throw std::invalid_argument("select_target_painting: intent must be Target");
    validate_art_evaluator_config(config);

    const std::vector<shogi::Move> moves = shogi::generate_legal_moves(position);
    SelectionResult result;
    result.candidates = moves.size();
    if (moves.empty()) {
        result.reason = kReasonNoLegalMoves;
        return result;
    }

    bool first = true;
    for (const shogi::Move& move : moves) {
        const shogi::Position after = position.after_move(move);
        const ArtImage image = render_board_art(after, preset);
        const double similarity = similarity_to_target(image, *intent.target);
        if (first || similarity > result.value) {
            result.move = move;
            result.value = similarity;
            result.similarity = similarity;
            result.art_score = evaluate_art(image, config).score;
            first = false;
        }
    }
    result.reason = kReasonSelected;
    return result;
}

/* {
  "責務": "compute_art_progress: 1 手による作品の進み（ArtProgress）を求める",
  "処理": ["1: 意図があれば検査する", "2: 手前と手後の ArtScore の差を求める", "3: 目標があれば類似度と完成度の差を求める"],
  "引数": ["before: 手前の局面", "move: 指す合法手（呼び出し側が合法性を保証する）", "preset: 描画の preset", "config: 絵評価器の設定", "intent: 作品の意図（Free なら nullptr）"],
  "戻り値": "ArtProgress",
  "副作用": "なし",
  "エラー": "設定や意図が不正なら std::invalid_argument"
} */
ArtProgress compute_art_progress(const shogi::Position& before, const shogi::Move& move, RenderPreset preset,
                                 const ArtEvaluatorConfig& config, const ArtworkIntent* intent) {
    validate_art_evaluator_config(config);
    if (intent != nullptr)
        validate_artwork_intent(*intent);

    const shogi::Position after = before.after_move(move);
    const ArtImage image_before = render_board_art(before, preset);
    const ArtImage image_after = render_board_art(after, preset);

    ArtProgress progress;
    progress.art_score_before = evaluate_art(image_before, config).score;
    progress.art_score_after = evaluate_art(image_after, config).score;
    progress.art_progress = progress.art_score_after - progress.art_score_before;

    if (intent != nullptr && intent->mode == PaintingMode::Target) {
        const double before_similarity = similarity_to_target(image_before, *intent->target);
        const double after_similarity = similarity_to_target(image_after, *intent->target);
        progress.similarity_before = before_similarity;
        progress.similarity_after = after_similarity;
        progress.completion = after_similarity - before_similarity;
    }
    return progress;
}

} // namespace kadoka::gaka
