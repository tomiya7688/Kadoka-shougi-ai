#pragma once

#include "kadoka/best/participant_registry.hpp"

#include <string>

namespace kadoka::best {

// {
//   責務: [TechniqueClass: AI手法の分類（Pure / Reference / Learning）を識別する]
//   補足: [分類の規則は AI_TECHNIQUE_CATALOG_V1 の 2.2 に従う。Learning だけが checkpoint を対局結果で更新する]
// }
enum class TechniqueClass { pure, reference, learning };

// {
//   責務: [TechniqueRegistration: AI手法を共通AI Poolへ登録するための情報を保持する]
//   制約: [technique_id は family.technique@version の形式。learning の時だけ checkpoint_id と checkpoint_version を必須とする。pure・reference では checkpoint を空にする]
//   フィールド: [technique_id: 手法の識別子 / technique_class: 分類 / layer: 層 / checkpoint_id・checkpoint_version: Learning の checkpoint 参照 / search_config_hash・orchestrator_config_hash・time_control_config_hash: 設定 hash]
//   副作用: [なし]
//   エラー: [不正な組み合わせは to_participant と register_technique が std::invalid_argument で拒否する]
// }
struct TechniqueRegistration {
    std::string technique_id;
    TechniqueClass technique_class = TechniqueClass::pure;
    LayerType layer = LayerType::raw;
    std::string checkpoint_id;
    std::string checkpoint_version;
    std::string search_config_hash;
    std::string orchestrator_config_hash;
    std::string time_control_config_hash;
};

// {
//   責務: [to_participant: 手法の登録情報を共通Registryの競技個体へ変換する]
//   引数: [registration: 変換する手法の登録情報]
//   戻り値: [IDを設定済みの Participant。pure・reference は kind が classical、learning は experimental]
//   処理: [1: technique_id の形式と分類ごとの checkpoint の規則を検査する / 2: family・model_id・model_version を技法の識別子から埋める / 3: validate_participant で検査し、participant_id でIDを作る]
//   エラー: [規則に反する場合は std::invalid_argument]
// }
[[nodiscard]] Participant to_participant(const TechniqueRegistration& registration);

// {
//   責務: [register_technique: 手法を共通Registryへ登録する]
//   引数: [registry: 登録先 / registration: 登録する手法の情報]
//   戻り値: [なし]
//   副作用: [registry に Participant を1件追加する]
//   処理: [1: to_participant で変換する / 2: register_participant で登録する]
//   エラー: [to_participant の例外をそのまま送出する]
// }
void register_technique(ParticipantRegistry& registry, const TechniqueRegistration& registration);

} // namespace kadoka::best
