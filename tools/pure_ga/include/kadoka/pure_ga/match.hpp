#pragma once

// {
//   責務: [Genome を固定評価関数の Engine にし、固定計算量の対局・相手 suite・検証・昇格で世代を進める],
//   依存: [kadoka_shogi_pure_ga] [kadoka_shogi_alpha_beta] [kadoka_shogi_runtime] [kadoka_shogi_best_manifest]
// }

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/pure_ga/evolution.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace kadoka::pure_ga {

// {
//   責務: [GenomeEvaluator: 復号した重みで局面を手番側の視点の点にする],
//   フィールド: [config_: 復号した表現型]
// }
class GenomeEvaluator final : public alpha_beta::Evaluator {
  public:
    // {
    //   責務: [GenomeEvaluator: 表現型を受け取る]
    // }
    explicit GenomeEvaluator(DecodedConfig config);

    // {
    //   責務: [evaluate: 駒の価値と各項目に重みを掛けて足す],
    //   引数: [position: 局面],
    //   戻り値: [score: 手番側の視点の点]
    // }
    [[nodiscard]] int evaluate(const shogi::Position& position) const override;

  private:
    DecodedConfig config_;
};

// {
//   責務: [make_engine: 評価関数を固定した αβ 探索の Engine を作る（対局中は進化しない）],
//   処理: [1: 評価関数を所有する 2: 渡された深さ・ノード数の上限で探索し、同じ局面には同じ手を返す],
//   引数: [evaluator: 評価関数 | name: 表示名],
//   戻り値: [engine: Engine]
// }
std::unique_ptr<shogi::Engine> make_engine(std::unique_ptr<alpha_beta::Evaluator> evaluator, std::string name);

// {
//   責務: [OpponentSpec: 相手 suite の1件（識別子・固定 rating・seed から Engine を作る関数）],
//   補足: [公式AIや Pure AI の追加は呼び出し側がこの形で足す（#317 の Registry との接続口）。id は空白とカンマを含めない]
// }
struct OpponentSpec {
    std::string id;
    double rating = 1500.0; // 仮の値 #393
    std::function<std::unique_ptr<shogi::Engine>(std::uint64_t)> make;
};

// {
//   責務: [training_opponents: 学習用の相手（random・random_avoid・material の baseline）を返す]
// }
std::vector<OpponentSpec> training_opponents();

// {
//   責務: [validation_opponents: 学習に使わない固定の検証 suite（玉安全評価と material）を返す]
// }
std::vector<OpponentSpec> validation_opponents();

// {
//   責務: [sample_opponents: 世代番号でずらしながら相手を重複なく選ぶ（rotation）],
//   引数: [pool: 候補 | count: 人数 | generation: 世代],
//   戻り値: [chosen: 選んだ相手]
// }
std::vector<OpponentSpec> sample_opponents(const std::vector<OpponentSpec>& pool, std::size_t count,
                                           std::uint32_t generation);

// {
//   責務: [EvalBudget: 全個体共通の固定計算量と対局条件],
//   フィールド: [depth/node_limit: 1手の探索上限 | max_plies: 最大手数（到達は引き分け扱い）
//     | opening_plies: 開始局面の無作為手数 | seed_pairs: 相手ごとの先後ペア数]
// }
struct EvalBudget {
    unsigned depth = 2;              // 仮の値 #393
    std::uint64_t node_limit = 2000; // 仮の値 #393
    std::uint32_t max_plies = 160;   // 仮の値 #393
    unsigned opening_plies = 4;      // 仮の値 #393
    std::uint32_t seed_pairs = 2;    // 仮の値 #393
};

// {
//   責務: [play_suite: 1個体を各相手と先後ペアで対局させる],
//   処理: [1: seed から開始局面を作る 2: 先後を入れ替えて対局する 3: 不正手・例外を記録する],
//   引数: [candidate: 個体の Engine を作る関数 | opponents: 相手 | budget: 条件 | seed: 開始局面と相手の seed],
//   戻り値: [tallies: 相手ごとの結果],
//   エラー: [相手側の例外はそのまま送出する]
// }
std::vector<MatchTally> play_suite(const std::function<std::unique_ptr<shogi::Engine>()>& candidate,
                                   const std::vector<OpponentSpec>& opponents, const EvalBudget& budget,
                                   std::uint64_t seed);

// {
//   責務: [TrainerConfig: 世代運用の固定設定],
//   フィールド: [ga: GA 設定 | budget: 対局条件 | weights: 集約係数 | criteria: 昇格基準
//     | opponents_per_generation: 世代ごとに選ぶ相手数 | past_champions: 相手に加える直近の旧 Champion 数]
// }
struct TrainerConfig {
    GaConfig ga{};
    EvalBudget budget{};
    FitnessWeights weights{};
    PromotionCriteria criteria{};
    std::size_t opponents_per_generation = 2; // 仮の値 #393
    std::size_t past_champions = 2;           // 仮の値 #393
};

// {
//   責務: [start_run: 第0世代と、相手一覧・設定 hash を持つ進化の状態を作る],
//   引数: [schema: 遺伝子定義 | config: 設定 | training: 学習相手 | validation: 検証 suite],
//   戻り値: [run: 進化の状態]
// }
EvolutionRun start_run(const GenomeSchema& schema, const TrainerConfig& config,
                       const std::vector<OpponentSpec>& training, const std::vector<OpponentSpec>& validation);

// {
//   責務: [train_generation: 1世代を評価・記録・昇格判定して次世代を作る],
//   処理: [1: 設定 hash を照合する 2: 全個体を同じ相手と開始局面で評価する 3: 世代記録を作る
//     4: 世代最良を固定の検証 suite と現 Champion との対局で判定する 5: GA を1世代進める],
//   引数: [run: 進化の状態 | schema・config・training・validation: start_run と同じもの],
//   エラー: [std::runtime_error: 設定か相手一覧が開始時と違う]
// }
void train_generation(EvolutionRun& run, const GenomeSchema& schema, const TrainerConfig& config,
                      const std::vector<OpponentSpec>& training, const std::vector<OpponentSpec>& validation);

// {
//   責務: [make_champion_participant: 固定した Champion の Registry 参加者情報（pure_ga_eval_weights_v1）を作る],
//   引数: [genome: Champion の遺伝子型 | schema: 遺伝子定義 | budget: 対局条件],
//   戻り値: [participant: 参加者情報]
// }
best::Participant make_champion_participant(const Genome& genome, const GenomeSchema& schema, const EvalBudget& budget);

} // namespace kadoka::pure_ga
