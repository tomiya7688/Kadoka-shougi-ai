#pragma once

/*
{
  "責務": "地下鉄言霊線の各 Engine が共有する、固定深さの材料評価と安全床つきの根手選択を提供する（Issue #338 の 14. Safety Floor）",
  "依存": ["kadoka_shogi_core（合法手）", "kadoka_shogi_alpha_beta（材料評価）"]
}
*/

#include "kadoka/engine.hpp"
#include "kadoka/position.hpp"

#include <cstdint>
#include <functional>
#include <string>

namespace kadoka::shogi::subway {

/*
{
  "責務": { "select_with_safety_floor": "材料評価の安全床の内側で、版ごとの加点が最大の根手を選ぶ" },
  "処理": [
    "合法手が無ければ詰みの評価を返す",
    "各根手を固定深さの minimax で材料評価する（予算切れの根手は捨てる）",
    "最善の材料評価 - margin_cp 以上の根手にだけ bonus を足し、最大を選ぶ（同点は先の手）",
    "1手も評価できなければ合法手の先頭を返す"
  ],
  "引数": {
    "position": "探索する局面（変更しない）",
    "limits": "探索の制限",
    "depth": "limits に depth_limit が無い時の深さ",
    "default_node_limit": "limits に node_limit が無い時のノード上限",
    "margin_cp": "安全床の幅（cp）",
    "label": "info の先頭に付ける名前",
    "bonus": "指した後の局面と指し手から加点（cp）を返す関数"
  },
  "戻り値": { "result": "合法手・評価値・ノード数・深さ・説明" }
}
*/
[[nodiscard]] SearchResult
select_with_safety_floor(const Position& position, const SearchLimits& limits, int depth,
                         std::int64_t default_node_limit, int margin_cp, const std::string& label,
                         const std::function<int(const Position& child, const Move& move)>& bonus);

} // namespace kadoka::shogi::subway
