#pragma once

// {
//   "責務": "つめるやつの通常対局を固定seedで再現し、結果を集計する",
//   "補足": ["相手は seed 付きの無作為な合法手。強さの主張ではなく動作と再現性の確認に使う。攻撃性能の指標は #195"]
// }

#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::tsumeru {

// {
//   "責務": "EvaluationConfig: 対局の固定条件",
//   "フィールド": {"games": "対局数（偶数なら先後が同数）", "seed": "基準seed", "node_limit": "つめるやつの1手のノード上限",
//                  "max_plies": "手数の上限", "opening_plies": "seedで決める開始手数"}
// }
struct EvaluationConfig {
    int games{2};
    std::uint64_t seed{1};
    std::uint64_t node_limit{100000};
    std::uint32_t max_plies{200};
    int opening_plies{4};
};

// {
//   "責務": "GameRecord: 1局の結果",
//   "フィールド": {"seed": "この局のseed", "tsumeru_black": "つめるやつが先手か", "score": "つめるやつから見た 1勝 / -1負 / 0その他",
//                  "checkmate": "詰みで終わったか", "plies": "受理された手数", "illegal_outputs": "両者の非合法出力の合計",
//                  "moves": "開始局面以降の手（USI を空白区切り）"}
// }
struct GameRecord {
    std::uint64_t seed{0};
    bool tsumeru_black{true};
    int score{0};
    bool checkmate{false};
    std::uint32_t plies{0};
    std::uint32_t illegal_outputs{0};
    std::string moves{};
};

// {
//   "責務": "run_evaluation: 固定条件の対局を順に行う",
//   "処理": ["seedから開始局面を作る", "局ごとに先後を入れ替える", "時間の安全弁は実質無効にし、ノード上限だけで止める"],
//   "引数": {"config": "固定条件"},
//   "戻り値": {"records": "局ごとの結果。同じ条件なら同じ値"},
//   "エラー": {"std::invalid_argument": "games・node_limit・max_plies が0以下"}
// }
[[nodiscard]] std::vector<GameRecord> run_evaluation(const EvaluationConfig& config);

} // namespace kadoka::tsumeru
