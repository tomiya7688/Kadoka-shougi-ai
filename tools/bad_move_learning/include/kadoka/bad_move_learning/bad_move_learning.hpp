#pragma once

/* {
  "責務": "[学習型 BadMoveEvaluator の教師レコード、欠損を負例にしない損失、ゲーム単位の分割、評価指標、FN/FP の収集、checkpoint metadata、学習済み予測器を差し替えるアダプタを提供する]",
  "依存": "[kadoka_shogi_bad_move_evaluator（I/F）、kadoka_dataset_splitter（分割）、kadoka_mistake_collector（不一致収集）]"
} */

#include "kadoka/bad_move/bad_move_evaluator.hpp"
#include "kadoka/dataset/dataset_splitter.hpp"
#include "kadoka/mining/mistake_collector.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::bad_move_learning {

/* {
  "責務": "[HeadKind: 学習するヘッドの種類を表す。値は HeadValues・HeadMask の添字に使う]",
  "フィールド": "[badness: 悪手らしさ（必須）] [risk: 相手の応手で咎められる危険（任意）] [collapse: 数手先の崩壊（任意）]"
} */
enum class HeadKind : std::uint8_t { badness = 0, risk = 1, collapse = 2 };

/* {
  "責務": "[HeadValues: 3つのヘッドの値を保持する。値は [0, 1] の有限値]",
  "フィールド": "[badness: 悪手らしさ] [risk: 咎められる危険] [collapse: 崩壊の深刻度]（観測されていないヘッドの値は損失に使わない）"
} */
struct HeadValues {
    double badness = 0.0;
    double risk = 0.0;
    double collapse = 0.0;
};

/* {
  "責務": "[HeadMask: どのヘッドが後続評価で観測されたかを表す。未観測のヘッドは負例にせず損失から除外する]",
  "フィールド": "[badness: 観測済みか（必須ヘッドのため true でなければならない）] [risk: 観測済みか] [collapse: 観測済みか]"
} */
struct HeadMask {
    bool badness = true;
    bool risk = false;
    bool collapse = false;
};

/* {
  "責務": "[TeacherRecord: 1手ごとの教師レコード。後続の再評価・咎められ方から作ったラベルと、どのヘッドが観測されたかを保持する]",
  "フィールド": "[game_id: 対局の識別子（分割単位。# を含まない）] [ply: 手数] [move: 着手の識別子（# を含まない）] [source: 生成元（league / selfplay / external など）] [version: 教師生成パイプラインの版] [horizon: 後続評価までの手数（1以上）] [observed_mask: 観測されたヘッド] [target: 観測済みヘッドの教師値（[0, 1]）] [confidence: 後続評価の信頼度（[0, 1]）]",
  "補足": "[同じ局面の同じ着手は1件だけにする（game_id・ply・move の組が一意キー）]"
} */
struct TeacherRecord {
    std::string game_id;
    std::uint64_t ply = 0;
    std::string move;
    std::string source;
    std::string version;
    std::uint32_t horizon = 1;
    HeadMask observed_mask{};
    HeadValues target{};
    double confidence = 0.0;
};

/* {
  "責務": "[PredictedSample: 教師レコードと、その局面の学習型評価器の予測の組を表す]",
  "フィールド": "[teacher: 教師レコード] [prediction: 予測のヘッド値] [predicted_confidence: 予測の信頼度（[0, 1]）]"
} */
struct PredictedSample {
    TeacherRecord teacher;
    HeadValues prediction{};
    double predicted_confidence = 0.0;
};

/* {
  "責務": "[HeadLoss: 1ヘッドの損失と、その損失に使った観測件数を表す]",
  "フィールド": "[mean_squared_error: 観測済みの件数の平均二乗誤差（観測が0件なら nullopt）] [observed_count: 損失に使った件数]"
} */
struct HeadLoss {
    std::optional<double> mean_squared_error{};
    std::size_t observed_count = 0;
};

/* {
  "責務": "[MaskedLossReport: 各ヘッドの欠損を除いた損失の報告を、HeadKind の添字で保持する]",
  "フィールド": "[heads: HeadKind の添字順に並んだ各ヘッドの損失]"
} */
struct MaskedLossReport {
    std::array<HeadLoss, 3> heads{};
};

/* {
  "責務": "[validate_teacher_record: 教師レコードが学習に使える値か検査する]",
  "処理": "[1: game_id・move・source・version が空でなく # を含まないか確かめる] [2: horizon が1以上か確かめる] [3: badness が観測済みか確かめる] [4: 観測済みヘッドの値と confidence が有限かつ [0, 1] か確かめる]",
  "引数": "[record: 検査する教師レコード]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[契約違反があれば std::invalid_argument]"
} */
void validate_teacher_record(const TeacherRecord& record);

/* {
  "責務": "[teacher_record_key: 教師レコードの一意キー（game_id#ply#move）を作る]",
  "処理": "[1: game_id・ply・move を # で連結する]",
  "引数": "[record: キーを作る教師レコード]",
  "戻り値": "[key: 一意キー]",
  "副作用": "[なし]",
  "エラー": "[なし（検査は validate_teacher_record が担当する）]"
} */
std::string teacher_record_key(const TeacherRecord& record);

/* {
  "責務": "[masked_head_loss: 観測済みのヘッドだけで平均二乗誤差を求める。未観測を負例（0）として数えない]",
  "処理": "[1: 各教師レコードを検査し、予測値が有限かつ [0, 1] か確かめる] [2: ヘッドごとに観測済みの組だけ二乗誤差を加える] [3: 件数で割って平均を求める。観測が0件なら nullopt]",
  "引数": "[samples: 教師と予測の組の列]",
  "戻り値": "[report: ヘッドごとの損失と件数]",
  "副作用": "[なし]",
  "エラー": "[教師レコードや予測値が契約違反なら std::invalid_argument]"
} */
MaskedLossReport masked_head_loss(std::span<const PredictedSample> samples);

/* {
  "責務": "[assign_game_splits: 教師レコードを対局単位で学習・検証・テストへ再現可能に分割する（同じ対局の手は同じ分割に入る）]",
  "処理": "[1: 各教師レコードを検査する] [2: 一意キーと game_id を分割レコードにする] [3: kadoka::dataset::split_by_game で分割する]",
  "引数": "[records: 分割する教師レコード] [seed: 抽選の乱数初期値] [ratios: 分割比率]",
  "戻り値": "[result: record_id（一意キー）ごとの割り当てと件数]",
  "副作用": "[なし]",
  "エラー": "[レコードが契約違反、キーが重複、または比率が不正なら std::invalid_argument]"
} */
dataset::SplitResult assign_game_splits(std::span<const TeacherRecord> records, std::uint64_t seed,
                                        const dataset::SplitRatios& ratios);

/* {
  "責務": "[LearningMetricsConfig: 評価指標の判定に使う閾値とビン数を保持する]",
  "フィールド": "[unsafe_threshold: これ以上の badness を危険とみなす値（[0, 1]）] [danger_threshold: 後続評価で危険・崩壊とみなす値（[0, 1]）] [high_confidence: 後続評価を高信頼とみなす confidence の下限（[0, 1]）] [calibration_bins: 校正のビン数（1以上）]",
  "補足": "[既定値は提案値。実測後に調整する（#198）]"
} */
struct LearningMetricsConfig {
    double unsafe_threshold = 0.5;
    double danger_threshold = 0.5;
    double high_confidence = 0.9;
    std::size_t calibration_bins = 10;
};

/* {
  "責務": "[LearningMetrics: 学習型評価器の評価指標。値が求まらない指標は nullopt で表す]",
  "フィールド": "[sample_count: 評価した件数] [badness_ranking_accuracy: 同一局面の手対で、教師の順位を予測が再現した割合（同点は0.5）] [catastrophic_false_negative_rate: 高信頼の後続評価で危険・崩壊なのに安全と予測した割合] [catastrophic_denominator: その割合の分母] [false_positive_rate: 教師上安全なのに危険と予測した割合] [safe_observed_count: その割合の分母] [calibration_ece: 予測信頼度と二値判定の正答率の差の重み付き平均（小さいほど校正が良い）]"
} */
struct LearningMetrics {
    std::size_t sample_count = 0;
    std::optional<double> badness_ranking_accuracy{};
    std::optional<double> catastrophic_false_negative_rate{};
    std::size_t catastrophic_denominator = 0;
    std::optional<double> false_positive_rate{};
    std::size_t safe_observed_count = 0;
    std::optional<double> calibration_ece{};
};

/* {
  "責務": "[evaluate_learning_metrics: 1つの分割（学習・検証・held-out など）の評価指標を決定的に求める]",
  "処理": "[1: 閾値とビン数を検査する] [2: 各サンプルを検査する] [3: 同一局面の手対で順位の一致を数える] [4: 高信頼の後続危険に対する安全予測の割合を求める] [5: 教師上安全に対する危険予測の割合を求める] [6: 予測信頼度のビンごとに正答率との差を重み付き平均する]",
  "引数": "[samples: 評価する教師と予測の組] [config: 判定の閾値とビン数]",
  "戻り値": "[metrics: 評価指標]",
  "副作用": "[なし]",
  "エラー": "[閾値・ビン数・サンプルが契約違反なら std::invalid_argument]"
} */
LearningMetrics evaluate_learning_metrics(std::span<const PredictedSample> samples,
                                          const LearningMetricsConfig& config);

/* {
  "責務": "[collect_hard_samples: 予測と後続評価の不一致を mistake collector に渡し、false negative を高優先度の再学習候補として集める]",
  "処理": "[1: 予測の badness が unsafe_threshold 以上なら危険、未満なら安全とする] [2: 後続評価は badness または collapse が danger_threshold 以上なら危険とする] [3: 後続評価の信頼度に教師の confidence を使い、kadoka::mining::collect_mistakes に渡す]",
  "引数": "[samples: 教師と予測の組] [dataset_id: データセットID] [dataset_revision: データセットの版] [config: 閾値] [thresholds: 収集と優先度の閾値]",
  "戻り値": "[result: 不一致の収集結果]",
  "副作用": "[なし]",
  "エラー": "[サンプルや閾値が契約違反、または出所が重複する場合は std::invalid_argument]"
} */
mining::CollectionResult collect_hard_samples(std::span<const PredictedSample> samples, std::string_view dataset_id,
                                              std::string_view dataset_revision, const LearningMetricsConfig& config,
                                              const mining::MistakeThresholds& thresholds);

/* {
  "責務": "[BadMoveCheckpointMetadata: 学習済み評価器の再現に必要な識別子と件数を保持する。重みそのものは含まない]",
  "フィールド": "[architecture_id: 構造の識別子（交換可能にするための名前）] [teacher_version: 教師生成パイプラインの版] [dataset_recipe_id: 使った Dataset Recipe の識別子] [dataset_revision: データセットの版] [seed: 学習と分割の乱数初期値] [enabled_heads: 学習したヘッド（badness は必須）] [training_record_count: 学習に使った件数（1以上）] [validation_record_count: 検証に使った件数]",
  "補足": "[重みの保存先は学習基盤の checkpoint store が担当する。未実装（依存: 学習基盤の trainer と checkpoint store）]"
} */
struct BadMoveCheckpointMetadata {
    std::string architecture_id;
    std::string teacher_version;
    std::string dataset_recipe_id;
    std::string dataset_revision;
    std::uint64_t seed = 0;
    HeadMask enabled_heads{};
    std::size_t training_record_count = 0;
    std::size_t validation_record_count = 0;
};

/* {
  "責務": "[validate_checkpoint_metadata: checkpoint metadata が再現可能な値か検査する]",
  "処理": "[1: architecture_id・teacher_version・dataset_recipe_id・dataset_revision が空でないか確かめる] [2: badness ヘッドが有効か確かめる] [3: 学習件数が1以上か確かめる]",
  "引数": "[metadata: 検査する metadata]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[契約違反があれば std::invalid_argument]"
} */
void validate_checkpoint_metadata(const BadMoveCheckpointMetadata& metadata);

/* {
  "責務": "[BadMovePredictor: 学習済み評価器の推論を表す関数。局面と合法手の列から合法手ごとの評価を返す]",
  "引数": "[position: 評価の基準となる局面] [legal_moves: 評価対象の合法手]",
  "戻り値": "[evaluation: 合法手と1対1に対応する評価]"
} */
using BadMovePredictor = std::function<bad_move::BadMoveEvaluation(const shogi::Position& position,
                                                                   std::span<const shogi::Move> legal_moves)>;

/* {
  "責務": "[LearnedBadMoveEvaluator: 学習済みの予測器を BadMoveEvaluator の I/F に接続する。予測器を差し替えても呼び出し側は変わらない]",
  "処理": "[1: 予測器の推論結果を契約（件数・順序・値域）で検査する] [2: 検査を通った結果だけを返す]",
  "フィールド": "[metadata_: 学習済み評価器の metadata] [name_: 表示名] [predictor_: 推論関数]",
  "補足": "[推論関数の中身（ニューラルネット等）は学習基盤の実装に依存する。未実装（依存: 学習基盤の trainer）]"
} */
class LearnedBadMoveEvaluator final : public bad_move::BadMoveEvaluator {
  public:
    /* {
      "責務": "[LearnedBadMoveEvaluator: metadata と推論関数を受け取って作る]",
      "処理": "[1: metadata を検査する] [2: 推論関数が空でないか確かめる] [3: 表示名を architecture_id から作る]",
      "引数": "[metadata: 学習済み評価器の metadata] [predictor: 推論関数]",
      "戻り値": "[evaluator: 作った評価器]",
      "副作用": "[なし]",
      "エラー": "[metadata が契約違反、または推論関数が空なら std::invalid_argument]"
    } */
    LearnedBadMoveEvaluator(BadMoveCheckpointMetadata metadata, BadMovePredictor predictor);

    /* {
      "責務": "[name: 評価器の表示名を返す]",
      "戻り値": "[name: learned_bad_move:<architecture_id>]",
      "副作用": "[なし]",
      "エラー": "[なし]"
    } */
    [[nodiscard]] std::string_view name() const noexcept override;

    /* {
      "責務": "[evaluate: 推論関数を呼び、結果が契約を満たすことを確かめてから返す]",
      "処理": "[1: 推論関数で合法手ごとの評価を求める] [2: validate_evaluation で件数・順序・値域を検査する] [3: 検査を通った結果を返す]",
      "引数": "[position: 評価の基準となる局面（変更しない）] [legal_moves: 評価対象の合法手]",
      "戻り値": "[evaluation: 合法手ごとの評価]",
      "副作用": "[推論関数の副作用に従う]",
      "エラー": "[推論結果が契約違反なら std::invalid_argument]"
    } */
    [[nodiscard]] bad_move::BadMoveEvaluation evaluate(const shogi::Position& position,
                                                       std::span<const shogi::Move> legal_moves) const override;

    /* {
      "責務": "[metadata: 学習済み評価器の metadata を返す]",
      "戻り値": "[metadata: 保持している metadata への参照]",
      "副作用": "[なし]",
      "エラー": "[なし]"
    } */
    [[nodiscard]] const BadMoveCheckpointMetadata& metadata() const noexcept;

  private:
    BadMoveCheckpointMetadata metadata_;
    std::string name_;
    BadMovePredictor predictor_;
};

} /* namespace kadoka::bad_move_learning */
