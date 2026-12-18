#pragma once

/* {
  "責務": { "つめるやつの競技個体（#196）": "つめるやつを独立した競技個体として、共通 Registry へ登録できる Participant を作る" },
  "依存": ["kadoka_shogi_best_manifest（Participant・ParticipantRegistry）", "tsumeru_engine.hpp（設定）"],
  "補足": [
    "個体の種別は experimental、層は raw（単一の探索）とする。かたいやつの防御評価とは統合しない",
    "設定のハッシュは設定の文字列を SHA-256 にしたもの。設定を変えると ID も変わる"
  ]
} */

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/tsumeru/tsumeru_engine.hpp"

namespace kadoka::tsumeru {

/* {
  "責務": { "make_tsumeru_participant": "つめるやつの設定から、共通 Registry に登録する個体を作る" },
  "処理": [
    "設定を正規化した文字列を作り、SHA-256 の接頭辞つきハッシュにする",
    "種別 experimental、系統 tsumeru、層 raw、モデル tsumeru（版 tsumeru-v1）として個体を組み立てる",
    "個体の検査（validate_participant）が空でなければ失敗する"
  ],
  "引数": { "config": "つめるやつの設定" },
  "戻り値": { "participant": "登録できる個体" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "個体の検査に失敗した" }
} */
[[nodiscard]] best::Participant make_tsumeru_participant(const TsumeruEngineConfig& config);

} // namespace kadoka::tsumeru
