#pragma once

// {
//   責務: [地下鉄言霊線の Subway Territory（局面の地下鉄飛車の特徴量）、Railway State、データ区分、行き先の弱点を提供する（Issue #338）],
//   依存: [kadoka_shogi_core（局面・駒の参照のみ）]
// }

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstdint>
#include <string_view>

namespace kadoka::shogi::subway {

// 登録 ID（統合 Territory 版）。Issue #338 の Reference 名
inline constexpr std::string_view kSubwayTerritoryId = "pure_subway_territory_v1";
// 登録 ID（Route Planner だけの版）。Issue #338 の Reference 名
inline constexpr std::string_view kSubwayRoutePlannerId = "pure_subway_route_planner_v1";

/*
{
  "責務": { "RailwayState": "地下鉄飛車の進行段階を表す（Issue #338 の Railway State）" },
  "値": {
    "StationBuilding": "地下鉄化の準備中（降下路に駒がある）",
    "Descending": "飛車を最下段へ引く途中（降下路が空いている）",
    "Underground": "地下路線が完成し、横へ走れる",
    "Transfer": "横方向へ転線中",
    "TerminalApproach": "攻撃地点へ接近中",
    "SurfaceAttack": "敵陣の段から攻撃を始めている",
    "BlockedLine": "路線を塞がれ、横へ進めない",
    "Rerouting": "別の路線へ迂回中",
    "Descendant": "地下鉄由来の局面（攻撃後の中終盤）",
    "Outside": "地下鉄の専門領域外（飛車が無い、または成った）"
  }
}
*/
enum class RailwayState : std::uint8_t {
    StationBuilding,
    Descending,
    Underground,
    Transfer,
    TerminalApproach,
    SurfaceAttack,
    BlockedLine,
    Rerouting,
    Descendant,
    Outside,
};

/*
{
  "責務": { "RouteProgress": "探索の文脈から分かる地下鉄の進行（局面だけでは決められない段階）を表す" },
  "値": {
    "None": "文脈なし",
    "Transfer": "転線の途中",
    "TerminalApproach": "攻撃地点への接近",
    "Rerouting": "迂回の途中"
  },
  "補足": ["局面だけで判定できない段階は、呼び出し側（Engine）が与える"]
}
*/
enum class RouteProgress : std::uint8_t {
    None,
    Transfer,
    TerminalApproach,
    Rerouting,
};

/*
{
  "責務": { "DatasetBucket": "学習・評価データの区分を表す（Issue #338 の Dataset buckets）" },
  "補足": [
    "CANONICAL・ANTI_SUBWAY・WEIRD_DEVIATION は局面からは決まらない。データの出どころ（SampleSource）で付ける"
  ]
}
*/
enum class DatasetBucket : std::uint8_t {
    Canonical,
    Entry,
    Underground,
    Transfer,
    Attack,
    Blocked,
    Reroute,
    AntiSubway,
    WeirdDeviation,
    Descendant,
    OutsideControl,
};

/*
{
  "責務": { "TerritoryFeatures": "1 局面・1 手番側について地下鉄飛車の特徴量を保持する（Subway Territory の schema）" },
  "フィールド": {
    "has_rook": "手番側の成っていない飛車があるか",
    "rook": "飛車の升（has_rook が偽なら未定義）",
    "home_rank": "自陣の最下段（先手は9、後手は1）",
    "distance_to_home": "飛車から最下段までの段数",
    "underground": "飛車が最下段にいるか",
    "descent_clear": "飛車から最下段までの降下路が空いているか",
    "horizontal_reach": "最下段で左右に進める升数（空升と最初の駒まで。敵駒は終点に含む）",
    "own_blockers_on_home_rank": "最下段にある自分の駒の数（飛車を除く）",
    "rook_in_enemy_camp": "飛車が敵陣（相手の3段）にいるか",
    "affinity_cp": "SubwayRookAffinity（整数。初期値 #338）"
  },
  "補足": ["局面だけから決まる値のみを持つ。手順・履歴は持たない"]
}
*/
struct TerritoryFeatures {
    bool has_rook{false};
    Square rook{};
    int home_rank{0};
    int distance_to_home{0};
    bool underground{false};
    bool descent_clear{false};
    int horizontal_reach{0};
    int own_blockers_on_home_rank{0};
    bool rook_in_enemy_camp{false};
    int affinity_cp{0};
};

/*
{
  "責務": { "extract_territory": "局面から手番側の地下鉄飛車の特徴量を作る" },
  "処理": [
    "手番側の成っていない飛車を探す。無ければ has_rook を偽にして返す",
    "最下段・降下路の空き・最下段の横の到達幅・自駒の数を数える",
    "affinity_cp を 100*地下 + 50*降下路空き + 20*min(到達幅,4) - 10*自駒 で作り、0 未満は 0 にする（初期値 #338）"
  ],
  "引数": {
    "position": "評価する局面（変更しない）",
    "color": "地下鉄飛車を見る側"
  },
  "戻り値": { "features": "特徴量" },
  "補足": ["先手の自陣最下段は9段、後手は1段とする"]
}
*/
[[nodiscard]] TerritoryFeatures extract_territory(const Position& position, Color color);

/*
{
  "責務": { "destination_weakness": "相手陣の指定の筋の薄さを整数で返す（Destination Weakness Model）" },
  "処理": [
    "相手陣の3段（先手側から見て1〜3段）と筋 file-1..file+1 の3×3の範囲で、相手の駒数 defense を数える",
    "weakness = 2*max(0, 6 - defense) + （端筋 1 筋・9 筋なら 2）（初期値 #338）"
  ],
  "引数": {
    "position": "評価する局面（変更しない）",
    "color": "攻める側",
    "file": "行き先の筋（1〜9）"
  },
  "戻り値": { "weakness": "薄さの値。大きいほど攻めやすい" },
  "補足": ["3×3 の範囲は盤外を含めない"]
}
*/
[[nodiscard]] int destination_weakness(const Position& position, Color color, int file);

/*
{
  "責務": { "classify_railway_state": "Territory と文脈から Railway State を決める" },
  "処理": [
    "飛車が無ければ Outside",
    "subway_origin が真で文脈が無ければ Descendant",
    "飛車が敵陣にいれば SurfaceAttack、文脈が Rerouting・TerminalApproach なら対応する値",
    "最下段なら横の到達幅が2以上で Underground（転線の文脈なら Transfer）、1以下なら BlockedLine",
    "最下段以外は降下路が空いていれば Descending（転線の文脈なら Transfer）、塞がれていれば StationBuilding"
  ],
  "引数": {
    "features": "局面の特徴量",
    "progress": "探索の文脈による進行",
    "subway_origin": "地下鉄飛車から始まった局面か"
  },
  "戻り値": { "state": "Railway State" }
}
*/
[[nodiscard]] RailwayState classify_railway_state(const TerritoryFeatures& features, RouteProgress progress,
                                                  bool subway_origin);

/*
{
  "責務": { "bucket_for_state": "Railway State を学習データの区分に対応させる" },
  "処理": ["StationBuilding→Entry、Descending/Underground→Underground、Transfer→Transfer、TerminalApproach/SurfaceAttack→Attack、BlockedLine→Blocked、Rerouting→Reroute、Descendant→Descendant、Outside→OutsideControl"],
  "引数": { "state": "Railway State" },
  "戻り値": { "bucket": "データ区分" }
}
*/
[[nodiscard]] DatasetBucket bucket_for_state(RailwayState state);

} // namespace kadoka::shogi::subway
