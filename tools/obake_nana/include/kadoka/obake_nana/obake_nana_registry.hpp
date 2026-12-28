#pragma once

/*
{
  "責務": [
    "夜のおばけ なな の設定を競技個体（Participant）へ変換し、ParticipantRegistry へ登録する変換を提供する"
  ],
  "依存": [
    "obake_nana（ObakeNanaConfig）",
    "kadoka_shogi_best_manifest（ParticipantRegistry・config hash）"
  ]
}
*/

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/obake_nana/obake_nana.hpp"

namespace kadoka::shogi::obake_nana {

/*
{
  "責務": {
    "make_obake_nana_participant": "ObakeNanaConfig を競技個体（Participant）へ変換し、ID を計算して返す"
  },
  "処理": [
    "family を obake_nana、layer を raw、kind を classical にする",
    "seed・period・initial_phase・prefer_win_opportunity を正規化して search_config_hash を作る",
    "オーケストレーターと時間制御は使わないことを固定値として hash にする",
    "participant_id で ID を計算し、validate_participant で検査する"
  ],
  "引数": {
    "config": "登録する夜のおばけ なな の設定"
  },
  "戻り値": {
    "participant": "ID を含む有効な競技個体"
  },
  "副作用": [],
  "エラー": {
    "std::invalid_argument": "config.period が 0、または個体の内容が validate_participant で不正な場合"
  },
  "補足": [
    "model_version は基本版の版番号 1 とする（#467）",
    "リーグの対局ハーネスと固有評価は未達のため、このissueでは Registry 登録までを扱う"
  ]
}
*/
[[nodiscard]] kadoka::best::Participant make_obake_nana_participant(const ObakeNanaConfig& config);

/*
{
  "責務": {
    "register_obake_nana": "夜のおばけ なな の個体を ParticipantRegistry へ登録し、登録した個体の ID を返す"
  },
  "処理": [
    "make_obake_nana_participant で個体を作る",
    "registry へ登録する（同じ ID が既にある場合は registry が invalid_argument を投げ、既存の個体は変わらない）"
  ],
  "引数": {
    "registry": "登録先の ParticipantRegistry",
    "config": "登録する設定"
  },
  "戻り値": {
    "id": "登録した個体の ID"
  },
  "副作用": {
    "registry": "未登録の個体を追加する"
  },
  "エラー": {
    "std::invalid_argument": "個体の内容が不正な場合、または同じ ID の個体が既に登録済みの場合"
  }
}
*/
[[nodiscard]] kadoka::best::ParticipantId register_obake_nana(kadoka::best::ParticipantRegistry& registry,
                                                              const ObakeNanaConfig& config);

} // namespace kadoka::shogi::obake_nana
