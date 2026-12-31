#pragma once

/*
{
  "責務": "1局の地下鉄の詳細（状態の時系列・路線図・飛車の経路・行き先の分布・迂回）と指標を作り、JSON にする（Issue #338 の 18. と 20.）",
  "依存": ["kadoka_shogi_subway_rook の route_tracker と route_planner"],
  "補足": "GUI への表示の接続は #323 に依存するため未接続"
}
*/

#include "kadoka/position.hpp"
#include "kadoka/subway/route_tracker.hpp"

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::shogi::subway {

/*
{
  "責務": { "SubwayDetail": "1局・1手番側の地下鉄の詳細を保持する" },
  "フィールド": {
    "timeline": "局面ごとの観測（開始局面を含む）",
    "route_map": "最後に飛車があった局面の Track Graph",
    "destination_heatmap": "筋 1〜9 ごとの、行き先に保持した観測数",
    "adopted": "地下鉄を作ったか",
    "surfaced": "地下鉄から敵陣へ出たか",
    "abandoned": "地下鉄を放棄したか",
    "blocked_count": "塞がれた観測数",
    "reroute_count": "迂回の累計",
    "tempo_to_underground": "地下鉄を作るまでの手数（作らなければ空）"
  }
}
*/
struct SubwayDetail {
    std::vector<RouteSnapshot> timeline;
    TrackGraph route_map{};
    std::array<int, 9> destination_heatmap{};
    bool adopted{false};
    bool surfaced{false};
    bool abandoned{false};
    int blocked_count{0};
    int reroute_count{0};
    std::optional<int> tempo_to_underground{};
};

/*
{
  "責務": { "build_subway_detail": "開始局面と手順から詳細を作る" },
  "引数": { "opening": "開始局面", "moves": "合法な手順", "color": "見る側" },
  "戻り値": { "detail": "詳細" }
}
*/
[[nodiscard]] SubwayDetail build_subway_detail(const Position& opening, const std::vector<Move>& moves, Color color);

/*
{
  "責務": { "subway_detail_json": "詳細を GUI へ渡せる JSON にする" },
  "処理": [
    "集計値、timeline（state・飛車の升・行き先・迂回・塞いだ升）、route_map の節と辺、heatmap を出す",
    "升は [筋, 段] の配列、無い値は null にする"
  ],
  "引数": { "detail": "詳細" },
  "戻り値": { "json": "1行の JSON" }
}
*/
[[nodiscard]] std::string subway_detail_json(const SubwayDetail& detail);

} // namespace kadoka::shogi::subway
