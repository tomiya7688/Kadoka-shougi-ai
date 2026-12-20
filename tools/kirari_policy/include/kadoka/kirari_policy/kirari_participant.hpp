#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/kirari_policy/kirari_policy.hpp"

#include <string_view>

namespace kadoka::shogi::kirari {

// Registry 上の識別子。Issue #469 の個体名として固定する（暫定）
inline constexpr std::string_view kKirariRegistryId = "kirari_policy";

/*
{
  "責務": { "make_kirari_participant": "設定から ParticipantRegistry に登録する競技個体を作る" },
  "処理": [
    "family と model_id に Registry ID を入れ、種別 classical・層 raw にする",
    "入力幅・初期重み・選択方式の設定を search_config_hash に入れる",
    "orchestrator と時間設定の hash を作り、個体 ID を生成する"
  ],
  "引数": { "config": "個体の設定" },
  "戻り値": { "participant": "config hash と ID を設定した個体" },
  "補足": [
    "学習済み重みは未達のため hash に含めない。現在の重みは seed と init_scale で決まる（#469）",
    "同じ設定なら同じ ID になり、設定が変われば ID も変わる"
  ]
}
*/
[[nodiscard]] kadoka::best::Participant make_kirari_participant(const KirariPolicyConfig& config = {});

/*
{
  "責務": { "register_kirari_participant": "個体を作って共通 ParticipantRegistry へ登録する" },
  "引数": { "registry": "登録先の共通 Registry", "config": "個体の設定" },
  "戻り値": { "participant": "登録した個体" },
  "副作用": { "registry": "個体が追加される" },
  "エラー": { "std::invalid_argument": "同じ ID が登録済み、または個体が不正" }
}
*/
kadoka::best::Participant register_kirari_participant(kadoka::best::ParticipantRegistry& registry,
                                                      const KirariPolicyConfig& config = {});

} // namespace kadoka::shogi::kirari
