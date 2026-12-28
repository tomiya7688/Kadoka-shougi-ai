#pragma once

/*
{
  "責務": [
    "シーソーの Pure/Reference 登録表を競技個体 Registry（ParticipantRegistry）へ登録する変換を提供する"
  ],
  "依存": [
    "seesaw_policy（登録表 SeesawReference）",
    "kadoka_shogi_best_manifest（ParticipantRegistry・config hash）"
  ]
}
*/

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/specialty/seesaw_policy.hpp"

#include <cstddef>

namespace kadoka::specialty::seesaw {

/*
{
  "責務": {
    "make_seesaw_participant": "Pure/Reference の1個体を競技個体（Participant）へ変換し、ID を計算して返す"
  },
  "処理": [
    "family を seesaw、layer を raw、kind を classical にする",
    "探索設定（重み・preset・深さ・集約・割引・閾値）を正規化して search_config_hash を作る",
    "オーケストレーター・時間制御は使わないことを設定 map にして hash を作る",
    "participant_id で ID を計算し、validate_participant で検査する"
  ],
  "引数": {
    "reference": "登録する Pure/Reference の個体"
  },
  "戻り値": {
    "participant": "ID を含む有効な競技個体"
  },
  "副作用": [],
  "エラー": {
    "invalid_argument": "個体の内容が validate_participant で不正と判定された場合"
  },
  "補足": [
    "model_version は登録表の版に対応する 1 とする",
    "オーケストレーターと時間制御を使わない個体なので、none の固定値を hash の入力にする"
  ]
}
*/
[[nodiscard]] kadoka::best::Participant make_seesaw_participant(const SeesawReference& reference);

/*
{
  "責務": {
    "register_seesaw_references": "登録表の全個体を ParticipantRegistry へ登録し、登録を試みた件数を返す"
  },
  "処理": [
    "seesaw_references の各個体を make_seesaw_participant で変換する",
    "registry へ登録する（同じ ID は registry が invalid_argument を投げ、既存の個体は変わらない）"
  ],
  "引数": {
    "registry": "登録先の ParticipantRegistry"
  },
  "戻り値": {
    "count": "登録を試みた個体数（登録表の件数）"
  },
  "副作用": {
    "registry": "未登録の個体を追加する（既に登録済みの ID があれば invalid_argument）"
  },
  "エラー": {
    "invalid_argument": "個体の内容が不正な場合、または同じ ID の個体が既に登録済みの場合"
  }
}
*/
std::size_t register_seesaw_references(kadoka::best::ParticipantRegistry& registry);

} // namespace kadoka::specialty::seesaw
