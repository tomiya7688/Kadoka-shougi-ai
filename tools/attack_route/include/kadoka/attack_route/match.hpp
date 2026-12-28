#pragma once

// 固定条件の対局を Core で進め、ベンチマーク（BenchmarkGame）の指標を集める。

#include "kadoka/attack_route/benchmark.hpp"
#include "kadoka/attack_route/selector.hpp"

#include <functional>

namespace kadoka::attack_route {

// 相手の手の選び方。つめるやつ（#190）などの AI はここへ接続する。
using MoveChooser = std::function<std::optional<shogi::Move>(const shogi::Position&)>;

/* {"責務": {"MatchConfig": "固定条件の1局の設定を保持する"}, "フィールド": {"selector": "攻撃路の設定", "route_enabled": "false なら同じ土台で RouteGain の重みを0にする対照群", "attacker": "攻撃路を使う側", "max_plies": "打ち切る手数（到達したら引き分け）"}} */
struct MatchConfig {
    SelectorConfig selector = default_selector_config();
    bool route_enabled = true;
    shogi::Color attacker = shogi::Color::Black;
    std::size_t max_plies = 256;
};

/* {"責務": {"seeded_random_chooser": "種から決まる合法手を選ぶ相手を返す"}, "引数": {"seed": "種"}, "戻り値": {"chooser": "同じ種と局面の列なら同じ手を返す"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] MoveChooser seeded_random_chooser(std::uint64_t seed);

/* {"責務": {"play_benchmark_game": "開始局面から1局を指し、結果と攻撃路の指標を返す"}, "処理": ["1: 攻撃側は AttackRoutePlanner、相手は opponent が指す", "2: 合法手でない手を返した側は負け", "3: 詰み・千日手（Core の判定）・手数上限で終える", "4: 血税・RouteGain の予測と実現・ボトルネック除去・代替路回復を数える"], "引数": {"start": "開始局面", "config": "設定", "opponent": "相手の手の選び方"}, "戻り値": {"game": "1局の指標"}, "副作用": "opponent を呼ぶ", "エラー": "不正な設定・opponent が空なら invalid_argument"} */
[[nodiscard]] BenchmarkGame play_benchmark_game(const shogi::Position& start, const MatchConfig& config,
                                                const MoveChooser& opponent);

} // namespace kadoka::attack_route
