#pragma once

#include "kadoka/training/checkpoint_store.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <random>
#include <string>
#include <vector>

namespace kadoka::training {

// {
//   責務: [TrainingExample: 学習1件の入力特徴量と教師値を保持する],
//   フィールド: [features: 入力特徴量（有限値のみ）] [target: 教師値（有限値）]
// }
struct TrainingExample {
    std::vector<double> features;
    double target = 0.0;
};

// {
//   責務: [ReferenceTrainerConfig: reference trainer の学習設定と再現用の識別子を保持する],
//   フィールド: [feature_count: 入力特徴量の数（1以上）] [learning_rate: 学習率（0より大きい有限値）]
//              [seed: 入力順のシャッフルに使う乱数の種] [config_hash: 学習設定の識別子（checkpoint照合に使う。空不可）]
//              [dataset_version: 学習に使うdatasetの版]
// }
struct ReferenceTrainerConfig {
    std::size_t feature_count = 0;
    double learning_rate = 0.0;
    std::uint64_t seed = 0;
    std::string config_hash;
    std::string dataset_version;
};

// {
//   責務: [Trainer: 学習器の共通インターフェース。学習・推論・checkpointの保存と復元を定める],
//   処理: [train_epoch: 1epoch分の学習を行い平均損失を返す] [predict: 特徴量から予測値を返す]
//         [save_state: 再開に必要な状態をcheckpoint用の値にする] [restore_state: checkpoint用の値から状態を戻す]
// }
class Trainer {
  public:
    virtual ~Trainer() = default;

    // {
    //   責務: [train_epoch: 与えられた学習データで1epoch学習し、学習前の予測による平均二乗損失を返す],
    //   引数: [data: 学習データ（空不可）],
    //   戻り値: [mean_loss: 学習中に観測した平均二乗損失],
    //   エラー: [データが空、特徴量の数が一致しない、値が有限でない場合はinvalid_argument]
    //          [学習が発散して有限値でなくなった場合はruntime_error]
    // }
    virtual double train_epoch(const std::vector<TrainingExample>& data) = 0;

    // {
    //   責務: [predict: 特徴量から予測値を返す],
    //   引数: [features: 入力特徴量（学習器の特徴量の数と一致すること）],
    //   戻り値: [prediction: 予測値],
    //   エラー: [特徴量の数が一致しない場合はinvalid_argument]
    // }
    virtual double predict(const std::vector<double>& features) const = 0;

    // {
    //   責務: [save_state: 再開に必要な状態をcheckpointの値へ変換する],
    //   引数: [metrics: checkpointに残す指標],
    //   戻り値: [state: save_checkpointへ渡せる学習状態]
    // }
    virtual CheckpointState save_state(const std::map<std::string, double>& metrics) const = 0;

    // {
    //   責務: [restore_state: checkpointの値から学習状態を戻す],
    //   引数: [state: load_checkpointで読み込んだ学習状態],
    //   戻り値: [],
    //   エラー: [学習設定の識別子が一致しない、または形式が壊れている場合はruntime_error]
    // }
    virtual void restore_state(const CheckpointState& state) = 0;
};

// {
//   責務: [LinearSgdTrainer: 線形モデルを確率的勾配降下法で学習する reference trainer],
//   処理: [1: 設定を検査して重みと乱数を初期化する] [2: epochごとに入力順を乱数で並べ替える]
//         [3: 1件ずつ勾配を更新する] [4: 重み・乱数状態をcheckpointへ符号化する],
//   フィールド: [config_: 学習設定] [weights_: 特徴量ごとの重み] [bias_: 切片]
//              [epoch_: 完了したepoch数] [step_: 重み更新の回数] [rng_: 入力順の乱数生成器]
//   補足: [同じ設定・同じデータ・同じ種なら、中断して復元しても結果が一致する]
// }
class LinearSgdTrainer final : public Trainer {
  public:
    // {
    //   責務: [LinearSgdTrainer: 設定を検査し、重みを0で初期化する],
    //   引数: [config: 学習設定],
    //   エラー: [特徴量の数が0、学習率が正の有限値でない、設定の識別子が空の場合はinvalid_argument]
    // }
    explicit LinearSgdTrainer(ReferenceTrainerConfig config);

    // {
    //   責務: [train_epoch: 1epoch分の確率的勾配降下を行う],
    //   処理: [1: データを検査する] [2: 入力順を乱数で並べ替える] [3: 1件ごとに損失を計算し重みを更新する]
    //         [4: epoch数を進め、平均損失を返す],
    //   引数: [data: 学習データ（空不可）],
    //   戻り値: [mean_loss: 学習前の予測による平均二乗損失],
    //   エラー: [データが不正ならinvalid_argument] [発散時はruntime_error]
    // }
    double train_epoch(const std::vector<TrainingExample>& data) override;

    // {
    //   責務: [predict: 線形モデルで予測する],
    //   引数: [features: 入力特徴量],
    //   戻り値: [prediction: bias + 重みと特徴量の内積],
    //   エラー: [特徴量の数が一致しない場合はinvalid_argument]
    // }
    double predict(const std::vector<double>& features) const override;

    // {
    //   責務: [save_state: 重み・切片・乱数状態・epoch・stepを checkpoint の値へ符号化する],
    //   引数: [metrics: checkpointに残す指標（lossは学習時の値を含めるとよい）],
    //   戻り値: [state: save_checkpointへ渡せる学習状態]
    // }
    CheckpointState save_state(const std::map<std::string, double>& metrics) const override;

    // {
    //   責務: [restore_state: checkpointから重み・乱数状態・epoch・stepを復元する],
    //   処理: [1: 学習設定の識別子が一致することを確かめる] [2: 重みの長さと乱数状態の形式を検査する]
    //         [3: 値を復元する],
    //   引数: [state: load_checkpointで読み込んだ学習状態],
    //   エラー: [識別子が不一致、形式が不正な場合はruntime_error]
    // }
    void restore_state(const CheckpointState& state) override;

    // {
    //   責務: [epoch: 完了したepoch数を返す],
    //   戻り値: [epoch: 完了したepoch数]
    // }
    std::uint64_t epoch() const noexcept;

    // {
    //   責務: [step: 重み更新の回数を返す],
    //   戻り値: [step: 重み更新の回数]
    // }
    std::uint64_t step() const noexcept;

    // {
    //   責務: [weights: 特徴量ごとの重みを返す],
    //   戻り値: [weights: 重みの列（特徴量と同じ順）]
    // }
    const std::vector<double>& weights() const noexcept;

    // {
    //   責務: [bias: 切片を返す],
    //   戻り値: [bias: 切片]
    // }
    double bias() const noexcept;

  private:
    ReferenceTrainerConfig config_;
    std::vector<double> weights_;
    double bias_ = 0.0;
    std::uint64_t epoch_ = 0;
    std::uint64_t step_ = 0;
    std::mt19937_64 rng_;
};

} // namespace kadoka::training
