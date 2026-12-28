#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <vector>

namespace kadoka::shogi::training {

/*
{
  "責務": { "TrainingExample": "学習・評価の1件（入力の文字列と正解の文字列の組）を保持する" },
  "フィールド": {
    "input": "入力（空不可）",
    "target": "正解（空不可）"
  }
}
*/
struct TrainingExample {
    std::string input{};
    std::string target{};
};

/*
{
  "責務": { "TrainingConfig": "学習の設定（乱数の種・epoch数・チェックポイント間隔）を保持する" },
  "フィールド": {
    "seed": "乱数の種（既定 0。再現のため結果の識別に使う。仮の値: #43）",
    "epochs": "学習する epoch 数（既定 1。0 は拒否する。仮の値: #43）",
    "checkpoint_interval_epochs": "チェックポイントを作る epoch の間隔（既定 1。0 は拒否する。仮の値: #43）"
  }
}
*/
struct TrainingConfig {
    std::uint64_t seed{0};
    std::size_t epochs{1};
    std::size_t checkpoint_interval_epochs{1};
};

/*
{
  "責務": { "EvaluationMetrics": "評価の結果（件数・正解数・正解率）を保持する" },
  "フィールド": {
    "samples": "評価した件数",
    "correct": "正解と一致した件数",
    "accuracy": "正解率（件数0のときは0）"
  }
}
*/
struct EvaluationMetrics {
    std::size_t samples{0};
    std::size_t correct{0};
    double accuracy{0.0};
};

/*
{
  "責務": { "TrainingProgress": "完了した1epochの進捗（訓練と検証の評価）を保持する" },
  "フィールド": {
    "epoch": "完了した epoch 番号（1始まり）",
    "training": "訓練データの評価",
    "validation": "検証データの評価（検証データが空なら件数0）"
  }
}
*/
struct TrainingProgress {
    std::size_t epoch{0};
    EvaluationMetrics training{};
    EvaluationMetrics validation{};
};

/*
{
  "責務": { "TrainerCheckpoint": "チェックポイント1件（実装の識別子・epoch・保存内容）を保持する" },
  "フィールド": {
    "trainer_id": "作った実装の識別子",
    "epoch": "チェックポイントを作った epoch 番号",
    "payload": "保存内容の文字列（JSON 形式）"
  }
}
*/
struct TrainerCheckpoint {
    std::string trainer_id{};
    std::size_t epoch{0};
    std::string payload{};
};

/*
{
  "責務": { "TrainerCallbacks": "学習中に呼ばれる任意の hook（進捗・チェックポイント）を保持する" },
  "フィールド": {
    "on_progress": "epoch 完了ごとに進捗を受け取る hook（空なら何もしない）",
    "on_checkpoint": "チェックポイントごとに内容を受け取る hook（空なら何もしない）"
  },
  "補足": ["hook の中で例外が出た場合は握りつぶさず、呼び出し元へ伝える"]
}
*/
struct TrainerCallbacks {
    std::function<void(const TrainingProgress&)> on_progress{};
    std::function<void(const TrainerCheckpoint&)> on_checkpoint{};
};

/*
{
  "責務": { "TrainingResult": "学習の結果として epoch ごとの進捗の履歴を保持する" },
  "フィールド": { "history": "epoch ごとの進捗（epoch 番号の昇順）" }
}
*/
struct TrainingResult {
    std::vector<TrainingProgress> history{};
};

/*
{
  "責務": { "Trainer": "学習器の共通インターフェース。識別子・学習・評価を定める" },
  "処理": ["id で実装の識別子を返す", "train で学習し進捗とチェックポイントを hook へ渡す", "evaluate で学習の状態を変えずに評価する"],
  "補足": ["実装は Trainer を継承して差し替える（学習手法の違いは実装の中に閉じる）"]
}
*/
class Trainer {
  public:
    virtual ~Trainer() = default;

    /*
    {
      "責務": { "id": "実装の識別子を返す" },
      "戻り値": { "id": "実装を表す文字列（checkpoint の trainer_id に使う）" },
      "副作用": [],
      "エラー": {}
    }
    */
    [[nodiscard]] virtual std::string id() const = 0;

    /*
    {
      "責務": { "train": "訓練データで学習し、epoch ごとの進捗とチェックポイントを hook へ渡す" },
      "引数": {
        "training": "訓練データ（空不可）",
        "validation": "検証データ（空可）",
        "config": "学習設定",
        "callbacks": "任意の hook（既定は何もしない）"
      },
      "戻り値": { "result": "epoch ごとの進捗の履歴" },
      "副作用": ["学習器の内部状態を更新する", "hook を呼ぶ"],
      "エラー": {
        "std::invalid_argument": "設定や入力が不正な場合",
        "hook の例外": "握りつぶさず、そのまま伝える"
      }
    }
    */
    [[nodiscard]] virtual TrainingResult train(std::span<const TrainingExample> training,
                                               std::span<const TrainingExample> validation,
                                               const TrainingConfig& config,
                                               const TrainerCallbacks& callbacks = {}) = 0;

    /*
    {
      "責務": { "evaluate": "与えたデータで正解率を計算する（学習の状態は変えない）" },
      "引数": { "examples": "評価データ" },
      "戻り値": { "metrics": "件数・正解数・正解率" },
      "副作用": [],
      "エラー": { "std::invalid_argument": "入力が不正な場合（実装が定める）" }
    }
    */
    [[nodiscard]] virtual EvaluationMetrics evaluate(std::span<const TrainingExample> examples) const = 0;
};

/*
{
  "責務": { "serialize_training_config": "学習設定を安定した JSON 文字列にする（学習設定の識別に使う）" },
  "引数": { "config": "学習設定（epochs と checkpoint 間隔は 0 を拒否する）" },
  "戻り値": { "json": "schema・version・seed・epochs・checkpoint 間隔を含む文字列" },
  "副作用": [],
  "エラー": { "std::invalid_argument": "epochs または checkpoint 間隔が 0 の場合" }
}
*/
[[nodiscard]] std::string serialize_training_config(const TrainingConfig& config);

/*
{
  "責務": { "ReferenceTrainer": "Trainer の参照実装。入力ごとに最も多い正解を覚える（API の結線を確かめるための基準）" },
  "処理": ["train で入力と正解の件数を数える", "evaluate で入力ごとに覚えた正解と一致するかを数える", "serialize_checkpoint で覚えた件数を JSON にする"],
  "フィールド": { "counts_": "入力ごとの正解の件数（入力→正解→件数）" },
  "補足": ["将棋の強さを表すものではない", "同数の正解は辞書順で小さい方を選ぶ"]
}
*/
class ReferenceTrainer final : public Trainer {
  public:
    /*
    {
      "責務": { "id": "参照実装の識別子を返す" },
      "戻り値": { "id": "kadoka.reference_memorizer.v1" },
      "副作用": [],
      "エラー": {}
    }
    */
    [[nodiscard]] std::string id() const override;

    /*
    {
      "責務": { "train": "入力と正解の件数を epoch ごとに数え直し、進捗とチェックポイントを hook へ渡す" },
      "処理": ["設定と入力を検査する", "epoch ごとに件数を加える", "進捗を評価して hook へ渡す", "間隔の倍数と最後の epoch でチェックポイントを渡す"],
      "引数": {
        "training": "訓練データ（空不可）",
        "validation": "検証データ（空可）",
        "config": "学習設定",
        "callbacks": "任意の hook"
      },
      "戻り値": { "result": "epoch ごとの進捗の履歴" },
      "副作用": ["件数の表を作り直す", "hook を呼ぶ"],
      "エラー": { "std::invalid_argument": "設定・入力が不正な場合" }
    }
    */
    [[nodiscard]] TrainingResult train(std::span<const TrainingExample> training,
                                       std::span<const TrainingExample> validation, const TrainingConfig& config,
                                       const TrainerCallbacks& callbacks = {}) override;

    /*
    {
      "責務": { "evaluate": "覚えた正解と一致する件数から正解率を計算する" },
      "引数": { "examples": "評価データ" },
      "戻り値": { "metrics": "件数・正解数・正解率（入力を覚えていない件は不一致）" },
      "副作用": [],
      "エラー": { "std::invalid_argument": "入力が空の場合" }
    }
    */
    [[nodiscard]] EvaluationMetrics evaluate(std::span<const TrainingExample> examples) const override;

    /*
    {
      "責務": { "serialize_checkpoint": "覚えた件数を checkpoint の JSON 文字列にする" },
      "戻り値": { "json": "schema・version・入力ごとの正解件数を含む文字列" },
      "副作用": [],
      "エラー": {}
    }
    */
    [[nodiscard]] std::string serialize_checkpoint() const;

  private:
    std::map<std::string, std::map<std::string, std::size_t>> counts_{};
};

} // namespace kadoka::shogi::training
