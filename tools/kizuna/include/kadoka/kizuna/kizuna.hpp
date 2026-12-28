#pragma once

/*
{
  "責務": {
    "kizuna": "命絆 v0（生態系AI）の個体・種・集団・EcoVote・代謝・繁殖・淘汰・突然変異・系譜・指標・seed 再現を、Core 非依存の純粋な値の計算として提供する"
  },
  "依存": ["標準ライブラリのみ（Core の盤面・合法手には依存しない。候補の特徴量は呼び出し側が作る）"],
  "補足": [
    "学習は機械学習ではない。対局の結果（指した後の評価の変化）で個体の適応度・代謝・繁殖・淘汰を変える、進化的な選択の仕組みである",
    "設計の正本は doc/ai/KIZUNA_ECOSYSTEM_V0.md。数値の既定値は仮の値で、実測後に調整する（#391）",
    "HorizonPreference は v0 の採点に使わない（予約。#391 の v1 で使う）"
  ]
}
*/

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::kizuna {

/*
{
  "責務": { "kTraitCount": "Genome の特性の個数（10）" },
  "補足": ["順序は Trait の列挙と一致する"]
}
*/
inline constexpr std::size_t kTraitCount = 10;

/*
{
  "責務": { "kFeatureCount": "候補手1手分の固定長の特徴量の個数（8）" },
  "補足": ["順序は Feature の列挙と一致する"]
}
*/
inline constexpr std::size_t kFeatureCount = 8;

/*
{
  "責務": { "kSpeciesCount": "固定 archetype の種の個数（7）" }
}
*/
inline constexpr std::size_t kSpeciesCount = 7;

/*
{
  "責務": { "Trait": "Genome の特性の添字。値はすべて 0 から 1 の範囲" },
  "補足": ["0 から 6 は Feature の 0 から 6 と対応する（採点で直接対応させる）", "HorizonPreference は v0 の採点に使わない（予約。#391）"]
}
*/
enum class Trait : std::size_t {
    Material = 0,
    KingSafety,
    Mobility,
    Aggression,
    Simplification,
    Promotion,
    Center,
    Randomness,
    Risk,
    HorizonPreference,
};

/*
{
  "責務": { "Feature": "候補手1手分の特徴量の添字。呼び出し側が -1 から 1 程度に正規化して渡す" },
  "補足": ["Danger は危険（接触）の量で、Risk の特性が負の重みで使う"]
}
*/
enum class Feature : std::size_t {
    Material = 0,
    KingSafety,
    Mobility,
    Aggression,
    Simplification,
    Promotion,
    Center,
    Danger,
};

/*
{
  "責務": { "Species": "個体の種（固定 archetype）。v0 では繁殖で親の種を受け継ぎ、変わらない" }
}
*/
enum class Species : std::size_t {
    Attacker = 0,
    Defender,
    Materialist,
    Mobility,
    KingHunter,
    Simplifier,
    Explorer,
};

/*
{
  "責務": { "species_name": "種の表示名（英字の固定名。telemetry と試験で使う）を返す" },
  "引数": { "species": "対象の種" },
  "戻り値": { "name": "ATTACKER などの固定名" }
}
*/
[[nodiscard]] std::string species_name(Species species);

/*
{
  "責務": { "Genome": "個体の方策の小さな特性ベクトル（10個、各 0 から 1）" },
  "フィールド": { "traits": "Trait の添字で引く特性の値" }
}
*/
struct Genome {
    std::array<double, kTraitCount> traits{};
};

/*
{
  "責務": { "Organism": "集団の中の1体の小さな方策生物" },
  "フィールド": {
    "id": "個体の一意な番号（1 から始まり、生まれた順に増える）",
    "species": "種",
    "genome": "方策の特性",
    "energy": "食料と代謝の残り（0 から energy_cap）",
    "fitness_ema": "適応度の指数移動平均（-1 から 1 程度）",
    "age": "生きた手番の数",
    "parent_id": "親の番号（初代は empty）",
    "born_turn": "生まれた手番"
  }
}
*/
struct Organism {
    std::uint64_t id = 0;
    Species species = Species::Attacker;
    Genome genome{};
    double energy = 0.0;
    double fitness_ema = 0.0;
    int age = 0;
    std::optional<std::uint64_t> parent_id{};
    int born_turn = 0;
};

/*
{
  "責務": { "SplitMix64": "移植性のある決定的な擬似乱数（標準ライブラリの分布を使わない）" },
  "補足": ["同じ seed からは同じ列になる（seed 再現）", "状態は1つの 64bit 値で、状態ハッシュに含められる"]
}
*/
class SplitMix64 {
  public:
    /*
    {
      "責務": { "SplitMix64": "seed から乱数の状態を作る" },
      "引数": { "seed": "初期の seed" }
    }
    */
    explicit SplitMix64(std::uint64_t seed);

    /*
    {
      "責務": { "next_u64": "次の 64bit の値を返し、状態を進める" },
      "戻り値": { "value": "一様な 64bit の値" }
    }
    */
    [[nodiscard]] std::uint64_t next_u64();

    /*
    {
      "責務": { "uniform01": "[0, 1) の一様な実数を返す" },
      "戻り値": { "value": "[0, 1) の値" }
    }
    */
    [[nodiscard]] double uniform01();

    /*
    {
      "責務": { "uniform_signed": "[-1, 1) の一様な実数を返す" },
      "戻り値": { "value": "[-1, 1) の値" }
    }
    */
    [[nodiscard]] double uniform_signed();

    /*
    {
      "責務": { "state": "乱数の現在の状態を返す（状態ハッシュ用）" },
      "戻り値": { "state": "内部の 64bit の状態" }
    }
    */
    [[nodiscard]] std::uint64_t state() const;

  private:
    std::uint64_t state_;
};

/*
{
  "責務": { "EcoConfig": "命絆 v0 の調整値（すべて仮の値を含む。#391）" },
  "フィールド": {
    "use_safe_floor": "基準評価の床（安全候補）を使うか。pure では false",
    "safe_epsilon": "床の許容差（基準評価の最善からの差）",
    "population_cap": "集団の上限",
    "max_candidates": "候補手の上限（超えると例外）",
    "density_penalty": "同種の密度罰の強さ",
    "mutation_rate": "子が突然変異する確率",
    "mutation_strength": "突然変異の幅",
    "food_rate": "適応度の信号1単位あたりの食料",
    "metabolism": "手番ごとの代謝",
    "birth_threshold": "繁殖に必要な energy",
    "birth_cost": "繁殖で親から子へ渡す energy（birth_threshold より小さいこと）",
    "energy_cap": "energy の上限",
    "initial_energy": "初期個体の energy",
    "alpha": "適応度の移動平均の重み",
    "max_age": "寿命（手番）",
    "grace": "適応度による死の猶予（手番）",
    "death_fitness": "この値未満の適応度（猶予後）で死ぬ",
    "rare_species_floor": "この個体数以下の種は死で減らさず、置換でも選ばない（希少種の保護）。0 で保護なし",
    "quality_scale": "反事実の質を closeness に変える尺度",
    "td_scale": "実際の手の評価の変化を td に変える尺度",
    "monoculture_threshold": "単一種の占有率がこれ以上なら EcoCollapse を記録する",
    "niche_strength": "局面に合う種の投票と食料を増やす強さ。0 で無効",
    "symbiosis_bonus": "異種が同じ手を支持して成功した時の共有 energy の量。0 で無効（telemetry だけ）"
  }
}
*/
struct EcoConfig {
    bool use_safe_floor = true;
    double safe_epsilon = 0.5;          // #391 仮の値
    std::size_t population_cap = 64;    // #391 仮の値
    std::size_t max_candidates = 8;     // #391 仮の値
    double density_penalty = 1.0;       // #391 仮の値
    double mutation_rate = 0.5;         // #391 仮の値
    double mutation_strength = 0.1;     // #391 仮の値
    double food_rate = 0.2;             // #391 仮の値
    double metabolism = 0.05;           // #391 仮の値
    double birth_threshold = 1.0;       // #391 仮の値
    double birth_cost = 0.5;            // #391 仮の値
    double energy_cap = 2.0;            // #391 仮の値
    double initial_energy = 0.5;        // #391 仮の値
    double alpha = 0.1;                 // #391 仮の値
    int max_age = 200;                  // #391 仮の値
    int grace = 10;                     // #391 仮の値
    double death_fitness = -0.6;        // #391 仮の値
    std::size_t rare_species_floor = 2; // #391 仮の値
    double quality_scale = 1.0;         // #391 仮の値
    double td_scale = 1.0;              // #391 仮の値
    double monoculture_threshold = 0.9; // #391 仮の値
    double niche_strength = 0.0;
    double symbiosis_bonus = 0.0;
};

/*
{
  "責務": { "official_v0_config": "公式 v0 の調整値（安全候補の床あり、集団の上限 64）を返す" },
  "戻り値": { "config": "公式 v0 の EcoConfig" }
}
*/
[[nodiscard]] EcoConfig official_v0_config();

/*
{
  "責務": { "pure_ecovote_v1_config": "pure_ecovote_v1 の調整値（安全候補の床なし、集団の上限 8）を返す" },
  "戻り値": { "config": "pure_ecovote_v1 の EcoConfig" },
  "補足": ["他の値は official_v0 と同じ。集団が小さく、挙動を観測しやすい"]
}
*/
[[nodiscard]] EcoConfig pure_ecovote_v1_config();

/*
{
  "責務": { "pure_birth_death_population_v1_config": "繁殖と死だけで適応する Pure（床・突然変異・密度罰なし、上限 8）の調整値を返す" },
  "戻り値": { "config": "pure_birth_death_population_v1 の EcoConfig" }
}
*/
[[nodiscard]] EcoConfig pure_birth_death_population_v1_config();

/*
{
  "責務": { "pure_mutation_population_v1_config": "子が必ず突然変異する Pure（床・密度罰なし、上限 8）の調整値を返す" },
  "戻り値": { "config": "pure_mutation_population_v1 の EcoConfig" }
}
*/
[[nodiscard]] EcoConfig pure_mutation_population_v1_config();

/*
{
  "責務": { "pure_niche_selection_v1_config": "局面ごとの niche 適応を使う Pure（床・突然変異・密度罰なし、上限 8）の調整値を返す" },
  "戻り値": { "config": "pure_niche_selection_v1 の EcoConfig" }
}
*/
[[nodiscard]] EcoConfig pure_niche_selection_v1_config();

/*
{
  "責務": { "pure_density_competition_v1_config": "同種の密度罰を使う Pure（床・突然変異なし、上限 8）の調整値を返す" },
  "戻り値": { "config": "pure_density_competition_v1 の EcoConfig" }
}
*/
[[nodiscard]] EcoConfig pure_density_competition_v1_config();

/*
{
  "責務": { "pure_symbiosis_credit_v1_config": "異種の共同支持に energy を与える Pure（床・突然変異・密度罰なし、上限 8）の調整値を返す" },
  "戻り値": { "config": "pure_symbiosis_credit_v1 の EcoConfig" }
}
*/
[[nodiscard]] EcoConfig pure_symbiosis_credit_v1_config();

/*
{
  "責務": { "InitialPopulationManifest": "一局の初期集団の定義（version 管理。同じ manifest から同じ集団ができる）" },
  "フィールド": {
    "version": "manifest の版（initial_population_v0）",
    "seed": "初期集団と乱数の seed",
    "population_size": "初期の集団の大きさ",
    "species_minimum": "種ごとの最低個体数（合計は population_size 以下であること）"
  }
}
*/
struct InitialPopulationManifest {
    std::string version = "initial_population_v0";
    std::uint64_t seed = 1;
    std::size_t population_size = 32;                                            // #391 仮の値
    std::array<std::size_t, kSpeciesCount> species_minimum{1, 1, 1, 1, 1, 1, 1}; // #391 仮の値
};

/*
{
  "責務": { "CandidateFeatures": "候補手1手分の共有入力（特徴量と基準評価）" },
  "フィールド": {
    "features": "Feature の添字で引く特徴量（呼び出し側が -1 から 1 程度に正規化する）",
    "base_score": "基準 Engine の評価（大きいほど良い。床の判定に使う）"
  }
}
*/
struct CandidateFeatures {
    std::array<double, kFeatureCount> features{};
    double base_score = 0.0;
};

/*
{
  "責務": { "EcoDecision": "評価の結果（指す前の判断）。状態は変えない" },
  "フィールド": {
    "selected_index": "選ばれた候補の番号",
    "eco_vote": "候補ごとの EcoVote",
    "organism_ids": "評価時点の個体の番号（確定時に照合する）",
    "proposals": "個体ごとの提案（候補の番号。organism_ids と同じ順）",
    "floor_applied": "安全候補の床が効いたか"
  },
  "補足": ["確定（commit_transition）に渡すまで有効。評価後に状態が変わると確定は例外になる"]
}
*/
struct EcoDecision {
    std::size_t selected_index = 0;
    std::vector<double> eco_vote{};
    std::vector<std::uint64_t> organism_ids{};
    std::vector<std::size_t> proposals{};
    bool floor_applied = false;
};

/*
{
  "責務": { "EcoEventKind": "手番内で起きた事象の種類" }
}
*/
enum class EcoEventKind : std::size_t {
    Birth = 0,
    Death,
    Mutation,
    Extinction,
    EmergencyRestore,
    EcoCollapse,
};

/*
{
  "責務": { "EcoEvent": "1つの事象の記録（telemetry 用）" },
  "フィールド": {
    "kind": "事象の種類",
    "turn": "起きた手番",
    "organism_id": "対象の個体の番号（種単位の事象では 0）",
    "species": "対象の種"
  }
}
*/
struct EcoEvent {
    EcoEventKind kind = EcoEventKind::Birth;
    int turn = 0;
    std::uint64_t organism_id = 0;
    Species species = Species::Attacker;
};

/*
{
  "責務": { "LineageRecord": "親から子への系譜の1件" },
  "フィールド": { "parent_id": "親の番号", "child_id": "子の番号", "turn": "生まれた手番" }
}
*/
struct LineageRecord {
    std::uint64_t parent_id = 0;
    std::uint64_t child_id = 0;
    int turn = 0;
};

/*
{
  "責務": { "BiodiversityMetrics": "集団の多様性と占有の指標" },
  "フィールド": {
    "richness": "個体が1以上いる種の数",
    "shannon": "種の割合の Shannon 多様性（-sum p ln p）",
    "genome_diversity": "個体の特性の平均の距離を sqrt(kTraitCount) で割った値（[0, 1]）",
    "dominance": "最大の種の割合"
  }
}
*/
struct BiodiversityMetrics {
    std::size_t richness = 0;
    double shannon = 0.0;
    double genome_diversity = 0.0;
    double dominance = 0.0;
};

/*
{
  "責務": { "TurnRecord": "1手分の生態系の要約（telemetry 用）" },
  "フィールド": {
    "turn": "手番",
    "selected_index": "選ばれた候補の番号",
    "population_size": "確定後の集団の大きさ",
    "species_counts": "種ごとの個体数",
    "metrics": "確定後の多様性の指標",
    "births": "この手番の繁殖の数",
    "deaths": "この手番の死の数",
    "mutations": "この手番の突然変異の数",
    "symbiosis_pairs": "実際の手を支持した個体のうち、種の違う組の数（共生の telemetry。v0 では繁殖に使わない）"
  }
}
*/
struct TurnRecord {
    int turn = 0;
    std::size_t selected_index = 0;
    std::size_t population_size = 0;
    std::array<std::size_t, kSpeciesCount> species_counts{};
    BiodiversityMetrics metrics{};
    std::size_t births = 0;
    std::size_t deaths = 0;
    std::size_t mutations = 0;
    std::size_t symbiosis_pairs = 0;
};

/*
{
  "責務": { "genome_score": "1個体の特性と1候補の特徴量から、採点（score）を求める（純粋関数）" },
  "処理": [
    "1: 特性 0 から 6 は 2g - 1 の重みで、同じ添字の特徴量と掛けて足す",
    "2: 危険（Danger）の特徴量に 2 * Risk - 1 を掛けて足す（Risk が高いほど危険を好み、低いほど避ける）",
    "3: 0.5 * Randomness * noise を足す"
  ],
  "引数": {
    "genome": "個体の特性",
    "candidate": "候補の特徴量",
    "noise_unit": "[-1, 1] の決定的な雑音（呼び出し側が seed から作る）"
  },
  "戻り値": { "score": "採点値" }
}
*/
[[nodiscard]] double genome_score(const Genome& genome, const CandidateFeatures& candidate, double noise_unit);

/*
{
  "責務": { "mutate_genome": "特性を1つか2つ、±strength の範囲で動かした新しい Genome を返す（各値は 0 から 1 に収める）" },
  "処理": [
    "1: 乱数で動かす特性の数（1 か 2）を決める",
    "2: 特性の添字を乱数で選び、一様な幅で動かす",
    "3: 0 から 1 に収める"
  ],
  "引数": {
    "genome": "元の特性",
    "rng": "乱数（状態が進む）",
    "strength": "突然変異の幅"
  },
  "戻り値": { "genome": "突然変異後の特性" }
}
*/
[[nodiscard]] Genome mutate_genome(const Genome& genome, SplitMix64& rng, double strength);

/*
{
  "責務": { "archetype_genome": "種の基準の特性を返す（既定 0.5 に、種ごとの値を重ねる）" },
  "引数": { "species": "対象の種" },
  "戻り値": { "genome": "基準の特性" }
}
*/
[[nodiscard]] Genome archetype_genome(Species species);

/*
{
  "責務": { "compute_metrics": "個体の列から多様性の指標を計算する（純粋関数）" },
  "処理": [
    "1: 種ごとの個体数を数え、richness と dominance と shannon を求める",
    "2: 個体の対の Euclid 距離の平均を sqrt(kTraitCount) で割る（個体が2未満なら 0）"
  ],
  "引数": { "organisms": "対象の個体の列" },
  "戻り値": { "metrics": "多様性の指標（空なら全て 0）" }
}
*/
[[nodiscard]] BiodiversityMetrics compute_metrics(const std::vector<Organism>& organisms);

/*
{
  "責務": { "niche_affinity": "局面（候補の特徴量の集まり）と種の得意分野の合い方を [0, 1] で返す（純粋関数）" },
  "処理": [
    "1: 特徴量ごとの絶対値の平均を、その局面で争点になっている軸の強さにする",
    "2: 種の基準の特性で 0.5 を超える軸を重みにして、強さの加重平均を求める（Danger は Risk の重み）"
  ],
  "引数": {
    "species": "対象の種",
    "candidates": "局面の候補手"
  },
  "戻り値": { "affinity": "[0, 1]。重みのある軸が無い種と空の候補は 0" }
}
*/
[[nodiscard]] double niche_affinity(Species species, const std::vector<CandidateFeatures>& candidates);

/*
{
  "責務": { "EcosystemState": "一局の生態系の状態（集団・乱数・手番・記録）。評価と確定を分け、確定だけが集団を変える" },
  "処理": [
    "構築: manifest から初期集団を作り、緊急の種子バンク（同じ初期集団）を保存する",
    "評価 evaluate: 候補ごとの EcoVote を求め、床の中で最大の候補を選ぶ。状態は変えない",
    "確定 commit_transition: 実際の手の結果で適応度・代謝・死・繁殖・突然変異を順に行い、記録を残す"
  ],
  "補足": [
    "一局ごとに新しい EcosystemState を作る（既定は初期集団へのリセット）",
    "集団の並びは個体の番号の順（生まれた順）で、置換は同じ位置で行う"
  ]
}
*/
class EcosystemState {
  public:
    /*
    {
      "責務": { "EcosystemState": "manifest と config から初期の生態系を作る" },
      "引数": {
        "manifest": "初期集団の定義",
        "config": "調整値"
      },
      "エラー": {
        "std::invalid_argument": "集団の大きさが0、上限超え、最低個体数の合計超え、birth_cost が birth_threshold 以上のとき"
      }
    }
    */
    EcosystemState(const InitialPopulationManifest& manifest, const EcoConfig& config);

    /*
    {
      "責務": { "organisms": "現在の個体の列を返す" },
      "戻り値": { "organisms": "個体の列（番号の順）" }
    }
    */
    [[nodiscard]] const std::vector<Organism>& organisms() const;

    /*
    {
      "責務": { "turn": "現在の手番（確定した回数）を返す" },
      "戻り値": { "turn": "手番" }
    }
    */
    [[nodiscard]] int turn() const;

    /*
    {
      "責務": { "species_counts": "種ごとの現在の個体数を返す" },
      "戻り値": { "counts": "種の添字で引く個体数" }
    }
    */
    [[nodiscard]] std::array<std::size_t, kSpeciesCount> species_counts() const;

    /*
    {
      "責務": { "metrics": "現在の多様性の指標を返す" },
      "戻り値": { "metrics": "多様性の指標" }
    }
    */
    [[nodiscard]] BiodiversityMetrics metrics() const;

    /*
    {
      "責務": { "state_hash": "乱数・手番・個体の全フィールドから作った FNV-1a のハッシュを返す（seed 再現の検査用）" },
      "戻り値": { "hash": "64bit のハッシュ" }
    }
    */
    [[nodiscard]] std::uint64_t state_hash() const;

    /*
    {
      "責務": { "events": "これまでの事象の記録を返す" },
      "戻り値": { "events": "事象の列（起きた順）" }
    }
    */
    [[nodiscard]] const std::vector<EcoEvent>& events() const;

    /*
    {
      "責務": { "lineage": "これまでの系譜の記録を返す" },
      "戻り値": { "lineage": "親から子への記録の列" }
    }
    */
    [[nodiscard]] const std::vector<LineageRecord>& lineage() const;

    /*
    {
      "責務": { "turn_records": "手番ごとの要約を返す" },
      "戻り値": { "records": "手番の要約の列" }
    }
    */
    [[nodiscard]] const std::vector<TurnRecord>& turn_records() const;

    /*
    {
      "責務": { "evaluate": "候補ごとの EcoVote を求め、安全候補の床の中で最大の候補を選ぶ。状態は変えない" },
      "処理": [
        "1: 候補の数と上限を確かめる（空と上限超えは例外）",
        "2: 個体ごとに候補の採点を求め、提案（最大の候補）と確信度と重み（energy と密度罰）を作る",
        "3: EcoVote(m) = sum_i score_i(m) * 確信度 * 正規化 energy * 多様性の重み",
        "4: 床が有効なら BaseScore >= 最善 - epsilon の候補だけから、EcoVote の最大を選ぶ（同点は番号の小さい方）"
      ],
      "引数": { "candidates": "候補手の共有入力（候補の番号の順）" },
      "戻り値": { "decision": "評価の結果" },
      "エラー": {
        "std::invalid_argument": "候補が空、または max_candidates を超えるとき"
      },
      "補足": ["同じ状態と同じ候補なら、同じ結果になる（決定的）"]
    }
    */
    [[nodiscard]] EcoDecision evaluate(const std::vector<CandidateFeatures>& candidates) const;

    /*
    {
      "責務": { "commit_transition": "実際に指した後の手番を確定し、集団を更新する" },
      "処理": [
        "1: decision の個体の番号が現在の集団と一致することを確かめる",
        "2: 個体ごとに反事実の質と、支持個体には実際の手の結果を加えて適応度と energy を更新する（代謝を引く）",
        "3: 死（energy 0 以下・寿命・適応度の低さ）。希少種は死で減らさない",
        "4: 繁殖（energy が閾値以上の個体を番号の順に）。上限なら適応度の最も低い個体（希少種を除く）と置換する",
        "5: 子の突然変異、系譜と事象の記録。集団が空なら緊急の種子バンクから復元する",
        "6: 単一種の占有が閾値以上なら EcoCollapse を記録し、手番の要約を残す"
      ],
      "引数": {
        "decision": "evaluate の結果（同じ状態から作ったもの）",
        "candidates": "evaluate に渡したのと同じ候補",
        "eval_delta": "実際の手を指した後の評価の変化（自分側の正の値が良い）"
      },
      "戻り値": { "record": "この手番の要約" },
      "エラー": {
        "std::invalid_argument": "候補の数と decision が合わない、または selected_index が範囲外のとき",
        "std::logic_error": "評価後に個体の集合が変わっているとき"
      }
    }
    */
    TurnRecord commit_transition(const EcoDecision& decision, const std::vector<CandidateFeatures>& candidates,
                                 double eval_delta);

  private:
    /*
    {
      "責務": { "manifest_": "初期集団の定義（seed と version を保つ）" }
    }
    */
    InitialPopulationManifest manifest_;

    /*
    {
      "責務": { "config_": "調整値" }
    }
    */
    EcoConfig config_;

    /*
    {
      "責務": { "organisms_": "現在の個体の列（番号の順）" }
    }
    */
    std::vector<Organism> organisms_;

    /*
    {
      "責務": { "seed_bank_": "緊急の復元に使う初期集団の写し" }
    }
    */
    std::vector<Organism> seed_bank_;

    /*
    {
      "責務": { "rng_": "確定時の乱数（繁殖と突然変異）" }
    }
    */
    SplitMix64 rng_;

    /*
    {
      "責務": { "turn_": "確定した手番の数" }
    }
    */
    int turn_ = 0;

    /*
    {
      "責務": { "next_id_": "次に与える個体の番号" }
    }
    */
    std::uint64_t next_id_ = 1;

    /*
    {
      "責務": { "events_": "事象の記録" }
    }
    */
    std::vector<EcoEvent> events_;

    /*
    {
      "責務": { "lineage_": "系譜の記録" }
    }
    */
    std::vector<LineageRecord> lineage_;

    /*
    {
      "責務": { "records_": "手番ごとの要約" }
    }
    */
    std::vector<TurnRecord> records_;
};

} // namespace kadoka::kizuna
