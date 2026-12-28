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
  "責務": { "TrainingExample": "学習と評価で使う1件の入力と正解の組を表す" },
  "フィールド": {
    "input": "入力を表す文字列（空不可）",
    "target": "正解を表す文字列（空不可）"
  }
}
*/
struct TrainingExample {
    std::string input{};
    std::string target{};
};

/*
{
  "責務": { "TrainingConfig": "学習の再現に必要な設定値を保持する" },
  "フィールド": {
    "seed": "乱数の種。同じ種と入力なら同じ結果になる",
    "epochs": "学習する世代数（0は不可）",
    "checkpoint_interval_epochs": "チェックポイントを作る世代の間隔（0は不可）"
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
  "責務": { "EvaluationMetrics": "評価の件数・正解数・正解率をまとめる" },
  "フィールド": {
    "samples": "評価した件数",
    "correct": "正解と一致した件数",
    "accuracy": "正解率（件数が0のときは0）"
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
  "責務": { "TrainingProgress": "1世代分の学習進捗を、学習用と検証用の評価で表す" },
  "フィールド": {
    "epoch": "世代番号（1から始まる）",
    "training": "学習データに対する評価",
    "validation": "検証データに対する評価"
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
  "責務": { "TrainerCheckpoint": "学習器の途中状態を、保存と再開に使える形で表す" },
  "フィールド": {
    "trainer_id": "作成した学習器の識別子",
    "epoch": "チェックポイントを作った世代番号",
    "payload": "学習器が作った状態の文字列（JSON形式）"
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
  "責務": { "TrainerCallbacks": "学習中の進捗とチェックポイントを外部へ渡す hook をまとめる" },
  "フィールド": {
    "on_progress": "世代ごとの進捗を受け取る関数（空なら呼ばない）",
    "on_checkpoint": "チェックポイントを受け取る関数（空なら呼ばない）"
  },
  "補足": ["hook が投げた例外は、学習の失敗として呼び出し元へ伝わる"]
}
*/
struct TrainerCallbacks {
    std::function<void(const TrainingProgress&)> on_progress{};
    std::function<void(const TrainerCheckpoint&)> on_checkpoint{};
};

/*
{
  "責務": { "TrainingResult": "学習の全世代の進捗履歴を返す" },
  "フィールド": { "history": "世代順に並んだ進捗の一覧" }
}
*/
struct TrainingResult {
    std::vector<TrainingProgress> history{};
};

/*
{
  "責務": { "Trainer": "学習方式を差し替えるための共通 I/F を定義する" },
  "処理": ["学習器の識別子を返す", "学習データで世代ごとに学習し、進捗を返す", "評価データの正解率を返す"]
}
*/
class Trainer {
  public:
    virtual ~Trainer() = default;

    /*
    {
      "責務": { "id": "学習器の識別子を返す" },
      "戻り値": { "id": "学習器を一意に表す文字列" }
    }
    */
    [[nodiscard]] virtual std::string id() const = 0;

    /*
    {
      "責務": { "train": "学習データで学習し、検証データで各世代を評価する" },
      "引数": {
        "training": "学習に使う例（空不可）",
        "validation": "検証に使う例",
        "config": "学習設定",
        "callbacks": "進捗とチェックポイントの hook"
      },
      "戻り値": { "result": "世代ごとの進捗履歴" },
      "エラー": { "std::invalid_argument": "設定値や例が不正なとき" }
    }
    */
    [[nodiscard]] virtual TrainingResult train(std::span<const TrainingExample> training,
                                               std::span<const TrainingExample> validation,
                                               const TrainingConfig& config,
                                               const TrainerCallbacks& callbacks = {}) = 0;

    /*
    {
      "責務": { "evaluate": "現在の学習状態で、例の正解率を求める" },
      "引数": { "examples": "評価する例" },
      "戻り値": { "metrics": "件数・正解数・正解率" },
      "エラー": { "std::invalid_argument": "入力か正解が空の例があるとき" }
    }
    */
    [[nodiscard]] virtual EvaluationMetrics evaluate(std::span<const TrainingExample> examples) const = 0;
};

/*
{
  "責務": { "serialize_training_config": "学習設定を、再現と記録に使える JSON 文字列にする" },
  "引数": { "config": "変換する学習設定" },
  "戻り値": { "json": "schema と version を含む JSON 文字列" },
  "エラー": { "std::invalid_argument": "epochs または checkpoint_interval_epochs が0のとき" }
}
*/
[[nodiscard]] std::string serialize_training_config(const TrainingConfig& config);

/*
{
  "責務": { "ReferenceTrainer": "入力ごとに最も多い正解を覚える参照用の学習器を提供する" },
  "フィールド": {
    "counts_": "入力ごとに正解の出現回数を数えた表"
  },
  "処理": ["学習データの出現回数を世代ごとに積み上げる", "評価で入力ごとの最頻の正解と比べる", "状態を JSON で保存する"]
}
*/
class ReferenceTrainer final : public Trainer {
  public:
    /*
    {
      "責務": { "id": "参照学習器の識別子を返す" },
      "戻り値": { "id": "kadoka.reference_memorizer.v1" }
    }
    */
    [[nodiscard]] std::string id() const override;

    /*
    {
      "責務": { "train": "出現回数を世代ごとに積み上げ、各世代の評価を記録する" },
      "処理": [
        "設定と例を検証する",
        "出現回数の表を初期化する",
        "世代ごとに学習データを数え、学習と検証の評価を記録する",
        "hook へ進捗を渡し、間隔と最終世代でチェックポイントを渡す"
      ],
      "引数": {
        "training": "学習に使う例（空不可）",
        "validation": "検証に使う例",
        "config": "学習設定",
        "callbacks": "進捗とチェックポイントの hook"
      },
      "戻り値": { "result": "世代ごとの進捗履歴" },
      "副作用": { "counts_": "学習のたびに初期化して数え直す" },
      "エラー": { "std::invalid_argument": "設定値・例・学習データが不正なとき" }
    }
    */
    [[nodiscard]] TrainingResult train(std::span<const TrainingExample> training,
                                       std::span<const TrainingExample> validation, const TrainingConfig& config,
                                       const TrainerCallbacks& callbacks = {}) override;

    /*
    {
      "責務": { "evaluate": "入力ごとの最頻の正解と、例の正解を比べて正解率を求める" },
      "処理": ["例を検証する", "入力ごとに最頻の正解を選ぶ", "一致数から正解率を求める"],
      "引数": { "examples": "評価する例" },
      "戻り値": { "metrics": "件数・正解数・正解率" },
      "エラー": { "std::invalid_argument": "入力か正解が空の例があるとき" }
    }
    */
    [[nodiscard]] EvaluationMetrics evaluate(std::span<const TrainingExample> examples) const override;

    /*
    {
      "責務": { "serialize_checkpoint": "出現回数の表を、チェックポイントの JSON 文字列にする" },
      "戻り値": { "json": "schema と version と model を含む JSON 文字列" }
    }
    */
    [[nodiscard]] std::string serialize_checkpoint() const;

  private:
    std::map<std::string, std::map<std::string, std::size_t>> counts_{};
};

} // namespace kadoka::shogi::training
