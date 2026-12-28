#pragma once

/*
{
  "責務": "案山子のユキナの参加者登録（Raw/Integrated/Full・Pure/Reference）、不一致データの収集と保存、Dashboard用JSONを提供する",
  "依存": ["kadoka_shogi_yukina_network", "kadoka_shogi_best_manifest"],
  "補足": ["Dashboardの画面（#323）とMerry（#16）への接続は未接続（#404）"]
}
*/

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/yukina_fusion/network.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace kadoka::yukina_fusion {

/*
{
  "責務": "参加者識別子に対応する推論の切り替えを返す",
  "引数": { "participant_id": "#317とablationの参加者識別子" },
  "戻り値": { "request": "使う枝と探索幅。未定義の識別子ならnullopt" }
}
*/
[[nodiscard]] std::optional<DecisionRequest> participant_request(std::string_view participant_id);

/*
{
  "責務": { "ParticipantSettings": "Registry登録に必要な版と設定hashを保持する" },
  "フィールド": {
    "model_version": "重みの版",
    "search_config_hash": "探索設定のhash",
    "orchestrator_config_hash": "orchestrator設定のhash",
    "time_control_config_hash": "時間制御設定のhash"
  }
}
*/
struct ParticipantSettings {
    std::string model_version;
    std::string search_config_hash;
    std::string orchestrator_config_hash;
    std::string time_control_config_hash;
};

/*
{
  "責務": "全参加者（7識別子 x Raw/Integrated/Full）をRegistryへ登録する",
  "処理": ["pure_で始まる識別子はfamily yukina_pure、ablation（Reference）はfamily yukinaにする", "層ごとに別の個体IDで登録する"],
  "引数": { "registry": "登録先", "settings": "版と設定hash" },
  "エラー": { "std::invalid_argument": "設定が不正、または重複登録" }
}
*/
void register_yukina_participants(kadoka::best::ParticipantRegistry& registry, const ParticipantSettings& settings);

/*
{
  "責務": "CNN単独とGNN単独の最善手を比べ、不一致なら局面をデータ集合へ追加する",
  "引数": { "network": "推論器", "position": "局面", "dataset": "追加先" },
  "戻り値": { "added": "追加したらtrue。一致・合法手なし・登録済みならfalse" }
}
*/
bool collect_disagreement(const YukinaNetwork& network, const kadoka::shogi::Position& position,
                          DisagreementDataset& dataset);

/*
{
  "責務": "不一致データ集合をTSV（1行目は版）へ変換する",
  "引数": { "dataset": "保存する集合" },
  "戻り値": { "text": "kadoka.yukina_disagreement.v1 の本文" },
  "エラー": { "std::invalid_argument": "欄にタブか改行がある" }
}
*/
[[nodiscard]] std::string serialize_disagreements(const DisagreementDataset& dataset);

/*
{
  "責務": "TSVから不一致データ集合を復元する",
  "引数": { "text": "serialize_disagreementsの形式の本文" },
  "戻り値": { "dataset": "復元した集合" },
  "エラー": { "std::invalid_argument": "版の不一致、欄の数の不正、記録の不正" }
}
*/
[[nodiscard]] DisagreementDataset parse_disagreements(std::string_view text);

/*
{
  "責務": "Fusion Dashboard用の1局面の診断JSONを作る",
  "処理": [
    "融合・CNN単独・GNN単独を推論し、最善手と単独枝との差（Policyの全変動距離）を出す",
    "ゲートと両枝の差のheatmap、関係の種類ごとの寄与（除いた時の全変動距離）、区間時間を出す"
  ],
  "引数": {
    "network": "推論器",
    "position": "局面",
    "layer": "Raw/Integrated/Fullの表示区分",
    "ratings": "同予算の対局から得たレーティング（無ければFusionGainはnull）"
  },
  "戻り値": { "json": "kadoka.yukina_dashboard.v1 のJSON" },
  "エラー": { "std::invalid_argument": "レーティングが有限でない" }
}
*/
[[nodiscard]] std::string yukina_dashboard_json(const YukinaNetwork& network, const kadoka::shogi::Position& position,
                                                kadoka::best::LayerType layer,
                                                const std::optional<RatingSet>& ratings = std::nullopt);

} // namespace kadoka::yukina_fusion
