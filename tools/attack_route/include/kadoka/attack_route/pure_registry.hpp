#pragma once

// 大工の血税の Pure / Reference 技法の登録（#317）。
// 単体の技法ごとに、どの関数が実装しているかを名前つきで保持する。

#include <array>
#include <cstddef>
#include <string_view>

namespace kadoka::attack_route {

/* {"責務": {"PureTechnique": "Pure / Reference として登録する単体技法1件（識別子・技法名・実装の入口・実装済みか）を保持する"}, "フィールド": {"id": "Pure 技法の識別子（#317 の名前）", "technique": "技法の説明", "entry": "実装の入口（関数名）", "implemented": "実装済みなら true"}, "処理": ["なし（保持のみ）"], "補足": ["AI Pool / League への投入（ParticipantRegistry の個体登録）は #317 本体の後続単位"]} */
struct PureTechnique {
    std::string_view id;
    std::string_view technique;
    std::string_view entry;
    bool implemented = false;
};

// #317 の Pure / Reference 技法の一覧。
inline constexpr std::array<PureTechnique, 6> kPureTechniques{{
    {"pure_attack_graph_v1", "盤面を通行コスト付きの攻撃路グラフにする", "build_piece_graph", true},
    {"pure_dijkstra_attack_route_v1", "供給元から目標までの最小費用の路（Dijkstra 法）", "plan_route", true},
    {"pure_multisource_attack_route_v1", "複数の供給元からの多元 Dijkstra", "multi_source_dijkstra", true},
    {"pure_obstacle_cost_v1", "相手駒の取る・どかす・迂回・犠牲の最小費用", "obstacle_removal_cost", true},
    {"pure_route_gain_selector_v1", "指す前後の工事費の差（RouteGain）で候補手を選ぶ", "select_best_route_gain", true},
    {"pure_k_shortest_attack_routes_v1", "相異なる k 本の代替路（Yen の方法）", "k_shortest_routes", true},
}};

/* {"責務": {"find_pure_technique": "Pure 技法の識別子から登録内容を探す"}, "処理": ["1: 登録の一覧を順に比べる", "2: 一致する最初の技法を返す"], "引数": {"id": "Pure 技法の識別子"}, "戻り値": {"technique": "登録された技法。無ければ nullptr"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] inline const PureTechnique* find_pure_technique(std::string_view id) noexcept {
    for (const PureTechnique& technique : kPureTechniques) {
        if (technique.id == id)
            return &technique;
    }
    return nullptr;
}

} // namespace kadoka::attack_route
