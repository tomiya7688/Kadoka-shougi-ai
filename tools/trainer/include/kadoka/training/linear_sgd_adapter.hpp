#pragma once

#include "kadoka/training/trainer.hpp"

#include <cstddef>
#include <memory>
#include <string>

namespace kadoka::training {
class LinearSgdTrainer;
} // namespace kadoka::training

namespace kadoka::shogi::training {

// {
//   責務: [LinearSgdAdapter: 共通 Trainer I/F の入出力を、既存の線形モデル LinearSgdTrainer へ接続する],
//   処理: [1: 入力文字列（カンマ区切りの特徴量）と目標値を数値へ変換する] [2: 設定を LinearSgdTrainer の設定へ写す]
//         [3: epochごとに学習し進捗を hook へ渡す] [4: 間隔と最終epochでチェックポイントを作り hook へ渡す],
//   フィールド: [learning_rate_: 学習率（0より大きい有限値）] [tolerance_: 正解とみなす予測誤差の上限]
//              [model_: 学習済みまたは学習中の線形モデル（未学習のときは空）] [feature_count_: 特徴量の数]
//   補足: [入力は "0.5,1.25,-2" 形式、目標値は10進数の文字列。正解の判定は |予測 - 目標| <= tolerance で行う]
//         [既存の LinearSgdTrainer（kadoka::training）の名前空間と I/F は変えない]
// }
class LinearSgdAdapter final : public Trainer {
  public:
    // {
    //   責務: [kDefaultLearningRate: 既定の学習率（仮の値・#43）],
    //   補足: [#43 仮の値。学習率の調整は後続で行う]
    // }
    static constexpr double kDefaultLearningRate = 0.01; // #43 仮の値

    // {
    //   責務: [kDefaultTolerance: 正解とみなす予測誤差の既定の上限（仮の値・#43）],
    //   補足: [#43 仮の値。評価指標の決定後に見直す]
    // }
    static constexpr double kDefaultTolerance = 0.5; // #43 仮の値

    // {
    //   責務: [LinearSgdAdapter: 学習率と正解判定の許容誤差を設定して作る],
    //   引数: [learning_rate: 学習率（0より大きい有限値）] [tolerance: 正解判定の許容誤差（0以上の有限値）],
    //   エラー: [学習率・許容誤差が範囲外の場合はinvalid_argument]
    // }
    explicit LinearSgdAdapter(double learning_rate = kDefaultLearningRate, double tolerance = kDefaultTolerance);

    // {
    //   責務: [~LinearSgdAdapter: 内部の線形モデルを解放する],
    //   副作用: [なし]
    // }
    ~LinearSgdAdapter() override;

    // {
    //   責務: [id: 実装の識別子を返す],
    //   戻り値: [識別子文字列（checkpoint の trainer_id に使う）]
    // }
    [[nodiscard]] std::string id() const override;

    // {
    //   責務: [train: 訓練データで線形モデルを学習し、epochごとの進捗とチェックポイントを hook へ渡す],
    //   処理: [1: 設定を検査する] [2: 入力を数値へ変換し特徴量の数を揃える] [3: epochごとに学習し評価する]
    //         [4: 間隔と最終epochでチェックポイントを作る],
    //   引数: [training: 訓練データ（空不可）] [validation: 検証データ（空可）] [config: 学習設定] [callbacks: 任意の hook],
    //   戻り値: [epochごとの進捗の履歴],
    //   副作用: [内部の線形モデルを作り直す] [hook を呼ぶ]
    //   エラー: [設定・入力が不正な場合は invalid_argument] [学習が発散した場合は runtime_error] [hook の例外はそのまま伝える]
    // }
    [[nodiscard]] TrainingResult train(std::span<const TrainingExample> training,
                                       std::span<const TrainingExample> validation, const TrainingConfig& config,
                                       const TrainerCallbacks& callbacks = {}) override;

    // {
    //   責務: [evaluate: 学習済みの線形モデルで正解率を計算する（学習の状態は変えない）],
    //   引数: [examples: 評価データ],
    //   戻り値: [件数・正解数・正解率],
    //   副作用: [なし]
    //   エラー: [train の前に呼んだ場合は runtime_error] [入力が不正な場合は invalid_argument]
    // }
    [[nodiscard]] EvaluationMetrics evaluate(std::span<const TrainingExample> examples) const override;

  private:
    double learning_rate_{kDefaultLearningRate};
    double tolerance_{kDefaultTolerance};
    std::unique_ptr<kadoka::training::LinearSgdTrainer> model_{};
    std::size_t feature_count_{0};
};

} // namespace kadoka::shogi::training
