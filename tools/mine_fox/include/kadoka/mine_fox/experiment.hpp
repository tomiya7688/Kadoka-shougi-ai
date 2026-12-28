#pragma once

#include "kadoka/mine_fox/fox_league.hpp"
#include "kadoka/mine_fox/training_runner.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace kadoka::shogi::mine_fox {

/*
{
  "責務": { "GenerationExperimentConfig": "世代ごとの学習と対局評価の設定を保持する" },
  "フィールド": {
    "generations": "学習する世代数（暫定 preset、#504）",
    "eval_games": "世代ごとの評価対局数（暫定 preset、#504）",
    "eval_seed": "評価側のコンの乱数の種（暫定 preset、#504）",
    "training": "1世代ぶんの学習依頼。cores は 1 だけ",
    "eval_limits": "評価対局の上限"
  }
}
*/
struct GenerationExperimentConfig {
    std::uint32_t generations{3};
    std::uint32_t eval_games{10};
    std::uint64_t eval_seed{1};
    TrainingRunnerRequest training{};
    runtime::MatchLimits eval_limits{};
};

/*
{
  "責務": { "GenerationRow": "1世代の学習後の棋力と経験再利用・記憶量の測定値を保持する" },
  "フィールド": {
    "generation": "世代番号。0 は学習前",
    "metrics": "経験表の指標",
    "comparison": "相手との対局集計"
  }
}
*/
struct GenerationRow {
    std::uint64_t generation{0};
    StoreMetrics metrics{};
    ComparisonReport comparison{};
};

/*
{
  "責務": { "run_generation_experiment": "学習前と各世代の後に、同じ相手と対局させて測定する" },
  "処理": [
    "評価は Greedy のコンで行い、経験表は更新しない",
    "学習は run_training_via_runner を世代ごとに 1 回呼ぶ",
    "相手は Engine なら何でもよく、湯のみコウモリが実装されたら相手に渡す（#57、#58）"
  ],
  "引数": { "store": "学習する経験表（null 不可）", "opponent": "相手 Engine", "config": "設定", "opening": "開始局面" },
  "戻り値": { "rows": "学習前を含む generations+1 行" },
  "副作用": { "store": "学習され、世代が進む", "opponent": "search が呼ばれる" },
  "エラー": { "std::invalid_argument": "store が null、eval_games が 0、または学習依頼が不正" }
}
*/
[[nodiscard]] std::vector<GenerationRow> run_generation_experiment(const std::shared_ptr<ExperienceStore>& store,
                                                                   Engine& opponent,
                                                                   const GenerationExperimentConfig& config,
                                                                   const Position& opening);

/*
{
  "責務": { "format_experiment_tsv": "測定行をタブ区切りの表にする" },
  "引数": { "rows": "測定行" },
  "戻り値": { "tsv": "見出し行と世代ごとの行。末尾は LF" }
}
*/
[[nodiscard]] std::string format_experiment_tsv(const std::vector<GenerationRow>& rows);

} // namespace kadoka::shogi::mine_fox
