#pragma once

// {
//   責務: [地下鉄言霊線の Rerouting（路線が塞がれた時の行き先の選び直し）を純粋関数で提供する。盤面を読まず、路線の列と塞がれた筋だけで決める（Issue #338）],
//   依存: [route_planner（RookRoute）]
// }

#include "kadoka/subway/route_planner.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace kadoka::shogi::subway {

// 選び直しの結果、行き先の番号が無いことを表す（路線を捨てる時）
inline constexpr std::size_t kNoRouteIndex = kNoNode;

/*
{
  "責務": { "RerouteDecision": "選び直しの判断を表す" },
  "値": {
    "Keep": "現在の行き先が塞がれておらず、そのまま進む",
    "Switch": "現在の行き先が塞がれたため、別の行き先へ転線する",
    "Abandon": "通れる行き先が無いため、地下鉄を捨てて材料評価で指す"
  }
}
*/
enum class RerouteDecision : std::uint8_t {
    Keep,
    Switch,
    Abandon,
};

/*
{
  "責務": { "RerouteResult": "選び直しの判断と、選んだ路線の番号を保持する" },
  "フィールド": {
    "decision": "判断（RerouteDecision）",
    "route_index": "選んだ路線の番号（routes の添字）。Abandon の時は kNoRouteIndex"
  }
}
*/
struct RerouteResult {
    RerouteDecision decision{RerouteDecision::Abandon};
    std::size_t route_index{kNoRouteIndex};
};

/*
{
  "責務": { "choose_reroute": "塞がれた行き先を見て、現在の行き先を続けるか、別の行き先へ転線するか、地下鉄を捨てるかを決める（Rerouting）" },
  "処理": [
    "current_file と blocked_files の値が 0 か 1〜9 の範囲外なら std::invalid_argument を投げる（current_file の 0 は行き先が無いことを表す）",
    "current_file が 0 でなく、塞がれておらず、routes に同じ筋の路線があれば Keep にして、その路線の番号を返す",
    "それ以外は routes を先頭から見て、筋が塞がれておらず current_file と違う最初の路線を Switch にして返す",
    "見つからなければ Abandon にして kNoRouteIndex を返す"
  ],
  "引数": {
    "routes": "路線の列（plan_routes の良い順のまま）",
    "current_file": "現在向かっている行き先の筋（1〜9）。行き先が無い時は 0",
    "blocked_files": "相手に塞がれた行き先の筋の列（1〜9）"
  },
  "戻り値": { "result": "判断と路線の番号" },
  "補足": [
    "行き先の筋だけで判断し、路線の遮断の危険（blockage_risk）は plan_routes の並びに含まれているものとして扱う",
    "迂回は v1 では1手だけ決める。反対向きへの転線と攻撃の遅らせは入れない（#338 未決）"
  ]
}
*/
[[nodiscard]] RerouteResult choose_reroute(const std::vector<RookRoute>& routes, int current_file,
                                           const std::vector<int>& blocked_files);

} // namespace kadoka::shogi::subway
