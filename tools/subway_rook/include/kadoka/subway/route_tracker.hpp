#pragma once

/*
{
  "責務": "局面の列を順に観測し、行き先の保持・遮断の特定・迂回・地下鉄の放棄・地下鉄由来の判定を行う（Issue #338 の 3. Railway State と 9. Rerouting）",
  "依存": ["kadoka_shogi_subway_rook の route_planner と territory"]
}
*/

#include "kadoka/position.hpp"
#include "kadoka/subway/route_planner.hpp"
#include "kadoka/subway/territory.hpp"

#include <optional>

namespace kadoka::shogi::subway {

// 行き先が無い観測がこの回数だけ続いたら、地下鉄を放棄する
inline constexpr int kAbandonAfterBlocked = 3; // 初期値 #338

/*
{
  "責務": { "RouteSnapshot": "1回の観測の結果を保持する" },
  "フィールド": {
    "features": "局面の特徴量",
    "state": "Railway State",
    "route": "保持している行き先の路線（無ければ空。塞がれた時は最後の路線）",
    "blocker": "この観測で保持していた行き先への最下段の道を塞いだ駒の升",
    "subway_origin": "地下鉄飛車（横に走れる地下路線）を一度でも作ったか",
    "surfaced": "地下鉄由来の飛車が敵陣へ出たことがあるか",
    "blocked": "使える路線が無いか、保持していた行き先が使えなくなったか",
    "rerouted": "この観測で行き先を変えたか",
    "reversed": "迂回で横の向きが逆になったか",
    "attack_delayed": "路線はあるが、敵陣への出口がある路線が無い（地上への攻撃を遅らせる）",
    "abandoned": "地下鉄を放棄したか",
    "reroute_count": "迂回の累計"
  }
}
*/
struct RouteSnapshot {
    TerritoryFeatures features{};
    RailwayState state{RailwayState::Outside};
    std::optional<RookRoute> route{};
    std::optional<Square> blocker{};
    bool subway_origin{false};
    bool surfaced{false};
    bool blocked{false};
    bool rerouted{false};
    bool reversed{false};
    bool attack_delayed{false};
    bool abandoned{false};
    int reroute_count{0};
};

/*
{
  "責務": { "RouteTracker": "1手番側の地下鉄の履歴を持ち、観測ごとに Rerouting を判断する" },
  "フィールド": {
    "color_": "見る側",
    "weights_": "RouteScore の重み",
    "previous_": "直前の観測",
    "destination_": "保持している行き先の路線",
    "blocked_streak_": "路線が無い観測の連続回数"
  },
  "補足": ["行き先は使える間は変えない（毎手の乗り換えを避ける）", "Engine は状態を持たないため、対局の記録を順に渡して使う"]
}
*/
class RouteTracker {
  public:
    // {
    //   責務: [RouteTracker: 見る側と重みを設定する],
    //   引数: [color: 地下鉄飛車の持ち主] [weights: RouteScore の重み]
    // }
    explicit RouteTracker(Color color, RouteWeights weights = {});

    // {
    //   責務: [observe: 次の局面を観測して、迂回と状態を更新する],
    //   引数: [position: 対局順の局面],
    //   戻り値: [snapshot: この観測の結果],
    //   副作用: [保持する行き先と累計を更新する]
    // }
    RouteSnapshot observe(const Position& position);

  private:
    Color color_;
    RouteWeights weights_;
    RouteSnapshot previous_{};
    std::optional<RookRoute> destination_{};
    int blocked_streak_{0};
};

} // namespace kadoka::shogi::subway
