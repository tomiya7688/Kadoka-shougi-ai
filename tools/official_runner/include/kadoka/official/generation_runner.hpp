#pragma once

#include "kadoka/best/champion_gate.hpp"
#include "kadoka/best/manifest.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace kadoka::official {

/*
{
  "責務": {
    "GenerationStage": "1世代の自動更新で次に実行する段階を表す（selfplay→train→candidate→evaluate→gate→promote→finished）"
  }
}
*/
enum class GenerationStage {
    selfplay,
    train,
    candidate,
    evaluate,
    gate,
    promote,
    finished,
};

/*
{
  "責務": {
    "GenerationStatus": "1世代の実行状態を表す（実行中・失敗・完了）"
  }
}
*/
enum class GenerationStatus {
    running,
    failed,
    completed,
};

/*
{
  "責務": {
    "GenerationOutcome": "昇格ゲートの結果を表す（未判定・昇格・据え置き・追加対局）"
  }
}
*/
enum class GenerationOutcome {
    none,
    promoted,
    kept_champion,
    needs_more_games,
};

/*
{
  "責務": {
    "GenerationContext": "各段階のフックへ渡す1世代の文脈を保持する"
  },
  "フィールド": {
    "generation": "世代番号（1始まり） / champion: 世代開始時点の公式モデル / previous_champion: 直前の公式モデル（初回は空の参照）"
  }
}
*/
struct GenerationContext {
    std::uint64_t generation = 1;
    best::ArtifactReference champion;
    best::ArtifactReference previous_champion;
};

/*
{
  "責務": {
    "EvaluationPair": "評価段階の結果として、公式と候補の評価集計を1組で保持する"
  },
  "フィールド": {
    "champion・candidate": "公式モデルと候補モデルの評価集計"
  }
}
*/
struct EvaluationPair {
    best::EvaluationSummary champion;
    best::EvaluationSummary candidate;
};

/*
{
  "責務": {
    "RunnerHooks": "1世代の各段階を実行する外部処理（学習・対局など）を注入する"
  },
  "フィールド": {
    "selfplay": "対局生成を行い、データセットの参照文字列を返す / train: データセット参照から学習しチェックポイント識別子を返す / evaluate: 候補を公式と対局させ評価集計を返す"
  },
  "補足": "各アルゴリズム内部はこの境界の外にあり、本Runnerは呼び出し順と状態管理だけを担当します。"
}
*/
struct RunnerHooks {
    std::function<std::string(const GenerationContext&)> selfplay;
    std::function<std::string(const GenerationContext&, const std::string& dataset_ref)> train;
    std::function<EvaluationPair(const GenerationContext&, const best::ArtifactReference& candidate)> evaluate;
};

/*
{
  "責務": {
    "RunnerConfig": "1世代の実行に必要な保存先・昇格条件・初期公式モデルを保持する"
  },
  "フィールド": {
    "state_path": "再開用の状態JSONの保存先 / decision_path: 昇格ゲートの決定JSONの保存先 / generation: 実行する世代番号 / initial_champion: 状態が無い時の公式モデル / initial_previous_champion: 状態が無い時の直前の公式モデル（無ければ空の参照） / thresholds・policy: 昇格ゲートの条件"
  }
}
*/
struct RunnerConfig {
    std::filesystem::path state_path;
    std::filesystem::path decision_path;
    std::uint64_t generation = 1;
    best::ArtifactReference initial_champion;
    best::ArtifactReference initial_previous_champion;
    best::GateThresholds thresholds;
    best::GatePolicy policy;
};

/*
{
  "責務": {
    "GenerationState": "1世代の進行状況と途中結果を保持し、再開に使う"
  },
  "フィールド": {
    "generation・status・next_stage・outcome": "世代番号、実行状態、次に実行する段階、昇格結果 / champion: 現在の公式モデル / previous_champion: 直前の公式モデル（昇格のたびに champion から移す） / dataset_ref・checkpoint_id・candidate: 各段階の出力 / champion_evaluation・candidate_evaluation: 評価段階の出力 / failure_count・error_stage・error_message: 失敗の記録"
  }
}
*/
struct GenerationState {
    std::uint64_t generation = 1;
    GenerationStatus status = GenerationStatus::running;
    GenerationStage next_stage = GenerationStage::selfplay;
    GenerationOutcome outcome = GenerationOutcome::none;
    best::ArtifactReference champion;
    best::ArtifactReference previous_champion;
    std::string dataset_ref;
    std::string checkpoint_id;
    std::optional<best::ArtifactReference> candidate;
    std::optional<best::EvaluationSummary> champion_evaluation;
    std::optional<best::EvaluationSummary> candidate_evaluation;
    std::uint64_t failure_count = 0;
    std::string error_stage;
    std::string error_message;
};

/*
{
  "責務": {
    "serialize_generation_state": "1世代の状態を kadoka.official_generation_state v1 のJSON文字列へ変換する"
  },
  "引数": {
    "state": "保存する状態"
  },
  "戻り値": {
    "json": "キー順を固定したJSON文字列"
  },
  "エラー": {
    "std::invalid_argument": "非有限の数値（評価の rating や指標）を含む場合"
  }
}
*/
[[nodiscard]] std::string serialize_generation_state(const GenerationState& state);

/*
{
  "責務": {
    "deserialize_generation_state": "JSON文字列から状態を復元し、形式・版・列挙値・段階と状態の整合を検証する"
  },
  "引数": {
    "json": "状態JSON"
  },
  "戻り値": {
    "state": "復元した状態"
  },
  "エラー": {
    "std::runtime_error": "JSONの構文違反、形式や版の不一致、未知の列挙値、必須項目の欠落や型違い、段階と状態の不整合"
  }
}
*/
[[nodiscard]] GenerationState deserialize_generation_state(std::string_view json);

/*
{
  "責務": {
    "OneGenerationRunner": "公式モデル1世代の selfplay→train→candidate→evaluate→gate→promote を順に実行し、各段階の後で状態を保存する。失敗時は状態に失敗段階を残し、次回は失敗した段階から再開する"
  },
  "フィールド": {
    "config_": "保存先・世代・昇格条件 / hooks_: 外部処理の注入先"
  }
}
*/
class OneGenerationRunner {
  public:
    /*
    {
      "責務": {
        "OneGenerationRunner": "設定とフックを保持し、引数を検査する"
      },
      "引数": {
        "config": "実行設定", "hooks": "外部処理の注入"
      },
      "エラー": {
        "std::invalid_argument": "state_path・decision_path が空、世代が0、またはフックが未設定の場合"
      }
    }
    */
    OneGenerationRunner(RunnerConfig config, RunnerHooks hooks);

    /*
    {
      "責務": {
        "run": "状態があれば読み込んで再開し、無ければ新しい世代を始めて、完了または失敗まで段階を実行する"
      },
      "処理": [
        "状態が完了済みなら、フックを呼ばずに保存済みの結果を返す",
        "段階の実行に失敗したら、失敗段階と理由を状態に保存して返す（例外は送出しない）",
        "gate で昇格条件が promote と判定された時だけ、promote で公式モデルを候補へ差し替える"
      ],
      "戻り値": {
        "state": "最終の状態（status・outcome で結果を判断する）"
      },
      "副作用": [
        "state_path に状態を原子的に保存する（一時ファイルへ書いてから置き換える）",
        "gate 段階で decision_path に決定JSONを保存する"
      ],
      "エラー": {
        "std::runtime_error": "保存済みの状態ファイルが壊れている場合（黙って作り直さない）",
        "std::invalid_argument": "保存済みの状態の世代が設定と一致しない場合"
      }
    }
    */
    [[nodiscard]] GenerationState run();

  private:
    /*
    {
      "責務": {
        "execute_stage": "次に実行する段階を1つ実行し、結果を状態へ書き込む"
      },
      "引数": {
        "state": "更新対象の状態"
      },
      "エラー": {
        "std::runtime_error": "フックの出力が空、または評価段階の出力が欠けている場合",
        "std::invalid_argument": "gate 段階で昇格ゲートが入力を拒否した場合（問題の説明を含む）"
      }
    }
    */
    void execute_stage(GenerationState& state);

    RunnerConfig config_;
    RunnerHooks hooks_;
};

} // namespace kadoka::official
