#pragma once

// {
//   責務: [ユキムラ（Issue #305）を競技個体Registry（AI Pool / League 登録の入口）へ載せるための個体を作る],
//   依存: [kadoka_yuki] [kadoka_shogi_best_manifest（ParticipantRegistry・設定hash）]
// }

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/yuki/yuki_search.hpp"

#include <cstdint>
#include <string>

namespace kadoka::yuki {

/*
{
  "責務": {
    "search_config_hash": "探索構成を設定mapにして SHA-256 の設定hashにする"
  },
  "処理": [
    "探索構成を設定mapにして SHA-256 の設定hashにする"
  ],
  "引数": {
    "options": "探索構成"
  },
  "戻り値": {
    "値": "sha256:+16進64桁"
  }
}
*/
[[nodiscard]] std::string search_config_hash(const YukiOptions& options);

/*
{
  "責務": {
    "make_yuki_participant": "ユキムラの競技個体を作る（重みの識別・探索構成・時間制御から個体IDを決める）"
  },
  "処理": [
    "ユキムラの競技個体を作る（重みの識別・探索構成・時間制御から個体IDを決める）"
  ],
  "引数": {
    "model_version": "重みの識別（sha256 など）",
    "options": "探索構成",
    "time_control": "時間制御の説明（例: nodes=20000）"
  },
  "戻り値": {
    "値": "ID設定済みの Participant"
  }
}
*/
[[nodiscard]] best::Participant make_yuki_participant(const std::string& model_version, const YukiOptions& options,
                                                      const std::string& time_control);

} // namespace kadoka::yuki
