#pragma once

/* {
  "責務": "Gaka の競技個体（#317 の ParticipantRegistry へ登録する Participant）を、preset と設定から作る入口を提供する",
  "依存": ["kadoka_shogi_best_manifest（Participant・ParticipantRegistry・設定 hash）", "gaka の board_art_renderer・art_evaluator・art_guard"]
} */

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/gaka/art_evaluator.hpp"
#include "kadoka/gaka/art_guard.hpp"
#include "kadoka/gaka/board_art_renderer.hpp"

namespace kadoka::gaka {

/* {
  "責務": "make_gaka_participant: 描画 preset・絵評価器の設定・ガード preset から Gaka の Participant を作り、再現可能な ID を付ける",
  "処理": ["1: 設定・epsilon を検査する", "2: 描画・評価・ガードの設定を正規化した map から search_config_hash を作る", "3: 系統 experimental、層 raw、family gaka で Participant を組み立てる", "4: participant_id で ID を付けて返す"],
  "引数": ["preset: 描画の preset", "config: 絵評価器の設定", "guard: ガード preset", "epsilon: NearEqual の許容差（Pure では hash に入れない）"],
  "戻り値": "ID つきの Participant（ParticipantRegistry::register_participant に渡せる）",
  "副作用": "なし",
  "エラー": "設定や epsilon が不正なら std::invalid_argument"
} */
[[nodiscard]] best::Participant make_gaka_participant(RenderPreset preset, const ArtEvaluatorConfig& config,
                                                      StrengthGuard guard, double epsilon);

} // namespace kadoka::gaka
