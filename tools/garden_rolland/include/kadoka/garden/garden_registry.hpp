#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/garden/garden_engine.hpp"

#include <vector>

namespace kadoka::shogi::garden {

/*
{
  "責務": { "make_garden_participant": "設定から ParticipantRegistry に登録する競技個体を作る" },
  "処理": [
    "family と model_id に Registry ID を入れ、種別 classical・層 raw にする",
    "機能のビットと閾値を search_config_hash に入れる",
    "個体 ID を生成する"
  ],
  "引数": { "config": "個体の機能と閾値", "id": "個体 ID に使う名前（garden_rolland か Pure の ID）" },
  "戻り値": { "participant": "config hash と ID を設定した個体" }
}
*/
[[nodiscard]] best::Participant make_garden_participant(const GardenEngineConfig& config, std::string_view id);

/*
{
  "責務": { "make_pure_garden_participant": "Pure/Reference の個体を作る" },
  "引数": { "variant": "個体の種類" },
  "戻り値": { "participant": "Pure/Reference の個体" }
}
*/
[[nodiscard]] best::Participant make_pure_garden_participant(PureVariant variant);

/*
{
  "責務": { "register_garden_participants": "空中庭園ロールランドと Pure/Reference の個体を共通 ParticipantRegistry へ登録する" },
  "処理": ["本体の個体を 1 件、Pure/Reference を 6 件、順に登録する"],
  "引数": { "registry": "登録先の共通 Registry", "config": "本体の機能と閾値" },
  "戻り値": { "participants": "登録した個体の列（本体が先頭）" },
  "副作用": { "registry": "個体が追加される" },
  "エラー": { "std::invalid_argument": "同じ ID が登録済み、または個体が不正" }
}
*/
std::vector<best::Participant> register_garden_participants(best::ParticipantRegistry& registry,
                                                            const GardenEngineConfig& config = {});

} /* namespace kadoka::shogi::garden */
