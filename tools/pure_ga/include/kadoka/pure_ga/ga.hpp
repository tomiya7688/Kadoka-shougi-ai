#pragma once

// {
//   責務: [Who is your father？(#393) の純粋な遺伝的アルゴリズムを提供する。GenomeV1、Decoder、淘汰・交叉・突然変異・elitism、系譜（Lineage DAG）、近親度・多様性指標、チェックポイントを含む],
//   依存: [標準ライブラリのみ]
// }

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace kadoka::pure_ga {

// 保存形式（チェックポイント）と GenomeV1 schema のバージョン。形式を変えたら上げる。
inline constexpr std::uint32_t kGaSchemaVersion = 1;

/*
{
  "責務": { "GeneSpec": "遺伝子1個の名前・取りうる範囲・中立値を表す" },
  "フィールド": {
    "name": "遺伝子名（評価重みの名前）",
    "min_value・max_value": "取りうる範囲。突然変異と初期化はこの範囲に収める（min_value < max_value）",
    "neutral_value": "中立値。範囲内であること（初期化の基準には使わず、Decoder の既定値として使う）"
  },
  "補足": [
    "範囲の値は仮の値。Issue #393 の設計書に従う",
    "数値の自動調整（リーグの繰り返しによる調整）は本モジュールの責務外。設計書の未実装欄を参照"
  ]
}
*/
struct GeneSpec {
    std::string name;
    double min_value = 0.0;
    double max_value = 1.0;
    double neutral_value = 0.5;
};

/*
{
  "責務": { "GenomeSchema": "GenomeV1 の遺伝子列の定義と schema のバージョンを保持する" },
  "フィールド": {
    "version": "schema のバージョン（既定 kGaSchemaVersion）",
    "genes": "遺伝子の定義の列。並び順が Genome の値の並び順になる"
  }
}
*/
struct GenomeSchema {
    std::uint32_t version = kGaSchemaVersion;
    std::vector<GeneSpec> genes{};
};

/*
{
  "責務": { "Genome": "遺伝子型（実数値の列）を表す。表現型への変換は Decoder が行う" },
  "フィールド": { "values": "各遺伝子の値。schema の genes と同じ個数であること" }
}
*/
struct Genome {
    std::vector<double> values{};
};

/*
{
  "責務": { "DecodedConfig": "表現型（評価重みの名前付き表）を表す" },
  "フィールド": { "weights": "遺伝子名から値への対応。順序は名前の辞書順（決定的）" }
}
*/
struct DecodedConfig {
    std::map<std::string, double> weights{};
};

// 交叉の種類。1回の実行では1種類を使う（reference preset を比較するため）。
enum class CrossoverType {
    kUniform,
    kBlend,
};

/*
{
  "責務": { "GaConfig": "純粋GAの固定設定（個体数・elite数・淘汰・交叉・突然変異・seed）を保持する" },
  "フィールド": {
    "population_size": "世代あたりの個体数（Issue #393 v0 の 64。仮の値 #393）",
    "elite_count": "次世代へそのまま残す上位個体数（仮の値 #393）",
    "tournament_size": "トーナメント淘汰で比べる個体数（仮の値 #393）",
    "crossover_rate": "子を交叉で作る確率（仮の値 #393）",
    "crossover": "交叉の種類",
    "blend_alpha": "blend 交叉の父側の比率（0以上1以下。仮の値 #393）",
    "mutation_rate": "遺伝子1個が突然変異する確率（仮の値 #393）",
    "mutation_sigma_ratio": "突然変異の標準偏差を遺伝子範囲に対する比で表した値（仮の値 #393）",
    "seed": "乱数 seed。同じ seed と同じ適応度なら同じ世代列になる"
  },
  "補足": ["数値は仮の値。実測後に定義する（Issue #393 の採用条件）"]
}
*/
struct GaConfig {
    std::size_t population_size = 64;
    std::size_t elite_count = 2;
    std::size_t tournament_size = 3;
    double crossover_rate = 0.9;
    CrossoverType crossover = CrossoverType::kUniform;
    double blend_alpha = 0.5;
    double mutation_rate = 0.1;
    double mutation_sigma_ratio = 0.05;
    std::uint64_t seed = 1;
};

/*
{
  "責務": { "MutationEvent": "突然変異1回の記録（遺伝子番号・変異前・変異後）を表す" },
  "フィールド": {
    "gene_index": "変異した遺伝子の番号",
    "before・after": "変異前後の値"
  }
}
*/
struct MutationEvent {
    std::size_t gene_index = 0;
    double before = 0.0;
    double after = 0.0;
};

/*
{
  "責務": { "LineageRecord": "個体1体の系譜（父・母・交叉方式・突然変異）を表す。最終Championの祖先を辿るための記録" },
  "フィールド": {
    "generation": "個体が生まれた世代（初期個体は0）",
    "parent_a・parent_b": "父と母の個体ID（初期個体は未設定）",
    "crossover": "交叉の種類（初期個体は未使用）",
    "mutations": "突然変異の記録の列"
  }
}
*/
struct LineageRecord {
    std::uint32_t generation = 0;
    std::optional<std::uint64_t> parent_a{};
    std::optional<std::uint64_t> parent_b{};
    CrossoverType crossover = CrossoverType::kUniform;
    std::vector<MutationEvent> mutations{};
};

/*
{
  "責務": { "Individual": "個体1体（系譜・遺伝子型・適応度）を表す" },
  "フィールド": {
    "lineage": "系譜の記録",
    "genome": "遺伝子型",
    "fitness": "適応度（未評価なら未設定。大きいほど良い）"
  }
}
*/
struct Individual {
    LineageRecord lineage{};
    Genome genome{};
    std::optional<double> fitness{};
};

/*
{
  "責務": { "GaState": "進化の全状態（世代・個体の全アーカイブ・現世代・乱数）を保持する" },
  "フィールド": {
    "config": "GA の設定",
    "generation": "現在の世代番号",
    "archive": "これまでに生まれた全個体。個体IDは添字と一致する（系譜 DAG の実体）",
    "population": "現世代の個体ID列",
    "rng": "乱数生成器（標準の mt19937_64。状態を保存して再開できる）"
  },
  "補足": ["elite は ID を変えずに次世代へ残す（系譜は元の個体を指す）"]
}
*/
struct GaState {
    GaConfig config{};
    std::uint32_t generation = 0;
    std::vector<Individual> archive{};
    std::vector<std::uint64_t> population{};
    std::mt19937_64 rng{};
};

/*
{
  "責務": { "DiversityMetrics": "現世代の遺伝的多様性（遺伝子ごとの分散と平均距離）を表す" },
  "フィールド": {
    "per_gene_variance": "遺伝子ごとの分散を範囲の幅で正規化した値（0以上）",
    "mean_pairwise_distance": "個体間の正規化ユークリッド距離の平均（0以上）"
  }
}
*/
struct DiversityMetrics {
    std::vector<double> per_gene_variance{};
    double mean_pairwise_distance = 0.0;
};

/*
{
  "責務": { "default_schema": "既定の GenomeV1（評価重み16個の仮の範囲（#393））を返す" },
  "処理": ["評価・選好・探索の各重みを仮の範囲（#393）（-2〜2、中立0）で並べて返す"],
  "引数": {},
  "戻り値": { "schema": "GenomeV1 の定義" },
  "補足": ["範囲と中立値は仮の値（Issue #393）"]
}
*/
GenomeSchema default_schema();

/*
{
  "責務": { "decode": "Genome を表現型（名前付きの評価重み）へ変換する。Genotype と Phenotype を分離する" },
  "処理": ["遺伝子数の一致を検査する", "各遺伝子を範囲内に収めて名前付き表へ写す"],
  "引数": { "schema": "GenomeV1 の定義", "genome": "遺伝子型" },
  "戻り値": { "config": "表現型" },
  "エラー": { "std::invalid_argument": "遺伝子数が schema と一致しない、または schema が空" }
}
*/
DecodedConfig decode(const GenomeSchema& schema, const Genome& genome);

/*
{
  "責務": { "initialize": "乱数で範囲内に一様に初期化した第0世代を作る（mostly random）" },
  "処理": ["設定を検証する", "個体数分の Genome を一様乱数で作り、系譜なしの個体として archive に登録する"],
  "引数": { "schema": "GenomeV1 の定義", "config": "GA の設定" },
  "戻り値": { "state": "第0世代の状態（generation は 0）" },
  "エラー": { "std::invalid_argument": "設定または schema が不正" }
}
*/
GaState initialize(const GenomeSchema& schema, const GaConfig& config);

/*
{
  "責務": { "assign_fitness": "現世代の全個体に適応度を設定する（評価は呼び出し側の関数で行う）" },
  "処理": ["現世代の各個体の Genome を評価関数へ渡す", "結果を archive の個体へ書き込む"],
  "引数": { "state": "GA の状態", "evaluate": "Genome から適応度を返す決定的な関数（大きいほど良い）" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "評価関数が有限でない値を返した場合" }
}
*/
void assign_fitness(GaState& state, const std::function<double(const Genome&)>& evaluate);

/*
{
  "責務": { "step": "1世代進める（elitism・トーナメント淘汰・交叉・突然変異・次世代の生成）" },
  "処理": [
    "全個体の適応度が設定済みであることを検査する",
    "適応度の高い順（同点は ID の小さい方）に elite_count 個を次世代へ残す",
    "残りはトーナメント淘汰で父母を選び、交叉（確率 crossover_rate）と突然変異で子を作り、系譜つきで archive に登録する",
    "世代番号を1増やす"
  ],
  "引数": { "state": "GA の状態", "schema": "GenomeV1 の定義" },
  "戻り値": {},
  "エラー": { "std::logic_error": "未評価の個体がある場合", "std::invalid_argument": "schema が不正" }
}
*/
void step(GaState& state, const GenomeSchema& schema);

/*
{
  "責務": { "kinship": "2個体の近親度を、祖先集合（自分を含む）の Jaccard 係数で近似する（Issue #393 の Kinship の仮実装）" },
  "処理": ["2個体の祖先集合を archive の系譜から求める", "積集合の大きさ÷和集合の大きさを返す"],
  "引数": { "state": "GA の状態", "a・b": "個体ID" },
  "戻り値": { "value": "0以上1以下の近親度" },
  "エラー": { "std::out_of_range": "個体IDが存在しない場合" }
}
*/
double kinship(const GaState& state, std::uint64_t a, std::uint64_t b);

/*
{
  "責務": { "ancestor_set": "個体の祖先（自分を含む）の ID 集合を返す（系譜 DAG の走査）" },
  "処理": ["親の ID を辿って幅優先で集める"],
  "引数": { "state": "GA の状態", "id": "個体ID" },
  "戻り値": { "ids": "祖先の ID 集合（昇順）" },
  "エラー": { "std::out_of_range": "個体IDが存在しない場合" }
}
*/
std::vector<std::uint64_t> ancestor_set(const GaState& state, std::uint64_t id);

/*
{
  "責務": { "diversity": "現世代の遺伝的多様性（遺伝子ごとの分散・個体間距離）を計算する" },
  "処理": ["遺伝子ごとの分散を範囲の幅で割る", "個体間の正規化距離の平均を求める"],
  "引数": { "state": "GA の状態", "schema": "GenomeV1 の定義" },
  "戻り値": { "metrics": "多様性指標" },
  "エラー": { "std::invalid_argument": "schema と遺伝子数が一致しない場合" }
}
*/
DiversityMetrics diversity(const GaState& state, const GenomeSchema& schema);

/*
{
  "責務": { "serialize": "GA の状態をテキストのチェックポイントへ書き出す（乱数状態を含む）" },
  "処理": ["版・設定・世代・乱数状態・現世代・archive を固定の順で書く", "実数は max_digits10 桁で書き、読み戻しで同じ値になるようにする"],
  "引数": { "state": "GA の状態" },
  "戻り値": { "text": "チェックポイントの本文" },
  "エラー": {}
}
*/
std::string serialize(const GaState& state);

/*
{
  "責務": { "deserialize": "serialize の出力から GA の状態を復元する（中断からの再開に使う）" },
  "処理": ["版と遺伝子数を検査する", "設定・世代・乱数状態・現世代・archive を読む"],
  "引数": { "text": "チェックポイントの本文", "schema": "GenomeV1 の定義（遺伝子数の検査に使う）" },
  "戻り値": { "state": "復元した GA の状態" },
  "エラー": { "std::runtime_error": "版・形式・遺伝子数が一致しない、または読めない場合" }
}
*/
GaState deserialize(const std::string& text, const GenomeSchema& schema);

/*
{
  "責務": { "MatchRecord": "1局の結果（得点・反則数・異常終了）を表す。対局基盤に依存せず、呼び出し側が値を詰める" },
  "フィールド": {
    "score": "得点（勝ち1、引き分け0.5、負け0。0以上1以下）",
    "illegal_moves": "反則の回数",
    "crashed": "異常終了した場合 true"
  },
  "補足": ["対局基盤（#217・#206）との接続は後続段。Issue #393 の未実装欄を参照"]
}
*/
struct MatchRecord {
    double score = 0.0;
    std::uint32_t illegal_moves = 0;
    bool crashed = false;
};

/*
{
  "責務": { "FitnessPenalty": "適応度の減点の重みを表す（反則と異常終了）" },
  "フィールド": {
    "per_illegal_move": "反則1回あたりの減点（仮の値 #393）",
    "per_crash": "異常終了1回あたりの減点（仮の値 #393）"
  },
  "補足": ["数値は仮の値。実測後に定義する（Issue #393 の採用条件）"]
}
*/
struct FitnessPenalty {
    double per_illegal_move = 0.01;
    double per_crash = 0.5;
};

/*
{
  "責務": { "aggregate_fitness": "対局結果の列を1個体の適応度へ集約する（平均得点から反則・異常終了の1局あたりの平均減点を引く）" },
  "処理": [
    "結果が1件以上あり、得点が0以上1以下で、減点の重みが0以上の有限値か検査する",
    "得点の平均を求める",
    "反則減点と異常終了減点の1局あたりの平均を、得点の平均から引く"
  ],
  "引数": { "records": "対局結果の列", "penalty": "減点の重み" },
  "戻り値": { "fitness": "適応度（大きいほど良い）" },
  "エラー": { "std::invalid_argument": "結果が空、得点が範囲外、または減点の重みが不正な場合" }
}
*/
double aggregate_fitness(const std::vector<MatchRecord>& records, const FitnessPenalty& penalty);

/*
{
  "責務": { "is_genetic_collapse": "現世代の多様性が閾値を下回ったか（遺伝的崩壊の疑い）を判定する" },
  "処理": ["平均の個体間距離が min_mean_distance 未満なら崩壊の疑いありとする"],
  "引数": { "metrics": "多様性指標", "min_mean_distance": "許容する最小の平均個体間距離（0以上。仮の値 #393）" },
  "戻り値": { "collapsed": "崩壊の疑いがあれば true" },
  "エラー": { "std::invalid_argument": "閾値が負または有限でない場合" }
}
*/
bool is_genetic_collapse(const DiversityMetrics& metrics, double min_mean_distance);

/*
{
  "責務": { "ChampionRecord": "Champion に昇格した個体と、昇格した世代を表す" },
  "フィールド": {
    "id": "昇格した個体のID",
    "generation": "昇格した世代番号（昇格順に単調非減少であること）"
  }
}
*/
struct ChampionRecord {
    std::uint64_t id = 0;
    std::uint32_t generation = 0;
};

/*
{
  "責務": { "HallOfFathers": "歴代の重要な祖先（初代・最長在位・最多子孫・最大の有益な突然変異・現 Champion）を表す（GUI・研究用の記録）" },
  "フィールド": {
    "first_champion": "初代 Champion のID（Champion がいなければ未設定）",
    "current_champion": "現在の Champion のID（Champion がいなければ未設定）",
    "longest_champion": "最長在位の Champion のID（同点は先に在位した方。Champion がいなければ未設定）",
    "longest_reign": "最長在位の世代数（次の昇格までの世代数。最後の Champion は現世代まで）",
    "most_descendants_ancestor": "子孫数が最も多い個体のID（子孫が無ければ未設定。同点は ID の小さい方）",
    "descendant_count": "その個体の子孫数（自分を除く）",
    "largest_beneficial_mutation": "突然変異を持つ個体のうち、適応度の上昇（自分の適応度 − 両親の高い方の適応度）が最大の個体のID（正の上昇が無ければ未設定。同点は ID の小さい方）",
    "mutation_gain": "その適応度の上昇量"
  },
  "補足": [
    "最大の有益な突然変異は個体単位で近似する。どの遺伝子の突然変異が効いたかは区別しない",
    "在位・子孫数は系譜と昇格記録から求める。対局による検証（昇格判定）は別段（Issue #393 の未実装欄）"
  ]
}
*/
struct HallOfFathers {
    std::optional<std::uint64_t> first_champion{};
    std::optional<std::uint64_t> current_champion{};
    std::optional<std::uint64_t> longest_champion{};
    std::uint32_t longest_reign = 0;
    std::optional<std::uint64_t> most_descendants_ancestor{};
    std::size_t descendant_count = 0;
    std::optional<std::uint64_t> largest_beneficial_mutation{};
    double mutation_gain = 0.0;
};

/*
{
  "責務": { "build_hall_of_fathers": "Champion の昇格記録と系譜・適応度から、歴代の重要な祖先を求める" },
  "処理": [
    "Champion の列を検査する（個体IDが存在する、世代が現世代以下、昇格順に世代が減らない）",
    "初代と現在の Champion を列の先頭と末尾から取る",
    "各 Champion の在位世代数（次の昇格まで。最後は現世代まで）を求め、最長を選ぶ（同点は先）",
    "全個体の祖先を辿って子孫数を数え、最多の個体を選ぶ（同点は ID の小さい方）",
    "突然変異を持ち適応度が未設定でない個体について、両親の高い方からの上昇が最大の個体を選ぶ（正の上昇のみ）"
  ],
  "引数": { "state": "GA の状態", "champions": "Champion の昇格記録の列（昇格順）" },
  "戻り値": { "halls": "歴代の記録" },
  "エラー": { "std::invalid_argument": "Champion の個体IDが存在しない、世代が現世代を超える、または昇格世代が減る場合" }
}
*/
HallOfFathers build_hall_of_fathers(const GaState& state, const std::vector<ChampionRecord>& champions);

} // namespace kadoka::pure_ga
