#pragma once

// {
//   責務: [学習型 BadMoveEvaluator の特徴量・教師target生成・学習・評価指標・checkpoint を提供する],
//   依存: [kadoka_shogi_bad_move_evaluator] [kadoka_shogi_bad_move_teacher] [kadoka_blame]
//         [kadoka_shogi_relabeler] [kadoka_shogi_checkpoint_store]
// }

#include "kadoka/bad_move/bad_move_evaluator.hpp"
#include "kadoka/blame/blame_assignment.hpp"
#include "kadoka/position.hpp"
#include "kadoka/relabel/relabeler.hpp"
#include "kadoka/training/bad_move_teacher.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::bad_move {

inline constexpr std::size_t kFeatureCount = 12;
inline constexpr std::size_t kHeadCount = 3;
inline constexpr std::size_t kReliabilityBins = 5;
inline constexpr std::string_view kArchitectureId = "katai_linear_logistic_v1";
inline constexpr std::string_view kFeatureSchemaId = "katai_move_features_v1";

using FeatureVector = std::array<double, kFeatureCount>;

// {
//   責務: [Head: 学習する出力 head の番号（配列の添字）],
//   フィールド: [badness: 手そのものの悪さ（必須）] [risk: 咎められる危険（任意）] [collapse: 崩壊の深刻度（任意）]
// }
enum class Head : std::size_t { badness = 0, risk = 1, collapse = 2 };

// {
//   責務: [HeadTarget: 1 つの head の教師値と重みを表す],
//   フィールド: [value: 教師値（[0, 1]）] [weight: 損失の重み（信頼度。(0, 1]）]
// }
struct HeadTarget {
    double value = 0.0;
    double weight = 1.0;
};

// {
//   責務: [TrainingSample: 学習・検証に使う 1 手分の入力と head ごとの教師を表す],
//   フィールド: [sample_id: 「対局ID#手数」] [game_id: 対局の識別子] [generator_id: 手を生成した AI の識別子]
//              [position_sfen: 着手前の局面] [split: 対局単位の分割] [features: 特徴量]
//              [targets: head ごとの教師。欠損は nullopt で損失に含めない（負例にしない）]
// }
struct TrainingSample {
    std::string sample_id;
    std::string game_id;
    std::string generator_id;
    std::string position_sfen;
    kadoka::dataset::SplitName split = kadoka::dataset::SplitName::training;
    FeatureVector features{};
    std::array<std::optional<HeadTarget>, kHeadCount> targets{};
};

// {
//   責務: [make_features: 局面と合法手から決定的な特徴量を作る],
//   処理: [1: 打ち・成り・取り・動かす駒を数値化する] [2: 着手後の即時駒損と王手を調べる]
//         [3: 自玉周辺の味方の駒と相手の利き、相手の取りの数を数える],
//   引数: [position: 着手前の局面] [move: 合法手],
//   戻り値: [features: 各要素が [0, 1] の特徴量],
//   副作用: [なし],
//   エラー: [盤外などの不正な着手は shogi 側の std::invalid_argument]
// }
[[nodiscard]] FeatureVector make_features(const shogi::Position& position, const Move& move);

// {
//   責務: [RelabelObservationConfig: 再評価結果から観測を作る条件を保持する],
//   フィールド: [collapse_drop_cp: この評価急落以上を崩壊とする] [min_evaluators: 観測に必要な評価器の数]
// }
struct RelabelObservationConfig {
    double collapse_drop_cp = 600.0; // 仮の値: #198
    std::size_t min_evaluators = 2;  // 仮の値: #198
};

// {
//   責務: [RelabelObservation: 着手前後の再評価から得た観測を表す],
//   フィールド: [eval_before_cp: 着手前の評価値の平均（指す側の向き）] [eval_after_cp: 着手後の評価値の平均（指す側の向き）]
//              [observed_collapse: 全評価器が一致した崩壊判定。不足・不一致は nullopt]
//              [confidence: 前後とも完了した評価器の割合] [teacher_disagreement: 評価器どうしの判定が割れたか]
// }
struct RelabelObservation {
    double eval_before_cp = 0.0;
    double eval_after_cp = 0.0;
    std::optional<bool> observed_collapse;
    double confidence = 0.0;
    bool teacher_disagreement = false;
};

// {
//   責務: [observe_from_relabel: Multi-engine Relabeling の着手前後の記録を観測へ変換する],
//   処理: [1: 同じ評価器（ID・版・設定）の完了結果を前後で対にする] [2: 着手後の score は相手の手番向きなので符号を反転する]
//         [3: 評価器ごとに急落を判定し、全一致なら観測、割れれば不一致とする],
//   引数: [before: 着手前局面の再評価記録] [after: 着手後局面の再評価記録] [config: 判定条件],
//   戻り値: [observation: 観測。対が無ければ評価値 0・confidence 0 の未観測],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 条件が不正な場合]
// }
[[nodiscard]] RelabelObservation observe_from_relabel(const relabel::RelabelRecord& before,
                                                      const relabel::RelabelRecord& after,
                                                      const RelabelObservationConfig& config);

// {
//   責務: [BadMovePly: 教師target生成の入力となる 1 手分の記録を表す],
//   フィールド: [record: 観測値（悪手教師データ生成の入力）] [position_sfen: 着手前の局面] [move: 指した手]
//              [generator_id: 手を生成した AI の識別子] [observed_risk: 咎められ方の観測（任意。[0, 1]）]
//              [teacher_disagreement: 教師の判定が割れたか（割れた手は学習に使わない）]
// }
struct BadMovePly {
    shogi::training::BadMoveTeacherRecord record;
    std::string position_sfen;
    Move move{};
    std::string generator_id;
    std::optional<double> observed_risk;
    bool teacher_disagreement = false;
};

// {
//   責務: [TeacherPipelineConfig: 教師target生成の設定を保持する],
//   フィールド: [teacher: 候補抽出・分割・不一致収集の設定] [blame: 崩壊の責任配分の設定（ply 単位）]
// }
struct TeacherPipelineConfig {
    shogi::training::BadMoveTeacherConfig teacher{};
    blame::BlameConfig blame{};
};

// {
//   責務: [TeacherDataset: 教師target生成の結果を表す],
//   フィールド: [samples: 入力順の学習サンプル（教師が無い手も含む）] [teacher: 候補・分割・不一致収集の結果]
//              [disagreement_ids: 教師が割れた手の ID] [unlabeled_count: 教師が 1 つも無い手の数（不一致を除く）]
// }
struct TeacherDataset {
    std::vector<TrainingSample> samples;
    shogi::training::BadMoveTeacherSet teacher;
    std::vector<std::string> disagreement_ids;
    std::size_t unlabeled_count = 0;
};

// {
//   責務: [build_teacher_dataset: 対局記録から head ごとの教師targetを作る],
//   処理: [1: build_bad_move_teacher で候補・分割・不一致を作る] [2: 崩壊を観測した手を同じ手番側の直近の手へ責任配分する]
//         [3: 後続評価の観測を規則の候補より優先して badness を決める] [4: risk と collapse は根拠がある時だけ付ける],
//   引数: [plies: 対局の手の一覧] [config: 生成の設定],
//   戻り値: [dataset: 学習サンプルと集計],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 入力・設定が不正な場合]
// }
[[nodiscard]] TeacherDataset build_teacher_dataset(std::span<const BadMovePly> plies,
                                                   const TeacherPipelineConfig& config);

// {
//   責務: [TrainConfig: 学習と hard mining の設定を保持する],
//   フィールド: [epochs: 1 回の学習の反復数] [learning_rate: 全件勾配降下の学習率] [l2: 重み減衰]
//              [unsafe_threshold: 危険とみなす badness] [mining_rounds: hard mining の追加回数]
//              [false_negative_boost: 見逃しの重みの倍率] [false_positive_boost: 過剰検出の重みの倍率]
//              [max_boost: 倍率の累積の上限],
//   補足: [倍率と反復数は合成データの比較で選んだ仮の値（#198）。Auto Tuning の対象]
// }
struct TrainConfig {
    std::size_t epochs = 300;           // 仮の値: #198
    double learning_rate = 1.0;         // 仮の値: #198
    double l2 = 1e-4;                   // 仮の値: #198
    double unsafe_threshold = 0.5;      // 仮の値: #198
    std::size_t mining_rounds = 2;      // 仮の値: #198
    double false_negative_boost = 8.0;  // 仮の値: #198
    double false_positive_boost = 1.25; // 仮の値: #198
    double max_boost = 8.0;             // 仮の値: #198
};

// {
//   責務: [BadMoveModel: 学習済みの重みと再現に必要な metadata を保持する],
//   フィールド: [architecture_id: 構造の識別子（交換の単位）] [feature_schema_id: 特徴量の版]
//              [weights: head ごとの重み（末尾はバイアス）] [trained: head が学習されたか]
//              [reliability: badness の予測区間ごとの検証正解率（confidence の元）]
//              [dataset_version: 学習データの版] [config_hash: 学習設定の文字列表現] [epochs_run: 実行した反復数]
// }
struct BadMoveModel {
    std::string architecture_id{kArchitectureId};
    std::string feature_schema_id{kFeatureSchemaId};
    std::array<std::array<double, kFeatureCount + 1>, kHeadCount> weights{};
    std::array<bool, kHeadCount> trained{};
    std::array<double, kReliabilityBins> reliability{};
    std::string dataset_version;
    std::string config_hash;
    std::uint64_t epochs_run = 0;
};

// {
//   責務: [BadMoveMetrics: badness head の評価指標を表す（対象が無い指標は nullopt）],
//   フィールド: [count: 教師がある件数] [ranking_accuracy: 悪手が良手より高い badness になる組の割合]
//              [catastrophic_false_negative_rate: 重大悪手（教師 0.75 以上）を安全と判定した割合]
//              [false_positive_rate: 安全な手を危険と判定した割合] [expected_calibration_error: 区間ごとの予測と実際の差の加重平均]
// }
struct BadMoveMetrics {
    std::size_t count = 0;
    std::optional<double> ranking_accuracy;
    std::optional<double> catastrophic_false_negative_rate;
    std::optional<double> false_positive_rate;
    std::optional<double> expected_calibration_error;
};

// {
//   責務: [TrainResult: 学習の結果を表す],
//   フィールド: [model: 学習済みモデル] [validation: 検証分割の指標] [mined_false_negatives: 重みを上げた見逃しの延べ件数]
//              [mined_false_positives: 重みを上げた過剰検出の延べ件数]
// }
struct TrainResult {
    BadMoveModel model;
    BadMoveMetrics validation;
    std::size_t mined_false_negatives = 0;
    std::size_t mined_false_positives = 0;
};

// {
//   責務: [predict: 1 つの head の予測値を返す],
//   引数: [model: モデル] [features: 特徴量] [head: 対象の head],
//   戻り値: [probability: [0, 1] の予測値],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] double predict(const BadMoveModel& model, const FeatureVector& features, Head head) noexcept;

// {
//   責務: [train_bad_move_model: 学習分割だけで head ごとの損失を mask して学習し、hard mining する],
//   処理: [1: sample_id 順に並べて乱数を使わず全件勾配降下する] [2: 見逃しと過剰検出の重みを上げて追加学習する]
//         [3: 検証分割で confidence の元になる区間正解率と指標を求める],
//   引数: [samples: 全分割の学習サンプル] [config: 学習設定] [dataset_version: データの版],
//   戻り値: [result: モデルと検証指標],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 設定・教師が不正、または学習分割に badness の教師が無い場合]
// }
[[nodiscard]] TrainResult train_bad_move_model(std::span<const TrainingSample> samples, const TrainConfig& config,
                                               const std::string& dataset_version);

// {
//   責務: [compute_metrics: サンプル群の badness 指標を計算する],
//   引数: [model: モデル] [samples: 評価対象] [unsafe_threshold: 危険とみなす値],
//   戻り値: [metrics: 指標],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] BadMoveMetrics compute_metrics(const BadMoveModel& model, std::span<const TrainingSample> samples,
                                             double unsafe_threshold);

// {
//   責務: [held_out_generator: 指定した生成元のサンプルだけを取り出す（学習から外した生成元の評価用）],
//   引数: [samples: 対象] [generator_id: 生成元],
//   戻り値: [selected: 一致するサンプル],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] std::vector<TrainingSample> held_out_generator(std::span<const TrainingSample> samples,
                                                             std::string_view generator_id);

// {
//   責務: [unseen_positions: 学習分割に無い局面の、学習分割でないサンプルを取り出す],
//   引数: [samples: 全サンプル],
//   戻り値: [selected: 未学習局面の評価用サンプル],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] std::vector<TrainingSample> unseen_positions(std::span<const TrainingSample> samples);

// {
//   責務: [collect_model_mistakes: 学習モデルの安全判定と教師の不一致を mistake collector へ渡して集める],
//   処理: [1: badness の教師があるサンプルを判定に変換する] [2: collect_mistakes で収集する],
//   引数: [model: モデル] [samples: 対象] [unsafe_threshold: 危険とみなす値] [thresholds: 収集の閾値]
//         [dataset_id: 出所のデータセットID] [dataset_revision: 出所の版],
//   戻り値: [result: 収集結果],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 収集の入力が不正な場合]
// }
[[nodiscard]] mining::CollectionResult
collect_model_mistakes(const BadMoveModel& model, std::span<const TrainingSample> samples, double unsafe_threshold,
                       const mining::MistakeThresholds& thresholds, const std::string& dataset_id,
                       const std::string& dataset_revision);

// {
//   責務: [save_model: モデルと metadata を checkpoint store の形式で保存する],
//   引数: [path: 保存先（上書き不可）] [model: モデル],
//   戻り値: [],
//   副作用: [ファイルを作る],
//   エラー: [checkpoint store の例外]
// }
void save_model(const std::filesystem::path& path, const BadMoveModel& model);

// {
//   責務: [load_model: checkpoint からモデルを復元し、構造と特徴量の版を検査する],
//   引数: [path: 読み込み元],
//   戻り値: [model: 復元したモデル],
//   副作用: [ファイルを読む],
//   エラー: [std::runtime_error: 形式・構造ID・特徴量の版・数値が不正な場合]
// }
[[nodiscard]] BadMoveModel load_model(const std::filesystem::path& path);

// {
//   責務: [LearnedBadMoveEvaluator: 学習済みモデルで #15 の BadMoveEvaluator を実装する決定的な評価器],
//   処理: [1: 合法手ごとに特徴量を作る] [2: badness と学習済みの risk・collapse を予測する] [3: 区間正解率を confidence にする],
//   フィールド: [model_: 使用するモデル]
// }
class LearnedBadMoveEvaluator final : public BadMoveEvaluator {
  public:
    // {
    //   責務: [LearnedBadMoveEvaluator: モデルを検査して保持する],
    //   引数: [model: 学習済みモデル],
    //   戻り値: [evaluator: 評価器],
    //   副作用: [なし],
    //   エラー: [std::invalid_argument: 構造ID・特徴量の版が未対応、badness 未学習、または数値が不正な場合]
    // }
    explicit LearnedBadMoveEvaluator(BadMoveModel model);

    // {
    //   責務: [name: 評価器の名前（構造ID）を返す],
    //   戻り値: [name: 構造ID],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::string_view name() const noexcept override;

    // {
    //   責務: [evaluate: 合法手ごとの悪手評価を入力順に返す],
    //   引数: [position: 基準の局面] [legal_moves: 合法手],
    //   戻り値: [evaluation: 評価の列],
    //   副作用: [なし],
    //   エラー: [不正な着手は std::invalid_argument]
    // }
    [[nodiscard]] BadMoveEvaluation evaluate(const shogi::Position& position,
                                             std::span<const Move> legal_moves) const override;

  private:
    BadMoveModel model_;
};

} // namespace kadoka::bad_move
