#pragma once

/*
{
  "責務": "同じ相手・手番・seed group で Random Family を対局させ、多様性・品質・速度の比較と学習 ablation の入力を作る",
  "依存": ["family.hpp", "kadoka_shogi_core"]
}
*/

#include "kadoka/random_avoid/family.hpp"

#include <functional>

namespace kadoka::random_avoid {

/*
{
  "責務": "比較の条件（すべての個体で同じにする）",
  "フィールド": {
    "seeds": "seed group（1 seed で先手と後手の2局）",
    "max_plies": "1局の手数上限（超えたら引き分け）",
    "early_collapse_ply": "この手数未満で負けたら早期崩壊とする（仮の値 #207）",
    "catastrophic_badness": "指した手の悪さがこの値以上なら破局とする（仮の値 #207）"
  }
}
*/
struct ComparisonOptions {
    std::vector<std::uint64_t> seeds{1};
    std::uint64_t max_plies = 100;
    std::uint64_t early_collapse_ply = 30;
    double catastrophic_badness = 0.8;
};

/*
{
  "責務": "1個体の比較結果",
  "フィールド": {
    "label": "個体名",
    "games": "対局数",
    "wins": "勝ち",
    "draws": "引き分け",
    "unique_positions": "重複しない局面数",
    "unique_edges": "重複しない局面と手の組の数",
    "unique_openings": "重複しない先頭8手の数",
    "opponent_responses": "相手の局面と手の組の重複しない数",
    "duplicate_edges": "重複した局面と手の組の数",
    "positions": "生成した局面の総数",
    "early_collapses": "早期崩壊の数",
    "catastrophic_moves": "破局の手の数",
    "seconds": "所要時間",
    "budget": "RandomnessBudget の合計",
    "records": "provenance の行（学習 ablation の入力）"
  }
}
*/
struct VariantReport {
    std::string label{};
    std::uint64_t games = 0;
    std::uint64_t wins = 0;
    std::uint64_t draws = 0;
    std::uint64_t unique_positions = 0;
    std::uint64_t unique_edges = 0;
    std::uint64_t unique_openings = 0;
    std::uint64_t opponent_responses = 0;
    std::uint64_t duplicate_edges = 0;
    std::uint64_t positions = 0;
    std::uint64_t early_collapses = 0;
    std::uint64_t catastrophic_moves = 0;
    double seconds = 0.0;
    RandomnessBudget budget{};
    std::vector<std::string> records{};
};

/*
{
  "責務": "相手の方策。局面・合法手・seed から合法手を1つ返す（MINOR などの接続口）"
}
*/
using Policy = std::function<Move(const shogi::Position&, std::span<const Move>, const RandomSeedKey&, std::uint64_t,
                                  std::uint64_t)>;

/*
{
  "責務": "uniform_policy: seed つきの一様乱数の相手を返す",
  "戻り値": { "policy": "方策" }
}
*/
[[nodiscard]] Policy uniform_policy();

/*
{
  "責務": "run_comparison: 各個体を同じ相手・seed・手番の条件で対局させる",
  "処理": ["seed ごとに先手と後手で1局ずつ指す", "合法手が無い側を負けにする", "局面と手の集合を数える"],
  "引数": { "configs": "比較する個体", "opponent": "共通の相手", "options": "条件" },
  "戻り値": { "reports": "configs と同じ順の結果" },
  "エラー": { "std::invalid_argument": "相手が空、または相手が合法手でない手を返した場合" }
}
*/
[[nodiscard]] std::vector<VariantReport> run_comparison(std::span<const RandomFamilyConfig> configs,
                                                        const Policy& opponent, const ComparisonOptions& options);

/*
{
  "責務": "pareto_front: 得点率と平均エントロピーの両方で他に劣らない個体の位置を返す（Strength × Diversity）",
  "引数": { "reports": "比較結果" },
  "戻り値": { "indices": "Pareto 最適な位置" }
}
*/
[[nodiscard]] std::vector<std::size_t> pareto_front(std::span<const VariantReport> reports);

/*
{
  "責務": "reports_json: 比較結果を JSON 配列にする（ダッシュボードの入力）",
  "引数": { "reports": "比較結果" },
  "戻り値": { "json": "provenance の行を含まない配列" }
}
*/
[[nodiscard]] std::string reports_json(std::span<const VariantReport> reports);

/*
{
  "責務": "run_ablation: 全個体の棋譜と、1個体を除いた棋譜で学習した指標の差を求める",
  "処理": ["全部の行で指標を求める", "個体を1つずつ除いて指標を求め、全部との差を寄与にする"],
  "引数": { "reports": "比較結果", "train_and_evaluate": "provenance の行で学習して指標を返す処理（学習器の接続口）" },
  "戻り値": { "contributions": "個体ごとの寄与（正なら含めると指標が上がる）" },
  "エラー": { "std::invalid_argument": "処理が空の場合" }
}
*/
[[nodiscard]] std::vector<std::pair<std::string, double>>
run_ablation(std::span<const VariantReport> reports,
             const std::function<double(std::span<const std::string>)>& train_and_evaluate);

} /* namespace kadoka::random_avoid */
