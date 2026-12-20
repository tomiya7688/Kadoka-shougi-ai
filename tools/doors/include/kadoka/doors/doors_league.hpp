#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/doors/doors_engine.hpp"
#include "kadoka/doors/doors_network.hpp"

#include <cstdint>
#include <string_view>

namespace kadoka::shogi::doors {

// Registry 上の識別子（Direct Policy Mode）。Issue #320 の参加者 ID として固定する。
inline constexpr std::string_view kDoorsDirectRegistryId = "doors_direct_policy";
// Registry 上の識別子（固定予算の Policy/Value Search Mode）。
inline constexpr std::string_view kDoorsSearchRegistryId = "doors_policy_value_search";

/*
{
  "責務": { "DoorsMode": "Doors の 2 つの運用形態を表す" },
  "補足": ["Direct Policy は順伝播 1 回。Policy/Value Search は予算つきの探索。両方を League へ登録する（#320）"]
}
*/
enum class DoorsMode : std::uint8_t {
    DirectPolicy,
    PolicyValueSearch,
};

/*
{
  "責務": { "DoorsParticipantConfig": "League 参加個体の規模・運用形態・予算・乱数の種を保持する" },
  "フィールド": {
    "preset": "規模（tiny から experimental）",
    "mode": "運用形態",
    "seed": "重みの初期化の乱数の種",
    "node_limit": "Policy/Value Search の予算。Direct Policy では使わない（既定 #320 の暫定値）"
  }
}
*/
struct DoorsParticipantConfig {
    DoorsPreset preset{DoorsPreset::Tiny};
    DoorsMode mode{DoorsMode::DirectPolicy};
    std::uint64_t seed{1};
    std::uint64_t node_limit{kDoorsDefaultNodeLimit};
};

/*
{
  "責務": { "make_doors_participant": "設定から ParticipantRegistry に登録する参加個体を作る" },
  "処理": [
    "family を運用形態の Registry ID、model_id を Registry ID と規模名の組にする",
    "種別は experimental にする（学習が未実装のため未学習の重みを使う。#320）",
    "規模・乱数の種・予算・入力と出力の次元を search_config_hash に入れる",
    "個体 ID を設定から作る"
  ],
  "引数": { "config": "参加個体の設定" },
  "戻り値": { "participant": "config hash と ID を設定した個体" },
  "補足": ["Direct Policy では node_limit を hash に入れない（予算を使わないため）"]
}
*/
[[nodiscard]] best::Participant make_doors_participant(const DoorsParticipantConfig& config);

/*
{
  "責務": { "register_doors_participant": "個体を作って共通 ParticipantRegistry へ登録する" },
  "引数": { "registry": "登録先の共通 Registry", "config": "個体の設定" },
  "戻り値": { "participant": "登録した個体" },
  "副作用": { "registry": "個体が追加される" },
  "エラー": { "std::invalid_argument": "同じ ID が登録済み、または個体が不正" }
}
*/
best::Participant register_doors_participant(best::ParticipantRegistry& registry, const DoorsParticipantConfig& config);

} // namespace kadoka::shogi::doors
