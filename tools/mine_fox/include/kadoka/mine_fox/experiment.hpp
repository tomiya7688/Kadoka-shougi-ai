#pragma once

#include "kadoka/mine_fox/fox_league.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace kadoka::shogi::mine_fox {

/*
{
  "責務": { "UniformLegalEngine": "合法手から一様に選ぶ比較用の基準相手。学習しない" },
  "フィールド": { "rng_": "seed 固定の乱数列" }
}
*/
class UniformLegalEngine final : public Engine {
  public:
    /*
    {
      "責務": { "UniformLegalEngine": "seed で基準相手を作る" },
      "引数": { "seed": "乱数の種" }
    }
    */
    explicit UniformLegalEngine(std::uint64_t seed);

    /*
    {
      "責務": { "name": "基準相手の名前を返す" },
      "戻り値": { "name": "uniform_legal" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "合法手から一様に1手を選ぶ" },
      "引数": { "position": "対象局面", "limits": "使わない" },
      "戻り値": { "result": "合法手が無ければ投了" },
      "副作用": { "rng_": "進む" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    using Engine::search;

  private:
    FoxRng rng_;
};

/*
{
  "責務": { "ExperimentConfig": "世代ごとの学習と評価の実験条件を保持する" },
  "フィールド": {
    "generations": "世代数",
    "self_play": "1世代ぶんの自己対局設定",
    "evaluation_games": "世代ごとの評価対局数",
    "evaluation_limits": "評価対局の共通上限"
  }
}
*/
struct ExperimentConfig {
    std::uint32_t generations{1};
    SelfPlayConfig self_play{};
    std::uint32_t evaluation_games{2};
    runtime::MatchLimits evaluation_limits{};
};

/*
{
  "責務": { "GenerationRow": "1世代終了時の学習効率・記憶量・評価結果を保持する" },
  "フィールド": {
    "generation": "世代番号",
    "store": "経験表の指標（集約率・再利用率・概算バイト数）",
    "visited_position_keys": "累計自己対局で現れた局面の種類数（履歴なしのキー）",
    "visited_path_keys": "同じ対局を 経路+局面 で数えた種類数（履歴ありのキー）",
    "evaluation": "相手との対局集計",
    "unknown_position_rate": "評価対局でコンが指した局面のうち未学習だった割合"
  }
}
*/
struct GenerationRow {
    std::uint64_t generation{0};
    StoreMetrics store{};
    std::size_t visited_position_keys{0};
    std::size_t visited_path_keys{0};
    ComparisonReport evaluation{};
    double unknown_position_rate{0.0};
};

/*
{
  "責務": { "run_experiment": "自己対局で学習しながら、世代ごとに相手と対局して指標を集める" },
  "処理": [
    "世代ごとに自己対局を行い、同じ着手列を局面キーと経路キーの両方で数える（履歴あり/なしの経験集約 ablation）",
    "学習した store を exploit だけの FoxEngine で相手と対局させる。評価では学習しない",
    "相手は Engine I/F なら何でもよく、湯のみコウモリ（#57）もここへ差し込む"
  ],
  "引数": { "store": "学習対象（null 不可）", "opponent": "相手", "config": "実験条件", "opening": "開始局面" },
  "戻り値": { "rows": "世代順の指標" },
  "副作用": { "store": "学習され、世代が進む" },
  "エラー": { "std::invalid_argument": "generations か evaluation_games が 0、または自己対局の設定が不正" }
}
*/
[[nodiscard]] std::vector<GenerationRow> run_experiment(const std::shared_ptr<ExperienceStore>& store, Engine& opponent,
                                                        const ExperimentConfig& config, const Position& opening);

} // namespace kadoka::shogi::mine_fox
