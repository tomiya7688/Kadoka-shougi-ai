#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/m2cts/m2cts.hpp"

#include <string_view>

namespace kadoka::shogi::m2cts {

// Registry 上の識別子。個人名・性格は未確定のため暫定の機能名とする（#435）
inline constexpr std::string_view kM2ctsRegistryId = "ryumon_m2cts";

/*
{
  "責務": { "make_m2cts_participant": "設定・bundle・Router から ParticipantRegistry に登録する競技個体を作る" },
  "処理": [
    "family と model_id に Registry ID を入れ、種別 classical・層 raw にする",
    "bundle 版・Router 版・探索設定・選択方式を search_config_hash に入れる",
    "config や版が変わると個体 ID も変わる"
  ],
  "引数": { "config": "探索設定", "bundle_version": "bundle 版", "router_version": "Router 版" },
  "戻り値": { "participant": "config hash と ID を設定した個体" }
}
*/
[[nodiscard]] best::Participant make_m2cts_participant(const M2ctsConfig& config, const std::string& bundle_version,
                                                       const std::string& router_version);

/*
{
  "責務": { "register_m2cts_participant": "個体を作って共通 ParticipantRegistry へ登録する" },
  "引数": { "registry": "登録先", "config": "探索設定", "bundle_version": "bundle 版", "router_version": "Router 版" },
  "戻り値": { "participant": "登録した個体" },
  "副作用": { "registry": "個体が追加される" },
  "エラー": { "std::invalid_argument": "同じ ID が登録済み、または個体が不正" }
}
*/
best::Participant register_m2cts_participant(best::ParticipantRegistry& registry, const M2ctsConfig& config,
                                             const std::string& bundle_version, const std::string& router_version);

} // namespace kadoka::shogi::m2cts
