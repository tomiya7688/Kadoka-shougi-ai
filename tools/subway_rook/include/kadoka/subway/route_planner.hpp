#pragma once

// {
//   責務: [地下鉄言霊線の Track Graph と Route Planner を提供する。飛車の降下路と横の路線を升の graph にし、行き先ごとの路線を RouteScore で並べる（Issue #338）],
//   依存: [kadoka_shogi_core（局面・駒の参照のみ）] [territory（特徴量・行き先の弱点）]
// }

#include "kadoka/position.hpp"
#include "kadoka/subway/territory.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <limits>
#include <vector>

namespace kadoka::shogi::subway {

// 親の無い節を表す番号
inline constexpr std::size_t kNoNode = std::numeric_limits<std::size_t>::max();

/*
{
  "責務": { "TrackNode": "Track Graph の1升（飛車が到達しうる升）を保持する" },
  "フィールド": {
    "square": "升",
    "parent": "この升へ来る直前の節（根は kNoNode）",
    "cost": "根からの手数（降下 1 手 + 横移動の手数）",
    "preparation": "降下路にある駒の数（整理が必要な駒。仮の値 #338）",
    "capture": "この升が敵駒の取り込みになるか"
  }
}
*/
struct TrackNode {
    Square square{};
    std::size_t parent{kNoNode};
    int cost{0};
    int preparation{0};
    bool capture{false};
};

/*
{
  "責務": { "TrackEdge": "Track Graph の1辺（合法な飛車の移動）を保持する" },
  "フィールド": { "from": "出発の節番号", "to": "到着の節番号" }
}
*/
struct TrackEdge {
    std::size_t from{kNoNode};
    std::size_t to{kNoNode};
};

/*
{
  "責務": { "TrackGraph": "飛車の降下路と最下段の横移動を、升と辺の graph として保持する" },
  "フィールド": {
    "nodes": "節の列。先頭は飛車の現在地（根）",
    "edges": "辺の列（合法な飛車の移動）"
  },
  "補足": ["最下段の横移動は空の升を通る。端の敵駒は取り込みの終点として含める。自駒は通れない"]
}
*/
struct TrackGraph {
    std::vector<TrackNode> nodes;
    std::vector<TrackEdge> edges;
};

/*
{
  "責務": { "RouteWeights": "RouteScore の重みを保持する（仮の値。Issue #338）" },
  "フィールド": {
    "weakness": "行き先の薄さ（destination_weakness）の重み",
    "flexibility": "最下段で到達できる升の数の重み",
    "surprise": "行き先の筋の端からの遠さ（|file-5|）の重み",
    "tempo": "手数の見積りの重み（減点）",
    "blockage": "遮断の危険の重み（減点）"
  },
  "補足": ["RouteScore の WinValue・Familiarity・KingSafetyCost・TacticalRisk は v1 では入れない（#338 未決）。王の安全は Engine の安全床で扱う"]
}
*/
struct RouteWeights {
    int weakness{1};    // 仮の値 #338
    int flexibility{2}; // 仮の値 #338
    int surprise{1};    // 仮の値 #338
    int tempo{10};      // 仮の値 #338
    int blockage{10};   // 仮の値 #338
};

/*
{
  "責務": { "RookRoute": "行き先1つに対する地下鉄の路線を保持する（Issue #338 の Route）" },
  "フィールド": {
    "entry": "降下先の升（最下段の升。降下しない時は現在地）",
    "underground_rank": "地下路線の段（自陣最下段）",
    "path": "現在地から行き先までの升（両端を含む）",
    "destination_file": "行き先の筋",
    "surface_exit": "行き先から敵陣方向へ1手で出られるか",
    "preparation_moves": "降下路の整理に必要な駒の数",
    "estimated_tempo": "手数の見積り（降下 + 横移動 + 整理）",
    "blockage_risk": "遮断の危険（仮の値 #338）",
    "destination_weakness": "行き先の薄さ",
    "route_score": "RouteScore（整数）"
  }
}
*/
struct RookRoute {
    Square entry{};
    int underground_rank{0};
    std::vector<Square> path;
    int destination_file{0};
    bool surface_exit{false};
    int preparation_moves{0};
    int estimated_tempo{0};
    int blockage_risk{0};
    int destination_weakness{0};
    int route_score{0};
};

/*
{
  "責務": { "build_track_graph": "手番側の飛車について、降下路と最下段の横移動を升と辺の graph にする" },
  "処理": [
    "飛車が無ければ空の graph を返す",
    "先頭に飛車の現在地を置く",
    "最下段でない時は、同じ筋の最下段へ降下する節を作る。最下段が自駒なら作らない。降下路の駒数を preparation にする",
    "最下段の基点から左右へ空升を進み、最初の駒で止まる（敵駒は取り込みの節として入れて止まる）"
  ],
  "引数": {
    "position": "局面（変更しない）",
    "color": "飛車の持ち主"
  },
  "戻り値": { "graph": "Track Graph" },
  "補足": ["節は親を辿れば経路が得られる"]
}
*/
[[nodiscard]] TrackGraph build_track_graph(const Position& position, Color color);

/*
{
  "責務": { "plan_routes": "Track Graph の最下段の各升を行き先とし、RouteScore の高い順に路線を並べる（Route Planner）" },
  "処理": [
    "build_track_graph で graph を作る",
    "最下段の各節を行き先として、経路・降下先・敵陣への出口・整理駒・手数・遮断の危険・薄さを求める",
    "route_score = weakness*薄さ + flexibility*到達升数 + surprise*|file-5| - tempo*手数 - blockage*遮断 を計算する",
    "score の高い順、同点は筋の小さい順に並べる"
  ],
  "引数": {
    "position": "局面（変更しない）",
    "color": "飛車の持ち主",
    "weights": "RouteScore の重み"
  },
  "戻り値": { "routes": "路線の列（良い順）。飛車が無い、または通れる行き先が無ければ空" },
  "補足": ["行き先ごとに1本だけ作る（同じ筋の重複を作らない）"]
}
*/
[[nodiscard]] std::vector<RookRoute> plan_routes(const Position& position, Color color,
                                                 const RouteWeights& weights = {});

} // namespace kadoka::shogi::subway
