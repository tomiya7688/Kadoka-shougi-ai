#pragma once

// {
//   責務: [かたいやつの AI Package のファイル内容と league 個体を、設定から再現可能に生成する],
//   依存: [kadoka_shogi_katai] [kadoka_shogi_ai_package（権限宣言）] [kadoka_shogi_best_manifest（manifest・個体登録）]
// }

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/katai/full_engine.hpp"

#include <map>
#include <string>

namespace kadoka::katai {

// {
//   責務: [build_katai_participant: かたいやつを league に登録する個体を作る],
//   処理: [1: manifest の設定 hash と、探索・持ち時間の設定 hash を入れる] [2: ID を作る],
//   引数: [config: Full Engine の設定] [package_version: AI Package の版],
//   戻り値: [participant: 検査を通る個体],
//   エラー: [設定や版が不正な場合は std::invalid_argument]
// }
[[nodiscard]] best::Participant build_katai_participant(const FullEngineConfig& config,
                                                        const std::string& package_version);

// {
//   責務: [build_katai_package: AI Package を構成するファイル名と内容を作る],
//   処理: [1: manifest.json・permissions.json・ai_metadata.json・participants.tsv を作る],
//   引数: [config: Full Engine の設定] [package_version: AI Package の版],
//   戻り値: [files: ファイル名から内容への対応。同じ入力なら同じバイト列],
//   エラー: [設定や版が不正な場合は std::invalid_argument]
// }
[[nodiscard]] std::map<std::string, std::string> build_katai_package(const FullEngineConfig& config,
                                                                     const std::string& package_version);

} // namespace kadoka::katai
