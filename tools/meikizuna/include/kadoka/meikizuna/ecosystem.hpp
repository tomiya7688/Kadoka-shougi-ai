#pragma once

/* {
  "責務": "[命絆（#391）の生態系 v0: 小さな方策生物（Organism）の集団を、共有候補手の上で採点し、EcoVote で手を選び、実着手後にだけ食料・代謝・繁殖・淘汰・突然変異を反映する]",
  "依存": "[標準ライブラリのみ（Engine・Registry には依存しない）]"
} */

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace kadoka::meikizuna {

/* {
  "責務": "[kGenomeSize: Genome の形質の数。順序は GenomeTrait と一致する]"
} */
inline constexpr std::size_t kGenomeSize = 10;

/* {
  "責務": "[kFeatureSize: MoveFeatures の特徴量の数。Genome と同じ次元で、形質ごとに対応する]"
} */
inline constexpr std::size_t kFeatureSize = kGenomeSize;

/* {
  "責務": "[kSpeciesCount: SpeciesId の種類の数（固定の archetype 7種）]"
} */
inline constexpr std::size_t kSpeciesCount = 7;

/* {
  "責務": "[GenomeTrait: Genome の形質の添字。値は [0, 1] に収める]",
  "値": "[MaterialPreference: 駒得の重み] [KingSafety: 玉の安全の重み] [Mobility: 利きの広さの重み] [Aggression: 攻めの重み] [Simplification: 駒数を減らす重み] [Promotion: 成りの重み] [CenterControl: 中央の重み] [Randomness: 揺らぎの重み] [Risk: 危険を取る重み] [HorizonPreference: 先読みの深さの重み]"
} */
enum class GenomeTrait : std::uint8_t {
    MaterialPreference,
    KingSafety,
    Mobility,
    Aggression,
    Simplification,
    Promotion,
    CenterControl,
    Randomness,
    Risk,
    HorizonPreference,
};

/* {
  "責務": "[SpeciesId: 近い Genome をまとめる固定の archetype（v0 は固定。自動 clustering は v1+）]",
  "値": "[Attacker] [Defender] [Materialist] [Mobility] [KingHunter] [Simplifier] [Explorer]"
} */
enum class SpeciesId : std::uint8_t {
    Attacker,
    Defender,
    Materialist,
    Mobility,
    KingHunter,
    Simplifier,
    Explorer,
};

/* {
  "責務": "[species_name: 種の機械名を返す]",
  "処理": "[1: 種ごとの固定の文字列を返す]",
  "引数": "[species: 種]",
  "戻り値": "[name: 機械名（静的な文字列）]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
[[nodiscard]] std::string_view species_name(SpeciesId species) noexcept;

/* {
  "責務": "[Genome: 1 個体の方策パラメータ。各形質は [0, 1] に収める]",
  "フィールド": "[traits: GenomeTrait の順の形質の値]"
} */
struct Genome {
    std::array<double, kGenomeSize> traits{};
};

/* {
  "責務": "[MoveFeatures: 候補手1手の特徴量。全 Organism が共有する。呼び出し側が作る]",
  "フィールド": "[values: GenomeTrait と同じ順の特徴量（有限値）]"
} */
struct MoveFeatures {
    std::array<double, kFeatureSize> values{};
};

/* {
  "責務": "[Organism: 生態系の中の1個体。軽量な候補採点器であり、個別の木探索や大きなモデルは持たない]",
  "フィールド": "[id: 個体の識別子（同じ EcosystemState 内で一意）] [parent_id: 親の識別子（初期個体は自分の id と同じ値）] [species: 種] [genome: 方策パラメータ] [energy: 食料と代謝の残高（0 以下で死亡）] [fitness_ema: 適応度の指数移動平均] [age: 生存した手数]"
} */
struct Organism {
    std::uint64_t id = 0;
    std::uint64_t parent_id = 0;
    SpeciesId species = SpeciesId::Attacker;
    Genome genome{};
    double energy = 0.0;
    double fitness_ema = 0.0;
    int age = 0;
};

/* {
  "責務": "[EcoConfig: 生態系の数値。すべて仮の値（#391）で、設定として外から渡す]",
  "フィールド": "[population_cap: 個体数の上限] [min_per_species: 種ごとの最低個体数（希少種の保護）] [metabolism: 1手ごとの代謝] [food_scale: 報酬から得る食料の倍率] [birth_threshold: 繁殖に必要な energy] [birth_cost: 繁殖で親から子へ渡す energy] [fitness_alpha: fitness_ema の更新の重み] [poor_fitness: これ未満の fitness_ema で死亡する（保護種を除く）] [min_age_for_fitness_death: fitness による死亡を判定する最低の age] [max_age: 寿命] [density_penalty: 同種の密集への罰の重み] [mutation_step: 1形質の突然変異の最大幅] [confidence_scale: 採点の散らばりを confidence に変える定数] [min_diversity_weight: 多様性の重みの下限] [base_floor_epsilon: 基本評価の下限との許容差（基本評価を渡した時だけ使う）] [dominance_collapse: 単一種の占有率がこれ以上なら単一種崩壊とみなす]"
} */
struct EcoConfig {
    // 個体数の上限（#391 仮の値。Issue の 32〜64 の上限に合わせる）
    std::size_t population_cap = 64;
    // 種ごとの最低個体数（#391 仮の値）
    std::size_t min_per_species = 2;
    // 1手ごとの代謝（#391 仮の値）
    double metabolism = 0.02;
    // 報酬から得る食料の倍率（#391 仮の値）
    double food_scale = 0.2;
    // 繁殖に必要な energy（#391 仮の値）
    double birth_threshold = 1.0;
    // 繁殖で親から子へ渡す energy（#391 仮の値）
    double birth_cost = 0.5;
    // fitness_ema の更新の重み（#391 仮の値）
    double fitness_alpha = 0.1;
    // 保護されない個体が fitness_ema でこれ未満なら死ぬ（#391 仮の値）
    double poor_fitness = -0.5;
    // fitness による死亡を判定する最低の age（#391 仮の値）
    int min_age_for_fitness_death = 20;
    // 寿命（#391 仮の値）
    int max_age = 200;
    // 同種の密集への罰の重み（#391 仮の値）
    double density_penalty = 0.5;
    // 1形質の突然変異の最大幅（#391 仮の値）
    double mutation_step = 0.05;
    // 採点の散らばりを confidence に変える定数（#391 仮の値）
    double confidence_scale = 1.0;
    // 多様性の重みの下限（#391 仮の値）
    double min_diversity_weight = 0.05;
    // 基本評価の下限との許容差（#391 仮の値）
    double base_floor_epsilon = 0.0;
    // 単一種の占有率がこれ以上なら単一種崩壊（#391 仮の値）
    double dominance_collapse = 0.9;
};

/* {
  "責務": "[InitialPopulationManifest: 対局の開始時の初期生態系の版と設定。同じ manifest から同じ初期集団を作る]",
  "フィールド": "[version: 版の文字列] [seed: 乱数の種] [initial_size: 初期個体数（種の最低数を下回らない）]"
} */
struct InitialPopulationManifest {
    std::string_view version = "meikizuna_starter_v0";
    std::uint64_t seed = 391;
    std::size_t initial_size = 21;
};

/* {
  "責務": "[LifeEventKind: 生態系の出来事の種類。lineage の記録に使う]",
  "値": "[Birth: 繁殖] [Death: 死亡] [Restore: 全滅時の種子銀行からの復元]"
} */
enum class LifeEventKind : std::uint8_t {
    Birth,
    Death,
    Restore,
};

/* {
  "責務": "[LifeEvent: 1件の出来事。parent_id -> id の系譜を後から追える]",
  "フィールド": "[kind: 出来事の種類] [id: 対象の個体] [parent_id: 親の個体] [species: 対象の種] [turn: 反映した手の番号]"
} */
struct LifeEvent {
    LifeEventKind kind = LifeEventKind::Birth;
    std::uint64_t id = 0;
    std::uint64_t parent_id = 0;
    SpeciesId species = SpeciesId::Attacker;
    std::uint64_t turn = 0;
};

/* {
  "責務": "[EcosystemState: 1局の生態系の状態。対局の開始時に作り、実着手の後にだけ更新する（EpisodeState）]",
  "フィールド": "[population: 現在の個体の一覧] [seed_bank: 全滅時に復元する初期個体の複製] [events: 直近の反映で起きた出来事] [turn: 反映した手の数] [next_id: 次に払い出す個体の識別子] [rng_state: 決定的な乱数の内部状態]"
} */
struct EcosystemState {
    std::vector<Organism> population;
    std::vector<Organism> seed_bank;
    std::vector<LifeEvent> events;
    std::uint64_t turn = 0;
    std::uint64_t next_id = 1;
    std::uint64_t rng_state = 0;
};

/* {
  "責務": "[EcoDecision: 候補手の選択結果。探索の枝の値ではなく、1局面の判断の記録]",
  "フィールド": "[selected_index: 選んだ候補手の添字] [eco_votes: 候補手ごとの EcoVote] [proposals: 個体ごとの提案（候補手の添字）] [safe_candidates: 基本評価の下限を通った候補手の添字]"
} */
struct EcoDecision {
    std::size_t selected_index = 0;
    std::vector<double> eco_votes;
    std::vector<std::size_t> proposals;
    std::vector<std::size_t> safe_candidates;
};

/* {
  "責務": "[BiodiversityMetrics: 生態系の多様性の指標。強さとは別に、生態系が維持されているかを測る]",
  "フィールド": "[richness: 個体がいる種の数] [shannon: 種の割合の Shannon 指数] [genome_diversity: 形質ごとの標準偏差の平均] [dominance: 最大の種の占有率] [monoculture_collapse: 単一種崩壊かどうか] [extinct_species: 個体がいない種の数]"
} */
struct BiodiversityMetrics {
    std::size_t richness = 0;
    double shannon = 0.0;
    double genome_diversity = 0.0;
    double dominance = 0.0;
    bool monoculture_collapse = false;
    std::size_t extinct_species = 0;
};

/* {
  "責務": "[build_starter_state: 初期生態系を作る。固定の archetype と seed から決定的に個体を作る]",
  "処理": "[1: 種ごとに min_per_species 体を置く] [2: 残りを round-robin で archetype の突然変異体として補う] [3: 全体の複製を seed_bank に保存する]",
  "引数": "[manifest: 初期集団の版と設定] [config: 最低個体数の設定]",
  "戻り値": "[state: 初期の生態系（turn は 0）]",
  "副作用": "[なし]",
  "エラー": "[initial_size が 種数 × min_per_species より小さい時は、種の最低数を満たす個体数まで増やす]"
} */
[[nodiscard]] EcosystemState build_starter_state(const InitialPopulationManifest& manifest, const EcoConfig& config);

/* {
  "責務": "[evaluate_candidates: 候補手を全個体で採点し、EcoVote で1手を選ぶ。状態を変えない（探索の枝の隔離）]",
  "処理": "[1: 個体ごとに候補手の採点 score = genome · features を求める] [2: 個体ごとの confidence と正規化した energy と多様性の重みを求める] [3: 基本評価がある時は下限を通る候補だけに絞る] [4: EcoVote の最大の候補を選ぶ（同点は添字の小さい方）]",
  "引数": "[state: 現在の生態系] [candidates: 候補手の特徴量（空なら選べない）] [base_scores: 候補手ごとの基本評価（空なら下限を使わない）] [config: 数値の設定]",
  "戻り値": "[decision: 選択の結果]",
  "副作用": "[なし]",
  "エラー": "[candidates が空、または base_scores の長さが candidates と違う時は std::invalid_argument]"
} */
[[nodiscard]] EcoDecision evaluate_candidates(const EcosystemState& state, std::span<const MoveFeatures> candidates,
                                              std::span<const double> base_scores, const EcoConfig& config);

/* {
  "責務": "[commit_transition: 実際に指された手の後だけ、食料・代謝・死亡・繁殖・突然変異・個体数の上限を反映する]",
  "処理": "[1: 各個体の提案の質を候補集合の平均との差で求め、選ばれた手に一致した個体には結果の差を加える] [2: energy を食料と代謝で更新し age を増やす] [3: 死亡（energy 以下、寿命、保護されない種の低い fitness）] [4: energy が閾値以上の個体は繁殖し、子は1形質だけ突然変異する] [5: 上限を超えたら fitness_ema の低い個体から取り除く] [6: 全滅なら種子銀行から復元する]",
  "引数": "[state: 更新する生態系] [candidates: 思考時と同じ候補手の特徴量] [decision: evaluate_candidates の結果] [outcome_delta: 実着手の結果の差（-1〜1に丸める。遅延 TD 信号）] [config: 数値の設定]",
  "戻り値": "[なし]",
  "副作用": "[state.population・state.events・state.turn・state.next_id・state.rng_state を更新する]",
  "エラー": "[decision.selected_index が候補の範囲外なら std::out_of_range]"
} */
void commit_transition(EcosystemState& state, std::span<const MoveFeatures> candidates, const EcoDecision& decision,
                       double outcome_delta, const EcoConfig& config);

/* {
  "責務": "[compute_biodiversity: 個体の一覧から多様性の指標を求める]",
  "処理": "[1: 種ごとの個体数と占有率を数える] [2: richness・shannon・dominance を求める] [3: 形質ごとの標準偏差の平均を genome_diversity とする] [4: dominance が閾値以上なら単一種崩壊とする]",
  "引数": "[state: 生態系] [config: 単一種崩壊の閾値を含む設定]",
  "戻り値": "[metrics: 多様性の指標（個体がいなければ extinct_species だけ種の数、他は0）]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
[[nodiscard]] BiodiversityMetrics compute_biodiversity(const EcosystemState& state, const EcoConfig& config);

/* {
  "責務": "[state_fingerprint: 生態系の内容を64bitの値にまとめる。同じ seed と同じ入力の再現を確かめる]",
  "処理": "[1: 個体の id・親・種・形質・energy・fitness_ema・age を順に FNV-1a で混ぜる] [2: 手番と乱数の内部状態を混ぜる]",
  "引数": "[state: 生態系]",
  "戻り値": "[fingerprint: 内容の要約値]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
[[nodiscard]] std::uint64_t state_fingerprint(const EcosystemState& state) noexcept;

} // namespace kadoka::meikizuna
