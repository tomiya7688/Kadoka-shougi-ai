#pragma once

/* {
  "責務": "Gaka の最終作品 artifact（対局の制作過程と作品 metadata）の記録と JSON 化を提供する",
  "依存": ["kadoka_shogi_core（Position）", "gaka の art_evaluator・art_selector・board_art_renderer"]
} */

#include "kadoka/gaka/art_evaluator.hpp"
#include "kadoka/gaka/art_selector.hpp"
#include "kadoka/gaka/board_art_renderer.hpp"
#include "kadoka/position.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::gaka {

/* {
  "責務": "GakaArtwork: 作品 metadata と制作過程（初期盤面・途中盤面・最終盤面の SFEN と進みの曲線）を保持する",
  "フィールド": ["game_id: 対局の識別子", "renderer_version: 描画器の版", "preset: 描画 preset の識別子", "evaluator_version: 絵評価器の版", "mode: free または target", "target_id: 目標画像の識別子（Free では nullopt）", "final_art_score: 最終盤面の ArtScore", "final_position: 最終盤面の SFEN", "move_count: 記録した手数", "art_progress_curve: 1手ごとの ArtProgress（art_progress）の列", "progress_sfens: 初期盤面から最終盤面までの SFEN の列（制作過程）"],
  "副作用": "なし",
  "エラー": "なし"
} */
struct GakaArtwork {
    std::string game_id{};
    int renderer_version{kBoardArtRendererVersion};
    std::string preset{};
    int evaluator_version{kArtEvaluatorVersion};
    std::string mode{};
    std::optional<std::string> target_id{};
    double final_art_score{0.0};
    std::string final_position{};
    std::size_t move_count{0};
    std::vector<double> art_progress_curve{};
    std::vector<std::string> progress_sfens{};
};

/* {
  "責務": "ArtworkRecorder: 対局の進行に合わせて制作過程を記録し、作品 artifact を作る",
  "フィールド": ["preset_: 描画 preset", "config_: 絵評価器の設定", "intent_: 作品の意図", "artwork_: 記録中の作品"],
  "副作用": "start と record で内部の記録を書き換える",
  "エラー": "生成時に意図と設定を検査する"
} */
class ArtworkRecorder {
  public:
    /* {
      "責務": "ArtworkRecorder: 描画 preset・評価設定・意図を受け取り、記録器を作る",
      "処理": ["1: 設定と意図を検査する", "2: 空の記録で始める"],
      "引数": ["preset: 描画 preset", "config: 絵評価器の設定", "intent: 作品の意図"],
      "戻り値": "なし（コンストラクタ）",
      "副作用": "なし",
      "エラー": "不正な設定や意図は std::invalid_argument"
    } */
    ArtworkRecorder(RenderPreset preset, ArtEvaluatorConfig config, ArtworkIntent intent);

    /* {
      "責務": "start: 初期盤面から記録を始める",
      "処理": ["1: 記録を空にする", "2: 初期盤面の SFEN を制作過程に入れる", "3: 初期盤面の ArtScore を最終値の仮置きにする（#370）"],
      "引数": "initial: 初期盤面",
      "戻り値": "なし",
      "副作用": "記録を書き換える",
      "エラー": "なし"
    } */
    void start(const shogi::Position& initial);

    /* {
      "責務": "record: 1手後の盤面と進みを記録する",
      "処理": ["1: 盤面の SFEN を制作過程に入れる", "2: 進みを曲線に入れる", "3: 最終 ArtScore と手数を更新する"],
      "引数": ["after: 指した後の盤面", "art_progress: その手の ArtProgress（art_progress）"],
      "戻り値": "なし",
      "副作用": "記録を書き換える",
      "エラー": "なし"
    } */
    void record(const shogi::Position& after, double art_progress);

    /* {
      "責務": "finish: 記録から作品 artifact を作る",
      "処理": ["1: 作品の metadata を埋める", "2: 制作過程と曲線を写す"],
      "引数": "game_id: 対局の識別子",
      "戻り値": "GakaArtwork",
      "副作用": "なし",
      "エラー": "start の前に呼ぶと std::logic_error"
    } */
    [[nodiscard]] GakaArtwork finish(const std::string& game_id) const;

  private:
    RenderPreset preset_;
    ArtEvaluatorConfig config_;
    ArtworkIntent intent_;
    GakaArtwork artwork_{};
    bool started_{false};
};

/* {
  "責務": "artwork_to_json: 作品 artifact を JSON 文字列にする（キーは英語、値は決定的な表記）",
  "処理": ["1: 各フィールドを JSON の型で書く", "2: 文字列は必要な文字だけ逃がす", "3: 有限でない数値は拒否する"],
  "引数": "artwork: 作品 artifact",
  "戻り値": "JSON 文字列",
  "副作用": "なし",
  "エラー": "有限でない数値は std::invalid_argument"
} */
[[nodiscard]] std::string artwork_to_json(const GakaArtwork& artwork);

} // namespace kadoka::gaka
