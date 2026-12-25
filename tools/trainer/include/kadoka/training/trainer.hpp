#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <vector>

namespace kadoka::shogi::training {

// {
//   責務: [TrainingExample: 学習・評価の1件（入力と正解の組）を表す],
//   フィールド: [input: 入力の文字列] [target: 正解の文字列]
// }
struct TrainingExample {
    std::string input{};
    std::string target{};
};

// {
//   責務: [TrainingConfig: 学習の設定（乱数seed・epoch数・チェックポイント間隔）を表す],
//   フィールド: [seed: 乱数の種（既定0）] [epochs: 学習のepoch数（既定1、0は拒否）]
//              [checkpoint_interval_epochs: チェックポイントを作る間隔（既定1、0は拒否）]
// }
struct TrainingConfig {
    std::uint64_t seed{0};
    std::size_t epochs{1};
    std::size_t checkpoint_interval_epochs{1};
};

// {
//   責務: [EvaluationMetrics: 評価の件数・正解数・正解率を表す],
//   フィールド: [samples: 評価した件数] [correct: 正解した件数] [accuracy: 正解率（件数0のとき0）]
// }
struct EvaluationMetrics {
    std::size_t samples{0};
    std::size_t correct{0};
    double accuracy{0.0};
};

// {
//   責務: [TrainingProgress: 完了したepochの訓練・検証の指標を表す],
//   フィールド: [epoch: 完了したepoch（1始まり）] [training: 訓練データの評価] [validation: 検証データの評価]
// }
struct TrainingProgress {
    std::size_t epoch{0};
    EvaluationMetrics training{};
    EvaluationMetrics validation{};
};

// {
//   責務: [TrainerCheckpoint: 学習器の保存内容（実装ID・epoch・payload）を表す],
//   フィールド: [trainer_id: 学習器の実装ID] [epoch: 保存時点のepoch] [payload: 保存内容の文字列]
// }
struct TrainerCheckpoint {
    std::string trainer_id{};
    std::size_t epoch{0};
    std::string payload{};
};

// {
//   責務: [TrainerCallbacks: 学習中の進捗とチェックポイントを受け取る任意のhookを保持する],
//   フィールド: [on_progress: epochごとに呼ぶhook（空なら何もしない）]
//              [on_checkpoint: チェックポイントを作る時に呼ぶhook（空なら何もしない）]
// }
struct TrainerCallbacks {
    std::function<void(const TrainingProgress&)> on_progress{};
    std::function<void(const TrainerCheckpoint&)> on_checkpoint{};
};

// {
//   責務: [TrainingResult: 学習の結果としてepochごとの進捗の履歴を表す],
//   フィールド: [history: epochごとの進捗（epoch順）]
// }
struct TrainingResult {
    std::vector<TrainingProgress> history{};
};

// {
//   責務: [Trainer: 学習方式を差し替えるための共通インターフェース（抽象基底）],
//   処理: [id: 実装のIDを返す] [train: 訓練・検証データで学習し進捗を返す] [evaluate: データで正解率を計算する（学習状態は変えない）],
//   補足: [実装は train と evaluate を定める。評価は const で状態を変えない]
// }
class Trainer {
public:
    virtual ~Trainer() = default;

    // {
    //   責務: [id: 学習器の実装IDを返す],
    //   戻り値: [実装を区別する文字列]
    // }
    [[nodiscard]] virtual std::string id() const = 0;

    // {
    //   責務: [train: 訓練データで学習し、検証データで評価しながらepochごとの進捗を返す],
    //   引数: [training: 訓練データ] [validation: 検証データ] [config: 学習設定] [callbacks: 任意のhook]
    //   戻り値: [epochごとの進捗の履歴]
    //   エラー: [設定や入力が不正な時は std::invalid_argument]
    // }
    [[nodiscard]] virtual TrainingResult train(
        std::span<const TrainingExample> training,
        std::span<const TrainingExample> validation,
        const TrainingConfig& config,
        const TrainerCallbacks& callbacks = {}
    ) = 0;

    // {
    //   責務: [evaluate: 与えたデータで正解率を計算する（学習の状態は変えない）],
    //   引数: [examples: 評価するデータ]
    //   戻り値: [件数・正解数・正解率]
    //   エラー: [入力が不正な時は std::invalid_argument]
    // }
    [[nodiscard]] virtual EvaluationMetrics evaluate(
        std::span<const TrainingExample> examples
    ) const = 0;
};

// {
//   責務: [serialize_training_config: 設定を安定した文字列にして学習設定の識別に使う],
//   引数: [config: 学習設定（epochs と checkpoint_interval_epochs は 0 不可）],
//   戻り値: [設定を表すJSON風の文字列],
//   エラー: [不正な設定は std::invalid_argument]
// }
[[nodiscard]] std::string serialize_training_config(
    const TrainingConfig& config
);

// {
//   責務: [ReferenceTrainer: Trainer の参照実装。入力ごとに最も多い正解を覚え、API の結線を確かめる],
//   フィールド: [counts_: 入力ごとの正解の出現数]
//   補足: [将棋の強さを表すものではない]
// }
class ReferenceTrainer final : public Trainer {
public:
    // {
    //   責務: [id: 参照実装のIDを返す],
    //   戻り値: [kadoka.reference_memorizer.v1]
    // }
    [[nodiscard]] std::string id() const override;

    // {
    //   責務: [train: 訓練データの正解の出現数を積み、epochごとに進捗とチェックポイントを hook へ渡す],
    //   引数: [training: 訓練データ] [validation: 検証データ] [config: 学習設定] [callbacks: 任意のhook]
    //   戻り値: [epochごとの進捗の履歴]
    //   エラー: [設定・訓練データ・入力が不正な時は std::invalid_argument]
    // }
    [[nodiscard]] TrainingResult train(
        std::span<const TrainingExample> training,
        std::span<const TrainingExample> validation,
        const TrainingConfig& config,
        const TrainerCallbacks& callbacks = {}
    ) override;

    // {
    //   責務: [evaluate: 覚えた正解と一致する件数から正解率を計算する],
    //   引数: [examples: 評価するデータ]
    //   戻り値: [件数・正解数・正解率]
    //   エラー: [入力が空のときは std::invalid_argument]
    // }
    [[nodiscard]] EvaluationMetrics evaluate(
        std::span<const TrainingExample> examples
    ) const override;

    // {
    //   責務: [serialize_checkpoint: 覚えた件数をcheckpoint用のJSON文字列にする],
    //   戻り値: [入力ごとの正解の件数を表すJSON文字列]
    // }
    [[nodiscard]] std::string serialize_checkpoint() const;

private:
    std::map<std::string, std::map<std::string, std::size_t>> counts_{};
};

} // namespace kadoka::shogi::training
