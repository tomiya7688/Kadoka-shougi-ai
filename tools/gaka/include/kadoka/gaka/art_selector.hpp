#pragma once

/* {
  "責務": "Gaka の Free Painting / Target Painting の 1 手選択、ArtworkIntent、ArtProgress を提供する",
  "依存": ["kadoka_shogi_core（Position・Move・合法手生成）", "gaka の board_art_renderer・art_evaluator"]
} */

#include "kadoka/gaka/art_evaluator.hpp"
#include "kadoka/gaka/board_art_renderer.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace kadoka::gaka {

/* {
  "責務": "PaintingMode: 作品の目的（目標画像なし、または目標画像あり）を表す",
  "補足": "Free: 目標なし（ArtScore を最大化）。Target: 目標画像との類似度を最大化"
} */
enum class PaintingMode : std::uint8_t {
    Free = 0,
    Target,
};

/* {
  "責務": "ArtworkIntent: 一局の中で保持する作品の意図（一局の中で変えない）を表す",
  "フィールド": ["mode: 作品の目的", "target_id: 目標画像の識別子（Target のとき必須。Free では空）", "target: 目標画像（Target のとき必須。描画 preset と同じ空間の ArtImage）", "composition_goal: 構図の目標の説明（telemetry 用の自由記述）", "style: 様式の説明（自由記述）"],
  "副作用": "なし",
  "エラー": "validate_artwork_intent で検査する"
} */
struct ArtworkIntent {
    PaintingMode mode{PaintingMode::Free};
    std::string target_id{};
    std::optional<ArtImage> target{};
    std::string composition_goal{};
    std::string style{};
};

/* {
  "責務": "SelectionResult: 1 手選択の結果（選ばれた手・値・内訳・候補数・理由）を保持する",
  "フィールド": ["move: 選ばれた手（合法手が無ければ nullopt）", "value: 選択に使った値（Free は ArtScore、Target は類似度）", "art_score: 選ばれた手の後の ArtScore", "similarity: Target のときの類似度（Free では nullopt）", "candidates: 合法手の数", "reason: 理由（no_legal_moves・selected の文字列）"],
  "副作用": "なし",
  "エラー": "なし"
} */
struct SelectionResult {
    std::optional<shogi::Move> move{};
    double value{0.0};
    double art_score{0.0};
    std::optional<double> similarity{};
    std::size_t candidates{0};
    std::string reason{};
};

/* {
  "責務": "ArtProgress: 1 手による作品の進みを表す（ArtScore の差と、Target の完成度の差）",
  "フィールド": "[art_score_before][art_score_after][art_progress = after - before] [similarity_before][similarity_after][completion = after - before]（Target のときだけ値あり）",
  "副作用": "なし",
  "エラー": "なし"
} */
struct ArtProgress {
    double art_score_before{0.0};
    double art_score_after{0.0};
    double art_progress{0.0};
    std::optional<double> similarity_before{};
    std::optional<double> similarity_after{};
    std::optional<double> completion{};
};

/* {
  "責務": "validate_artwork_intent: 作品の意図が目的と整合するか検査する",
  "処理": ["1: Target なら目標画像があるか確かめる", "2: Target なら目標の識別子が空でないか確かめる", "3: Free なら目標画像が無いか確かめる"],
  "引数": "intent: 検査する意図",
  "戻り値": "なし（違反時は例外）",
  "副作用": "なし",
  "エラー": "違反は std::invalid_argument"
} */
void validate_artwork_intent(const ArtworkIntent& intent);

/* {
  "責務": "similarity_to_target: 画像と目標画像の類似度を [0,1] で求める（ink と tone の二乗平均根距離を 1 から引く）",
  "処理": ["1: 全81マスの ink と tone の差の二乗を平均する", "2: 平方根を取る", "3: 1 から引き [0,1] に頭打ちにする"],
  "引数": ["image: 比べる画像", "target: 目標画像"],
  "戻り値": "類似度 [0,1]（同一なら1）",
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] double similarity_to_target(const ArtImage& image, const ArtImage& target);

/* {
  "責務": "select_free_painting: 合法手のうち手後の ArtScore が最大の手を選ぶ（Free Painting）",
  "処理": ["1: 合法手を生成する", "2: 各手の後を描いて ArtScore を求める", "3: 同点は先に出た手を残す", "4: 結果を返す"],
  "引数": ["position: 現局面", "preset: 描画の preset", "config: 絵評価器の設定"],
  "戻り値": "SelectionResult（合法手が無ければ move は nullopt）",
  "副作用": "なし",
  "エラー": "設定が不正なら std::invalid_argument"
} */
[[nodiscard]] SelectionResult select_free_painting(const shogi::Position& position, RenderPreset preset,
                                                   const ArtEvaluatorConfig& config);

/* {
  "責務": "select_target_painting: 合法手のうち手後の目標類似度が最大の手を選ぶ（Target Painting）",
  "処理": ["1: 意図を検査する", "2: 合法手を生成する", "3: 各手の後を描いて目標との類似度を求める", "4: 同点は先に出た手を残す", "5: 結果を返す"],
  "引数": ["position: 現局面", "preset: 描画の preset", "intent: 作品の意図（Target）", "config: 絵評価器の設定"],
  "戻り値": "SelectionResult（value は類似度、similarity に同じ値を入れる）",
  "副作用": "なし",
  "エラー": "意図が不正なら std::invalid_argument"
} */
[[nodiscard]] SelectionResult select_target_painting(const shogi::Position& position, RenderPreset preset,
                                                     const ArtworkIntent& intent, const ArtEvaluatorConfig& config);

/* {
  "責務": "compute_art_progress: 1 手による作品の進み（ArtProgress）を求める",
  "処理": ["1: 手前と手後の局面を描く", "2: ArtScore の差を求める", "3: 目標があれば類似度と完成度の差を求める"],
  "引数": ["before: 手前の局面", "move: 指す合法手（呼び出し側が合法性を保証する）", "preset: 描画の preset", "config: 絵評価器の設定", "intent: 作品の意図（Free なら nullptr でよい）"],
  "戻り値": "ArtProgress",
  "副作用": "なし",
  "エラー": "設定や意図が不正なら std::invalid_argument"
} */
[[nodiscard]] ArtProgress compute_art_progress(const shogi::Position& before, const shogi::Move& move,
                                               RenderPreset preset, const ArtEvaluatorConfig& config,
                                               const ArtworkIntent* intent);

} // namespace kadoka::gaka
