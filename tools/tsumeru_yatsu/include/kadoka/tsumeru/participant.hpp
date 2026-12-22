#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/tsumeru/tuning.hpp"

namespace kadoka::tsumeru {

// {
//   責務: [make_tsumeru_participant: つめるやつの現在の設定から、共通 Registry へ登録する参加者情報を作る],
//   処理: [
//     1: 系統は非学習の古典型（classical）、層は探索のみの raw とする,
//     2: 探索設定 hash は、ノード予算・深さ上限・版番号から計算する（予算が変わると別の個体になる）,
//     3: 統合層と時間制御の設定 hash は固定の設定名から計算する,
//     4: 再現可能な ID を計算して参加者情報に設定する
//   ],
//   引数: [config: 詰み証明の予算と版番号を持つ現在の設定]
//   戻り値: [ID つきの Participant。ParticipantRegistry::register_participant で登録できる]
//   エラー: [std::invalid_argument: 設定から作った参加者情報が検証を通らない場合]
//   補足: [family は tsumeru_yatsu、model_id は none（学習モデルを使わない）、model_version は v1 とする]
// }
best::Participant make_tsumeru_participant(const TuningConfig& config);

} // namespace kadoka::tsumeru
