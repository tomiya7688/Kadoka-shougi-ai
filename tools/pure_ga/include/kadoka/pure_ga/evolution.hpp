#pragma once

// {
//   責務: [純粋GAの世代運用（適応度の集約・昇格判定・系譜指標・HallOfFathers・チェックポイント・系譜の書き出し）を提供する],
//   依存: [kadoka/pure_ga/ga.hpp と標準ライブラリのみ。対局は match.hpp が担う]
// }

#include "kadoka/pure_ga/ga.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::pure_ga {

// {
//   責務: [reference_preset_names: Pure/Reference の GA 演算子 preset 名を返す],
//   戻り値: [names: preset 名の列]
// }
std::vector<std::string> reference_preset_names();

// {
//   責務: [reference_preset: preset 名から固定の GA 設定を作る],
//   処理: [1: 既定設定を作る 2: preset が指す演算子だけを差し替える],
//   引数: [name: reference_preset_names の1つ],
//   戻り値: [config: GA の設定],
//   エラー: [std::invalid_argument: 未知の名前]
// }
GaConfig reference_preset(std::string_view name);

// {
//   責務: [MatchTally: 1個体と1相手の対局結果の合計を表す],
//   フィールド: [opponent_id: 相手 | opponent_rating: 相手の固定 rating | wins/draws/losses: 勝敗数
//     | illegal_outputs: 個体側の不正手 | crashes: 個体側の例外 | nodes: 個体側の探索ノード数]
// }
struct MatchTally {
    std::string opponent_id;
    double opponent_rating = 1500.0; // 仮の値 #393
    std::uint32_t wins = 0;
    std::uint32_t draws = 0;
    std::uint32_t losses = 0;
    std::uint32_t illegal_outputs = 0;
    std::uint32_t crashes = 0;
    std::uint64_t nodes = 0;
};

// {
//   責務: [FitnessWeights: 適応度の集約の係数を保持する],
//   フィールド: [base_rating: 期待勝率の基準 rating | uncertainty_z: 標準誤差を引く倍率
//     | illegal_penalty/crash_penalty: 1局あたりに換算して引く罰 | cost_per_mega_node: 計算量の罰（固定計算量では0）]
// }
struct FitnessWeights {
    double base_rating = 1500.0;  // 仮の値 #393
    double uncertainty_z = 1.0;   // 仮の値 #393
    double illegal_penalty = 1.0; // 仮の値 #393
    double crash_penalty = 2.0;   // 仮の値 #393
    double cost_per_mega_node = 0.0;
};

// {
//   責務: [FitnessSummary: 集約した適応度と内訳を表す],
//   フィールド: [fitness: 適応度 | score: 勝1・分0.5の平均 | standard_error: 調整値の標準誤差 | games: 対局数
//     | faults: 不正手と例外の合計]
// }
struct FitnessSummary {
    double fitness = 0.0;
    double score = 0.0;
    double standard_error = 0.0;
    std::uint32_t games = 0;
    std::uint32_t faults = 0;
};

// {
//   責務: [aggregate_fitness: 複数の相手・対局の結果を、相手の強さと不確かさを考慮した適応度にする],
//   処理: [1: 1局ごとに 結果 - 相手 rating からの期待勝率 を求める 2: 平均から z×標準誤差 と罰を引く],
//   引数: [tallies: 相手ごとの結果 | weights: 係数],
//   戻り値: [summary: 適応度と内訳],
//   エラー: [std::invalid_argument: 対局が1局も無い]
// }
FitnessSummary aggregate_fitness(const std::vector<MatchTally>& tallies, const FitnessWeights& weights);

// {
//   責務: [PromotionCriteria: Champion 昇格の固定基準を保持する],
//   フィールド: [min_score: 固定検証 suite の最低得点率 | margin: 現 Champion の検証適応度を上回る必要幅
//     | min_head_to_head: 現 Champion との直接対局の最低得点率]
// }
struct PromotionCriteria {
    double min_score = 0.5;         // 仮の値 #393
    double margin = 0.0;            // 仮の値 #393
    double min_head_to_head = 0.55; // 仮の値 #393
};

// {
//   責務: [decide_promotion: 世代最良の候補を Champion にするかを固定基準で判定する],
//   処理: [1: 不正手・例外があれば棄却 2: 検証の得点率を確認 3: 現 Champion があれば検証適応度と直接対局を確認],
//   引数: [candidate: 候補の検証結果 | champion: 現 Champion の検証結果 | head_to_head: 直接対局の得点率 | criteria: 基準],
//   戻り値: [reason: "promoted"、または棄却理由]
// }
std::string decide_promotion(const FitnessSummary& candidate, const std::optional<FitnessSummary>& champion,
                             double head_to_head, const PromotionCriteria& criteria);

// {
//   責務: [GenealogyMetrics: 現世代の系譜指標を表す],
//   フィールド: [ancestor_count: 祖先の総数 | surviving_founders: 子孫が残る初期個体数 | lineage_depth: 最大の世代深さ
//     | dominant_ancestor: 最も多くの現個体に共通する祖先 | dominant_share: その割合 | mean_kinship: 近親交配の代理値
//     | mutation_contribution: 突然変異を受けた祖先の割合 | crossover_contribution: 父母が異なる祖先の割合]
// }
struct GenealogyMetrics {
    std::size_t ancestor_count = 0;
    std::size_t surviving_founders = 0;
    std::uint32_t lineage_depth = 0;
    std::uint64_t dominant_ancestor = 0;
    double dominant_share = 0.0;
    double mean_kinship = 0.0;
    double mutation_contribution = 0.0;
    double crossover_contribution = 0.0;
};

// {
//   責務: [genealogy: 現世代の系譜指標を計算する],
//   引数: [state: GA の状態],
//   戻り値: [metrics: 系譜指標]
// }
GenealogyMetrics genealogy(const GaState& state);

// {
//   責務: [allele_bin_occupancy: 遺伝子の範囲を8区間に分け、現世代が使う区間の割合の平均を返す],
//   引数: [state: GA の状態 | schema: 遺伝子定義],
//   戻り値: [ratio: 0より大きく1以下]
// }
double allele_bin_occupancy(const GaState& state, const GenomeSchema& schema);

// この平均個体間距離を下回ると遺伝的崩壊とする（仮の値 #393）
inline constexpr double kCollapseDistance = 0.25;

// {
//   責務: [GenerationRecord: 1世代の適応度分布・多様性・昇格判定の記録],
//   フィールド: [generation: 世代 | best_id: 最良個体 | best/mean/worst: 適応度分布 | mean_distance/bin_occupancy: 多様性
//     | gene_variance: 遺伝子ごとの分散 | surviving_founders/mean_kinship: 系譜 | collapsed: GeneticCollapse
//     | decision: 昇格判定 | opponents: 使った相手（カンマ区切り、空白なし）]
// }
struct GenerationRecord {
    std::uint32_t generation = 0;
    std::uint64_t best_id = 0;
    double best = 0.0;
    double mean = 0.0;
    double worst = 0.0;
    double mean_distance = 0.0;
    double bin_occupancy = 0.0;
    std::vector<double> gene_variance{};
    std::size_t surviving_founders = 0;
    double mean_kinship = 0.0;
    bool collapsed = false;
    std::string decision;
    std::string opponents;
};

// {
//   責務: [ChampionReign: 歴代 Champion の個体と在位開始世代を表す]
// }
struct ChampionReign {
    std::uint64_t id = 0;
    std::uint32_t since_generation = 0;
};

// {
//   責務: [EvolutionRun: 中断再開に必要な進化の全状態を保持する],
//   フィールド: [ga: GA の状態 | champions: 歴代 Champion（末尾が現行） | records: 世代記録
//     | mutation_id/mutation_gain: 親を最も上回った変異個体とその差 | opponent_manifest: 相手一覧（空白なし）
//     | config_hash: 設定の hash（再開時に照合する）]
// }
struct EvolutionRun {
    GaState ga{};
    std::vector<ChampionReign> champions{};
    std::vector<GenerationRecord> records{};
    std::optional<std::uint64_t> mutation_id{};
    double mutation_gain = 0.0;
    std::string opponent_manifest;
    std::string config_hash;
};

// {
//   責務: [HallOfFathers: 歴代の重要な個体を表す],
//   フィールド: [first_champion/current_champion/longest_champion: Champion | longest_reign: 在位世代数
//     | most_descendants/descendant_count: 子孫が最も多い祖先 | largest_beneficial_mutation: 親を最も上回った変異個体]
// }
struct HallOfFathers {
    std::optional<std::uint64_t> first_champion{};
    std::optional<std::uint64_t> current_champion{};
    std::optional<std::uint64_t> longest_champion{};
    std::uint32_t longest_reign = 0;
    std::optional<std::uint64_t> most_descendants{};
    std::size_t descendant_count = 0;
    std::optional<std::uint64_t> largest_beneficial_mutation{};
};

// {
//   責務: [hall_of_fathers: 進化の状態から HallOfFathers を導出する（保存値を二重に持たない）],
//   引数: [run: 進化の状態],
//   戻り値: [hall: 重要個体]
// }
HallOfFathers hall_of_fathers(const EvolutionRun& run);

// {
//   責務: [stable_hash: 文字列の FNV-1a 64bit hash を16進にする（設定の照合用）]
// }
std::string stable_hash(std::string_view text);

// {
//   責務: [serialize_run: 進化の全状態をチェックポイント本文にする],
//   引数: [run: 進化の状態],
//   戻り値: [text: 本文]
// }
std::string serialize_run(const EvolutionRun& run);

// {
//   責務: [deserialize_run: チェックポイント本文から進化の状態を復元する],
//   引数: [text: 本文 | schema: 遺伝子定義],
//   戻り値: [run: 復元した状態],
//   エラー: [std::runtime_error: 形式が不正]
// }
EvolutionRun deserialize_run(const std::string& text, const GenomeSchema& schema);

// {
//   責務: [family_tree_json: Family Tree 表示用の JSON（個体・父母・変異・近親度・世代記録・HallOfFathers）を作る],
//   引数: [run: 進化の状態 | schema: 遺伝子定義（名前は英数字と _ のみを前提とする）],
//   戻り値: [json: 形式 kadoka.pure_ga.family_tree.v1]
// }
std::string family_tree_json(const EvolutionRun& run, const GenomeSchema& schema);

} // namespace kadoka::pure_ga
