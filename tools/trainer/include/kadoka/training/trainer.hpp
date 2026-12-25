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
//   責務: [TrainingExample: 学習・評価の1件の入力と正解の組を保持する],
//   フィールド: [input: 入力（文字列）] [target: 正解（文字列）]
// }
struct TrainingExample {
    std::string input{};
    std::string target{};
};

// {
//   責務: [TrainingConfig: 学習の設定（乱数の種・epoch数・チェックポイント間隔）を保持する],
//   フィールド: [seed: 乱数の種（既定0）] [epochs: 学習するepoch数（既定1、0は拒否）]
//              [checkpoint_interval_epochs: チェックポイントを作る間隔（既定1、0は拒否）]
// }
struct TrainingConfig {
    std::uint64_t seed{0};
    std::size_t epochs{1};
    std::size_t checkpoint_interval_epochs{1};
};

// {
//   責務: [EvaluationMetrics: 評価の件数・正解数・正解率を保持する],
//   フィールド: [samples: 評価した件数] [correct: 正解と一致した件数] [accuracy: 正解率（件数0なら0）]
// }
struct EvaluationMetrics {
    std::size_t samples{0};
    std::size_t correct{0};
    double accuracy{0.0};
};

// {
//   責務: [TrainingProgress: 完了した1epochの訓練・検証の指標を保持する],
//   フィールド: [epoch: 完了したepoch番号（1始まり）] [training: 訓練データの評価] [validation: 検証データの評価]
// }
struct TrainingProgress {
    std::size_t epoch{0};
    EvaluationMetrics training{};
    EvaluationMetrics validation{};
};

// {
//   責務: [TrainerCheckpoint: チェックポイントの実装ID・epoch・保存内容を保持する],
//   フィールド: [trainer_id: 実装の識別子] [epoch: チェックポイントを作ったepoch番号] [payload: 保存内容の文字列]
// }
struct TrainerCheckpoint {
    std::string trainer_id{};
    std::size_t epoch{0};
    std::string payload{};
};

// {
//   責務: [TrainerCallbacks: 学習中の進捗とチェックポイントを外部へ渡す任意のhookを保持する],
//   フィールド: [on_progress: epoch完了ごとに呼ぶhook（空なら何もしない）]
//              [on_checkpoint: 間隔と最終epochで呼ぶhook（空なら何もしない）]
//   補足: [hook内で出た例外は握りつぶさず呼び出し元へ伝える]
// }
struct TrainerCallbacks {
    std::function<void(const TrainingProgress&)> on_progress{};
    std::function<void(const TrainerCheckpoint&)> on_checkpoint{};
};

// {
//   責務: [TrainingResult: 学習の結果としてepochごとの進捗の履歴を保持する],
//   フィールド: [history: epochごとの TrainingProgress（epoch順）]
// }
struct TrainingResult {
    std::vector<TrainingProgress> history{};
};

// {
//   責務: [Trainer: 学習方式を差し替えるための共通インターフェース（train・evaluate・識別子）],
//   処理: [train: 訓練データで学習し、epochごとに進捗とチェックポイントをhookへ渡す] [evaluate: 学習の状態を変えずに正解率を計算する],
//   補足: [個別の学習手法は本クラスを継承して実装する]
// }
class Trainer {
public:
    virtual ~Trainer() = default;

    // {
    //   責務: [id: 実装の識別子を返す],
    //   戻り値: [実装の識別子（チェックポイントの照合に使う）]
    // }
    [[nodiscard]] virtual std::string id() const = 0;

    // {
    //   責務: [train: 訓練データで学習し、検証データで各epochを評価する],
    //   処理: [1: 設定の検査（epochs・間隔が0なら拒否）] [2: epochごとに学習し評価する] [3: 進捗とチェックポイントをhookへ渡す],
    //   引数: [training: 訓練データ] [validation: 検証データ] [config: 学習の設定] [callbacks: 任意のhook],
    //   戻り値: [TrainingResult: epochごとの進捗の履歴],
    //   副作用: [実装が保持する学習の状態を更新する],
    //   エラー: [std::invalid_argument: 設定の不正、空の訓練データ、空の入力・正解]
    // }
    [[nodiscard]] virtual TrainingResult train(
        std::span<const TrainingExample> training,
        std::span<const TrainingExample> validation,
        const TrainingConfig& config,
        const TrainerCallbacks& callbacks = {}
    ) = 0;

    // {
    //   責務: [evaluate: 与えたデータの正解率を計算する（学習の状態は変えない）],
    //   引数: [examples: 評価するデータ],
    //   戻り値: [EvaluationMetrics: 件数・正解数・正解率],
    //   エラー: [std::invalid_argument: 空の入力・正解]
    // }
    [[nodiscard]] virtual EvaluationMetrics evaluate(
        std::span<const TrainingExample> examples
    ) const = 0;
};

// {
//   責務: [serialize_training_config: 学習設定を安定した文字列にする（学習設定の識別に使う）],
//   処理: [1: 設定を検査する] [2: 固定の順序・書式でJSON文字列にする],
//   引数: [config: 学習の設定],
//   戻り値: [JSON文字列（同じ設定なら常に同じ内容）],
//   エラー: [std::invalid_argument: epochs または checkpoint_interval_epochs が0]
// }
[[nodiscard]] std::string serialize_training_config(
    const TrainingConfig& config
);

// {
//   責務: [ReferenceTrainer: Trainer の参照実装。入力ごとに最も多い正解を覚える（API の結線と契約テスト用）],
//   処理: [train: 訓練データの件数を入力ごとに数え、epochごとに評価する] [evaluate: 覚えた正解と一致した件数から正解率を計算する],
//   フィールド: [counts_: 入力ごとの正解の出現件数]
//   補足: [将棋の強さを表すものではない]
// }
class ReferenceTrainer final : public Trainer {
public:
    // {
    //   責務: [id: 参照実装の識別子を返す],
    //   戻り値: [kadoka.reference_memorizer.v1]
    // }
    [[nodiscard]] std::string id() const override;

    // {
    //   責務: [train: 訓練データの件数を入力ごとに数え、epochごとに進捗とチェックポイントをhookへ渡す],
    //   処理: [1: 設定と入力を検査する] [2: 件数を積み上げ、訓練・検証の指標を計算する] [3: 進捗を渡し、間隔と最終epochでチェックポイントを渡す],
    //   引数: [training: 訓練データ] [validation: 検証データ] [config: 学習の設定] [callbacks: 任意のhook],
    //   戻り値: [TrainingResult: epochごとの進捗の履歴],
    //   副作用: [counts_ を更新する（開始時に一度クリアする）],
    //   エラー: [std::invalid_argument: 設定の不正、空の訓練データ、空の入力・正解]
    // }
    [[nodiscard]] TrainingResult train(
        std::span<const TrainingExample> training,
        std::span<const TrainingExample> validation,
        const TrainingConfig& config,
        const TrainerCallbacks& callbacks = {}
    ) override;

    // {
    //   責務: [evaluate: 覚えた正解と一致する件数から正解率を計算する（同数の正解は辞書順で小さい方を選ぶ）],
    //   引数: [examples: 評価するデータ],
    //   戻り値: [EvaluationMetrics: 件数・正解数・正解率],
    //   エラー: [std::invalid_argument: 空の入力・正解]
    // }
    [[nodiscard]] EvaluationMetrics evaluate(
        std::span<const TrainingExample> examples
    ) const override;

    // {
    //   責務: [serialize_checkpoint: 覚えた件数をJSON文字列にする（チェックポイントの内容）],
    //   戻り値: [JSON文字列（入力と正解を辞書順に並べた件数）]
    // }
    [[nodiscard]] std::string serialize_checkpoint() const;

private:
    std::map<std::string, std::map<std::string, std::size_t>> counts_{};
};

} // namespace kadoka::shogi::training
