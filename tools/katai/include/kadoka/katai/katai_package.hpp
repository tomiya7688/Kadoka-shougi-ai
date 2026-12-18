#pragma once

// {
//   責務: [かたいやつの AI Package（manifest の JSON）と league 参加者の登録情報を作る],
//   依存: [kadoka_katai（KataiConfig）] [kadoka_shogi_best_manifest（Participant・config hash）]
// }

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/katai/katai_engine.hpp"

#include <string>

namespace kadoka::katai {

// {
//   責務: [katai_manifest_json: かたいやつの設定を、再現に必要な情報つきの manifest JSON にする],
//   処理: [1: 固定の順序でキーを並べる] [2: 閾値・危険探索・重み・評価器名を書く] [3: 乱数を使わないので seed は null とする],
//   引数: [config: かたいやつの設定] [evaluator_name: 評価器の名前],
//   戻り値: [json: 整形済みの JSON 文字列（同じ入力なら同じ文字列）],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] std::string katai_manifest_json(const KataiConfig& config, const std::string& evaluator_name);

// {
//   責務: [make_katai_participant: かたいやつを league の参加者として登録できる情報を作る],
//   処理: [1: 設定から各 config hash を作る] [2: 層を full・種別を classical にする] [3: 個体IDを再現可能な値で作る],
//   引数: [config: かたいやつの設定] [evaluator_name: 評価器の名前],
//   戻り値: [participant: 登録に使える参加者情報（id 設定済み）],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 参加者情報が検証に通らない場合]
// }
[[nodiscard]] kadoka::best::Participant make_katai_participant(const KataiConfig& config,
                                                               const std::string& evaluator_name);

} // namespace kadoka::katai
