#include "kadoka/mine_fox/player_adapter.hpp"

#include "kadoka/runtime/player_api.hpp"

namespace kadoka::shogi::mine_fox {

/*
{
  "責務": { "answer_player_observation": "観測 JSON から行動 JSON を作る" },
  "引数": { "engine": "コンの Engine", "observation_json": "観測 JSON" },
  "戻り値": { "action_json": "行動 JSON" },
  "副作用": { "engine": "乱数列と trace が更新される" },
  "エラー": { "std::invalid_argument": "観測 JSON が不正" }
}
*/
std::string answer_player_observation(FoxEngine& engine, std::string_view observation_json) {
    const runtime::PlayerObservation observation = runtime::deserialize_player_observation(observation_json);
    const Position position = Position::from_sfen(observation.sfen);
    const SearchResult result = engine.search(position, SearchLimits{});
    // 合法手を選べた時だけ depth が 1 になる。それ以外は投了として返す。
    return runtime::serialize_player_action(result.depth > 0 ? runtime::PlayerAction::move_action(result.best_move)
                                                             : runtime::PlayerAction::resign_action());
}

/*
{
  "責務": { "make_fox_package_manifest": "AI Package の権限・資源の宣言を作る" },
  "引数": { "observation_path": "観測ファイル", "checkpoint_path": "checkpoint。空なら要求しない" },
  "戻り値": { "manifest": "ManifestPermissions" }
}
*/
ai_package::ManifestPermissions make_fox_package_manifest(const std::string& observation_path,
                                                          const std::string& checkpoint_path) {
    ai_package::ManifestPermissions manifest;
    manifest.permissions.push_back(
        {ai_package::PermissionKind::filesystem, observation_path, "対局の観測 JSON を読むため"});
    if (!checkpoint_path.empty()) {
        manifest.permissions.push_back(
            {ai_package::PermissionKind::filesystem, checkpoint_path, "学習済みの経験表を読むため"});
    }
    manifest.resources.push_back({ai_package::ResourceKind::cpu_cores, 1, "", "1 コアで着手を選ぶため"});
    return manifest;
}

} // namespace kadoka::shogi::mine_fox
