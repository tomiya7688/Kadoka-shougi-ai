#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/tsume.hpp"

namespace kadoka::tsume_registry {

/*
{
  "責務": { "make_tsume_participant": "tsumeru の設定から ParticipantRegistry へ登録する個体を作る（#196）" },
  "処理": [
    "探索設定（手数・予算・王手限定の有無）を設定 map にして search_config_hash を作る",
    "手順（詰み証明→寄せ評価）と時間管理（ノード上限）の設定 map からそれぞれ hash を作る",
    "学習を使わないので model_id は none、層は raw にする",
    "participant_id で ID を作り、個体を返す"
  ],
  "引数": { "limits": "tsumeru の詰み証明の探索範囲と予算" },
  "戻り値": { "participant": "検証済みの登録用の個体" },
  "エラー": { "std::invalid_argument": "個体の必須項目が不正な時（participant_id が投げる）" },
  "補足": [
    "kind は experimental とする（仮の分類。#196 の実装時に既存の分類と照合する）",
    "学習（#194）を接続したら model_id と model_version を学習済みモデルの参照に変える"
  ]
}
*/
[[nodiscard]] kadoka::best::Participant make_tsume_participant(const kadoka::shogi::tsume::TsumeLimits& limits);

} // namespace kadoka::tsume_registry
