#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/dataset/dataset_registry.hpp"
#include "kadoka/obake_kadoka/kadoka_config.hpp"

#include <string>

namespace kadoka::shogi::obake_kadoka {

/* {
  "責務": { "kadoka_config_hash": "かどかの設定と版から、再現に使う SHA-256 の識別値を作る" },
  "処理": [
    "provenance の組を順序どおりに連結する",
    "連結した文字列の SHA-256 を小文字16進で返す"
  ],
  "引数": { "config": "識別する設定" },
  "戻り値": { "hash": "小文字16進64桁の SHA-256" },
  "補足": ["同じ版と同じ設定なら同じ値になる。Participant と Dataset の両方で使う"]
} */
[[nodiscard]] std::string kadoka_config_hash(const KadokaConfig& config);

/* {
  "責務": { "make_kadoka_participant": "かどかを競技個体（Participant）として表す。league の対局計画に載せるため" },
  "処理": [
    "family を obake_kadoka、model を obake_kadoka と版にする",
    "探索設定 hash に設定の識別値、対局設定 hash に headless の固定条件の識別値を入れる",
    "時計は無し（no_clock）として時間設定 hash を入れる",
    "Participant の ID を作って返す"
  ],
  "引数": { "config": "かどかの設定" },
  "戻り値": { "participant": "登録可能な個体。ID 付き" },
  "エラー": { "std::invalid_argument": "個体の検査に失敗した時（ParticipantId の作成で投げる）" },
  "補足": [
    "実際のプールへの登録は #305 の担当。ここでは league の機構で使えることを確かめる入口を作る",
    "kind は experimental（キャラクター AI で、強さの基準ではない）"
  ]
} */
[[nodiscard]] best::Participant make_kadoka_participant(const KadokaConfig& config);

/* {
  "責務": { "make_random_baseline_participant": "Random 基準（合法手から一様に選ぶ）を競技個体として表す" },
  "処理": [
    "family を random_baseline、model を random_baseline v1 にする",
    "探索設定 hash に一様選択の識別値、対局設定 hash に headless の固定条件の識別値を入れる",
    "Participant の ID を作って返す"
  ],
  "戻り値": { "participant": "登録可能な個体。ID 付き" },
  "エラー": { "std::invalid_argument": "個体の検査に失敗した時" }
} */
[[nodiscard]] best::Participant make_random_baseline_participant();

/* {
  "責務": { "make_kadoka_dataset_metadata": "かどかが生成した局面データの出自（Dataset Registry 用）を作る" },
  "処理": [
    "source_type を self_play、生成元を obake_kadoka と版にする",
    "探索設定 hash に設定の識別値を入れる",
    "用途は training、世代は 0（根）とする"
  ],
  "引数": {
    "config": "生成に使ったかどかの設定",
    "dataset_id": "Dataset の安定 ID",
    "created_at": "UTC の作成日時（YYYY-MM-DDTHH:MM:SSZ）"
  },
  "戻り値": { "metadata": "Registry に登録できる出自。検証は Registry の add が行う" },
  "補足": [
    "合法手の棋譜と拒否の telemetry は別ファイルで保存する（serialize_legal_game_jsonl / serialize_rejected_jsonl）",
    "Kadoka の手を教師正解として直接扱わない方針は設計書に従う"
  ]
} */
[[nodiscard]] dataset::DatasetMetadata make_kadoka_dataset_metadata(const KadokaConfig& config, std::string dataset_id,
                                                                    std::string created_at);

} // namespace kadoka::shogi::obake_kadoka
