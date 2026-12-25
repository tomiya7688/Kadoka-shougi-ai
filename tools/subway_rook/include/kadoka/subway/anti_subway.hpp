#pragma once

/*
{
  "責務": "地下鉄飛車を止めようとする相手の対策を値として表し、局面の特徴量から静的に検出する（Issue #338 の 10. Anti-Subway Exploiter）",
  "依存": ["kadoka_shogi_subway_rook の territory（特徴量）"],
  "補足": "対策の探索と hard dataset への追加は未実装（依存: 対局評価・学習。#338）"
}
*/

#include "kadoka/subway/territory.hpp"

#include <cstdint>
#include <vector>

namespace kadoka::shogi::subway {

/*
{
  "責務": { "AntiSubwayTactic": "地下鉄飛車を止める相手の対策の種類を表す" },
  "値": {
    "BlockBottomRank": "降下路を塞ぎ、最下段へ降ろせなくする（静的に検出する）",
    "RestrictLateral": "最下段の横移動を1升以下に制限する（静的に検出する）",
    "PunishTempo": "地下鉄化の手数を咎める（探索が要る）",
    "KingSideFirst": "玉側へ先攻する（探索が要る）",
    "IsolateRook": "地下の飛車を孤立させる（探索が要る）",
    "FakeWeakness": "偽の弱点で誘導する（探索が要る）",
    "PreemptTransfer": "転線先を先回りして塞ぐ（探索が要る）"
  },
  "補足": ["探索が要る値は対局評価と学習の後に検出する（依存: 対局評価・学習。#338）"]
}
*/
enum class AntiSubwayTactic : std::uint8_t {
    BlockBottomRank,
    RestrictLateral,
    PunishTempo,
    KingSideFirst,
    IsolateRook,
    FakeWeakness,
    PreemptTransfer,
};

/*
{
  "責務": { "AntiSubwayFinding": "検出した対策 1 件と、そのデータ区分を保持する" },
  "フィールド": {
    "tactic": "対策の種類",
    "bucket": "データ区分（常に ANTI_SUBWAY）"
  }
}
*/
struct AntiSubwayFinding {
    AntiSubwayTactic tactic{AntiSubwayTactic::BlockBottomRank};
    DatasetBucket bucket{DatasetBucket::AntiSubway};
};

/*
{
  "責務": { "detect_static_anti_subway": "特徴量から、静的に検出できる相手の対策を列挙する" },
  "処理": [
    "飛車が無ければ空を返す",
    "飛車が地下に無く、降下路が塞がれていれば BlockBottomRank を入れる",
    "飛車が地下にあり、最下段の横の到達幅が 1 以下なら RestrictLateral を入れる"
  ],
  "引数": { "features": "局面の特徴量（extract_territory の結果）" },
  "戻り値": { "findings": "検出した対策の列（順序は上の処理の順）" },
  "補足": ["到達幅 1 以下の判定は classify_railway_state の BlockedLine と同じ基準にする"]
}
*/
[[nodiscard]] std::vector<AntiSubwayFinding> detect_static_anti_subway(const TerritoryFeatures& features);

} /* namespace kadoka::shogi::subway */
