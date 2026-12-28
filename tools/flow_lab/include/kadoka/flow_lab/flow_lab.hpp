#pragma once

// {
//   責務: [流砂の番人（#372）の ON/OFF/shuffled/inverted ablation・Pure / Reference・ベンチマーク・Flow Meter 用データを提供する],
//   依存: [kadoka_shogi_specialty（flow_decision）]
// }

#include "kadoka/specialty/flow_decision.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::flow_lab {

// {
//   責務: [FlowVariant: ablation の条件],
//   フィールド: [Off: 流れと迷信を使わない] [On: 実際の履歴] [Shuffled: 手の順を混ぜた偽の流れ] [Inverted: 向きを反転]
// }
enum class FlowVariant { Off, On, Shuffled, Inverted };

// {
//   責務: [variant_name: 条件の識別名を返す],
//   引数: [variant: 条件],
//   戻り値: [name: flow_off・flow_on・flow_shuffled・flow_inverted]
// }
[[nodiscard]] const char* variant_name(FlowVariant variant) noexcept;

// {
//   責務: [shuffled_records: seed で手の順を混ぜた記録を返す（mt19937_64 と Fisher-Yates で処理系に依存しない）],
//   引数: [records: 記録] [seed: 乱数の種],
//   戻り値: [shuffled: 同じ要素の並べ替え]
// }
[[nodiscard]] std::vector<specialty::PlyRecord> shuffled_records(std::vector<specialty::PlyRecord> records,
                                                                 std::uint64_t seed);

// {
//   責務: [decide_variant: 同じ候補を条件ごとに選び直す],
//   処理: [1: Off は lambda と mu を0にする] [2: Shuffled は並べ替えた記録を使う] [3: Inverted は先後の視点を入れ替えた流れを使う],
//   引数: [variant: 条件] [candidates: 候補] [records: 実際の記録] [mover: 手番] [params: 設定] [seed: 乱数の種],
//   戻り値: [decision: 選択の結果]
// }
[[nodiscard]] specialty::FlowDecision decide_variant(FlowVariant variant,
                                                     const std::vector<specialty::FlowCandidate>& candidates,
                                                     const std::vector<specialty::PlyRecord>& records,
                                                     shogi::Color mover, const specialty::FlowParams& params,
                                                     std::uint64_t seed);

// {
//   責務: [BenchmarkCase: 固定した評価局面1件（実現値は推論に渡さず集計だけに使う）],
//   フィールド: [records: 履歴] [mover: 手番] [candidates: 候補] [realized: 候補ごとの実現値（手番視点）]
// }
struct BenchmarkCase {
    std::vector<specialty::PlyRecord> records{};
    shogi::Color mover{shogi::Color::Black};
    std::vector<specialty::FlowCandidate> candidates{};
    std::vector<double> realized{};
};

// {
//   責務: [VariantMetrics: 条件ごとの集計],
//   フィールド: [name: 条件名] [case_count: 件数] [mean_realized_value: 実現値の平均] [off_divergence_rate: Off と違う手の割合]
//               [continuation_count・continuation_success_rate: 流れ維持の件数と成功率] [reset_count・reset_success_rate: 流れ切断の件数と成功率]
//               [superstition_cost: 迷信を外した時の実現値の平均から迷信ありを引いた値]
// }
struct VariantMetrics {
    std::string name{};
    std::size_t case_count{0};
    double mean_realized_value{0.0};
    double off_divergence_rate{0.0};
    std::size_t continuation_count{0};
    double continuation_success_rate{0.0};
    std::size_t reset_count{0};
    double reset_success_rate{0.0};
    double superstition_cost{0.0};
};

// {
//   責務: [run_ablation: 4条件を同じ局面集合で集計する],
//   引数: [cases: 局面集合] [params: 設定] [success_threshold: 成功とする実現値] [seed: 乱数の種],
//   戻り値: [metrics: Off・On・Shuffled・Inverted の順],
//   エラー: [候補と実現値の数が違う、または候補が空なら invalid_argument]
// }
[[nodiscard]] std::array<VariantMetrics, 4> run_ablation(const std::vector<BenchmarkCase>& cases,
                                                         const specialty::FlowParams& params, double success_threshold,
                                                         std::uint64_t seed);

// {
//   責務: [history_divergence_rate: 同じ候補で履歴だけが違う組の、着手が分かれた割合を求める],
//   引数: [pairs: 局面の組] [params: 設定],
//   戻り値: [rate: 分かれた割合（組がなければ0）]
// }
[[nodiscard]] double history_divergence_rate(const std::vector<std::pair<BenchmarkCase, BenchmarkCase>>& pairs,
                                             const specialty::FlowParams& params);

// {
//   責務: [GameTrace: 1局の一方の側の評価の推移と結果],
//   フィールド: [values: 評価の列] [result: 勝ち1・引分0・負け-1] [moves: 指し手列の文字列（多様性に使う）]
// }
struct GameTrace {
    std::vector<double> values{};
    int result{0};
    std::string moves{};
};

// {
//   責務: [GameMetrics: 対局単位の集計],
//   フィールド: [comeback_rate: 劣勢を経た対局の勝率] [lead_conversion_rate: 優勢を経た対局の勝率] [collapse_rate: 優勢を経た対局の負け率]
//               [trajectory_diversity: 異なる指し手列の割合]
// }
struct GameMetrics {
    double comeback_rate{0.0};
    double lead_conversion_rate{0.0};
    double collapse_rate{0.0};
    double trajectory_diversity{0.0};
};

// {
//   責務: [game_metrics: 対局の推移から集計する（該当なしは0）],
//   引数: [games: 対局] [advantage: 優勢・劣勢とする評価の絶対値],
//   戻り値: [metrics: 集計]
// }
[[nodiscard]] GameMetrics game_metrics(const std::vector<GameTrace>& games, double advantage);

// {
//   責務: [TurningPrediction: 転換点の検出の適合率と再現率],
//   フィールド: [precision: 適合率] [recall: 再現率]
// }
struct TurningPrediction {
    double precision{0.0};
    double recall{0.0};
};

// {
//   責務: [turning_prediction: 検出した手数を正解の手数と1対1で突き合わせる],
//   引数: [detected: 検出した手数] [truth: 正解の手数] [tolerance: 許す手数の差],
//   戻り値: [prediction: 該当なしの率は0]
// }
[[nodiscard]] TurningPrediction turning_prediction(const std::vector<std::uint32_t>& detected,
                                                   const std::vector<std::uint32_t>& truth, std::uint32_t tolerance);

// {
//   責務: [pure_flow_meter_v1: 符号つきの寄与の列から流れを作る単独の参照実装],
//   引数: [signed_contributions: 先手視点の寄与] [alpha: 減衰],
//   戻り値: [value: [-1,1]]
// }
[[nodiscard]] double pure_flow_meter_v1(const std::vector<double>& signed_contributions, double alpha);

// {
//   責務: [pure_flow_continuation_v1: 追い風の適合度の単独の参照実装],
//   引数: [magnitude: 流れの強さ] [check: 王手] [capture: 駒取り] [promote: 成り],
//   戻り値: [fit: [-1,1]]
// }
[[nodiscard]] double pure_flow_continuation_v1(double magnitude, bool check, bool capture, bool promote);

// {
//   責務: [pure_flow_reset_v1: 向かい風の適合度の単独の参照実装],
//   引数: [magnitude: 流れの強さ] [check: 王手] [capture: 駒取り] [promote: 成り],
//   戻り値: [fit: [-1,1]]
// }
[[nodiscard]] double pure_flow_reset_v1(double magnitude, bool check, bool capture, bool promote);

// {
//   責務: [pure_momentum_policy_v1: 点数の列から最大の添字を選ぶ単独の参照実装],
//   引数: [board_values: 評価] [fits: 適合度] [lambda: 重み],
//   戻り値: [index: 選んだ添字（同点は先）],
//   エラー: [空、または長さが違えば invalid_argument]
// }
[[nodiscard]] std::size_t pure_momentum_policy_v1(const std::vector<double>& board_values,
                                                  const std::vector<double>& fits, double lambda);

// {
//   責務: [pure_turning_point_detector_v1: 値の列から反転と急変の手数を返す単独の参照実装],
//   引数: [values: 流れの値] [band: 無風の幅] [surge: 急変の量],
//   戻り値: [plies: 0始まりの手数]
// }
[[nodiscard]] std::vector<std::uint32_t> pure_turning_point_detector_v1(const std::vector<double>& values, double band,
                                                                        double surge);

// {
//   責務: [pure_superstition_bias_v1: 信念の成否から点数を作る単独の参照実装],
//   引数: [beliefs: 4つの信念の成否],
//   戻り値: [score: 成立の割合]
// }
[[nodiscard]] double pure_superstition_bias_v1(const std::array<bool, 4>& beliefs);

// {
//   責務: [pure_manifest_names: #317 の Registry に登録する参照実装の機械名を返す（登録自体は #317）],
//   戻り値: [names: 6件]
// }
[[nodiscard]] std::array<const char*, 6> pure_manifest_names() noexcept;

// {
//   責務: [flow_meter_json: #323 の Flow Meter が描くデータ（推移・転換点・現在の状態・候補の内訳・判断）を1行の JSON にする],
//   引数: [records: 記録] [candidates: 候補] [decision: 選択の結果] [params: 設定],
//   戻り値: [json: schema_version 1 の1行]
// }
[[nodiscard]] std::string flow_meter_json(const std::vector<specialty::PlyRecord>& records,
                                          const std::vector<specialty::FlowCandidate>& candidates,
                                          const specialty::FlowDecision& decision, const specialty::FlowParams& params);

} // namespace kadoka::flow_lab
