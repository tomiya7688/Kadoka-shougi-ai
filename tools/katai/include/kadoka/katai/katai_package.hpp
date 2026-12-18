#pragma once

// {
//   責務: [かたいやつの AI Package（manifest・権限と資源・サンドボックス方針）と、競技 Registry への登録を提供する。設定は manifest に保存し、再読込で同じ設定へ戻せる],
//   依存: [kadoka_shogi_katai（設定）] [kadoka_shogi_best_manifest（manifest・participant）] [kadoka_shogi_ai_package（権限・サンドボックス方針）]
// }

#include "kadoka/ai_package/manifest_permissions.hpp"
#include "kadoka/ai_package/sandbox_policy.hpp"
#include "kadoka/best/manifest.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/katai/katai_selector.hpp"
#include "kadoka/league/match_scheduler.hpp"

#include <cstdint>
#include <vector>

namespace kadoka::katai {

// {
//   責務: [KataiPackage: かたいやつの AI Package の manifest と権限・資源の要求を保持する],
//   フィールド: [manifest: 設定・構成要素・config hash を持つ Kadoka Best manifest] [permissions: 権限と資源の要求（ネットワーク・子プロセス・GPU は要求しない）]
// }
struct KataiPackage {
    best::KadokaBestManifest manifest;
    shogi::ai_package::ManifestPermissions permissions;
};

// {
//   責務: [make_katai_package: 選択設定から AI Package を作る],
//   処理: [1: 設定を検証する] [2: 設定を文字列の config へ保存する] [3: 構成要素（評価・探索・統合）を入れて config hash を計算する] [4: CPU と RAM の資源だけを要求する],
//   引数: [config: 保存する選択設定],
//   戻り値: [package: 作った AI Package],
//   副作用: [なし],
//   エラー: [設定が不正なら std::invalid_argument]
// }
[[nodiscard]] KataiPackage make_katai_package(const KataiConfig& config);

// {
//   責務: [config_from_manifest: manifest の config から選択設定を復元する（seed を含む）],
//   処理: [1: 必須の項目を読む] [2: 数値と列挙を解析する] [3: validate_config で検証する],
//   引数: [manifest: 読み込む manifest],
//   戻り値: [config: 復元した設定],
//   副作用: [なし],
//   エラー: [項目の欠落・解析失敗・範囲外は std::invalid_argument]
// }
[[nodiscard]] KataiConfig config_from_manifest(const best::KadokaBestManifest& manifest);

// {
//   責務: [katai_sandbox_policy: 権限の要求から既定拒否のサンドボックス方針を作る],
//   処理: [1: PolicyBuilder で権限と資源を方針へ反映する],
//   引数: [package: AI Package],
//   戻り値: [policy: 既定拒否の方針],
//   副作用: [なし],
//   エラー: [権限の検査に失敗すれば shogi::ai_package::SandboxPolicyError]
// }
[[nodiscard]] shogi::ai_package::SandboxPolicy katai_sandbox_policy(const KataiPackage& package);

// {
//   責務: [katai_participant: manifest から競技 Registry の個体（古典的な系統）を作る],
//   処理: [1: 系統・層・構成の hash を設定する] [2: 個体 ID を計算する],
//   引数: [manifest: 個体の元になる manifest],
//   戻り値: [participant: 作った個体],
//   副作用: [なし],
//   エラー: [個体の検査に失敗すれば std::invalid_argument]
// }
[[nodiscard]] best::Participant katai_participant(const best::KadokaBestManifest& manifest);

// {
//   責務: [register_katai: かたいやつを競技 Registry へ登録する],
//   処理: [1: AI Package を作る] [2: 個体を作る] [3: Registry へ登録する],
//   引数: [registry: 登録先] [config: 選択設定],
//   戻り値: [なし],
//   副作用: [registry に個体を追加する],
//   エラー: [設定や登録が不正なら std::invalid_argument]
// }
void register_katai(best::ParticipantRegistry& registry, const KataiConfig& config);

// {
//   責務: [katai_league_schedule: 競技 Registry の参加者から、先後入替えを含む総当たりの対局カードを作る],
//   処理: [1: 対局の方式と seed を指定して create_schedule を呼ぶ],
//   引数: [registry: 対局候補の参加者 Registry（かたいやつを登録済み）] [seed: 対局カードの seed],
//   戻り値: [matches: 対局カードの一覧（決定論的な順序）],
//   副作用: [なし],
//   エラー: [create_schedule の例外をそのまま伝える]
// }
[[nodiscard]] std::vector<league::MatchConfig> katai_league_schedule(const best::ParticipantRegistry& registry,
                                                                     std::uint64_t seed);

} // namespace kadoka::katai
