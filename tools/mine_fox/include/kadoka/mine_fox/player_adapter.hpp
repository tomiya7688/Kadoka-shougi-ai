#pragma once

#include "kadoka/ai_package/manifest_permissions.hpp"
#include "kadoka/mine_fox/fox_engine.hpp"

#include <string>
#include <string_view>

namespace kadoka::shogi::mine_fox {

/*
{
  "責務": { "answer_player_observation": "Player API の観測 JSON を受け、コンの行動 JSON を返す" },
  "処理": [
    "観測 JSON を検証して SFEN から局面を作る。観測の履歴や時計は判断に使わない",
    "合法手があれば move、終局または合法手が無ければ resign の PlayerAction にする"
  ],
  "引数": { "engine": "コンの Engine", "observation_json": "kadoka.player_observation の JSON" },
  "戻り値": { "action_json": "kadoka.player_action の JSON" },
  "副作用": { "engine": "乱数列と trace が更新される" },
  "エラー": { "std::invalid_argument": "観測 JSON が不正" }
}
*/
[[nodiscard]] std::string answer_player_observation(FoxEngine& engine, std::string_view observation_json);

/*
{
  "責務": { "make_fox_package_manifest": "コンを AI Package として起動するための権限・資源の宣言を作る" },
  "処理": [
    "読み取りは観測ファイルと checkpoint だけを要求し、ネットワーク・子プロセス・GPU は要求しない",
    "CPU は 1 コアを要求する（#504 の 1 コア指定）"
  ],
  "引数": {
    "observation_path": "観測 JSON の絶対パス",
    "checkpoint_path": "checkpoint の絶対パス。空なら未学習で動くので要求しない"
  },
  "戻り値": { "manifest": "ManifestPermissions" }
}
*/
[[nodiscard]] ai_package::ManifestPermissions make_fox_package_manifest(const std::string& observation_path,
                                                                        const std::string& checkpoint_path);

} // namespace kadoka::shogi::mine_fox
