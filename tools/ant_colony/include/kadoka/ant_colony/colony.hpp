#pragma once

#include "kadoka/ant_colony/genome.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::ant_colony {

// 世代の記録（Colony Generation Snapshot）の形式の版。 (#324)
inline constexpr std::string_view kSnapshotFormatVersion = "KADOKA_ANT_COLONY_SNAPSHOT";

/*
{
  "責務": { "Colony": "巣1つ（遺伝子・世代・親・系統・適応度）を保持する" },
  "フィールド": {
    "colony_id": "巣の識別子",
    "generation": "世代番号",
    "parent_ids": "親の巣の識別子（初期世代は空）",
    "lineage_id": "系統の識別子。親から引き継ぐ",
    "operations": "子を作った操作（copy_elite / crossover / mutation の組み合わせ）",
    "genome": "巣の遺伝子",
    "fitness": "適応度（colony_fitness の定義による）",
    "games": "適応度の計算に使った対局数"
  },
  "処理": ["値を保持する"],
  "補足": ["巣全体を1つの遺伝子型として扱う（Colony Genetics）。個体別の遺伝は v1 では行わない (#324)"]
}
*/
struct Colony {
    std::string colony_id{};
    std::uint32_t generation{0};
    std::vector<std::string> parent_ids{};
    std::string lineage_id{};
    std::string operations{};
    Genome genome{};
    double fitness{0.0};
    std::size_t games{0};
};

/*
{
  "責務": { "EvolutionConfig": "世代交代の強さと規模を保持する" },
  "フィールド": {
    "population": "1世代の巣の数",
    "elites": "次世代へそのまま残す巣の数",
    "tournament_size": "親選択のトーナメントの人数",
    "crossover_rate": "交叉を行う確率",
    "mutation_rate": "遺伝子ごとの突然変異の確率",
    "mutation_scale": "突然変異の大きさ（範囲に対する割合）",
    "hall_of_fame_capacity": "殿堂に残す巣の数"
  },
  "処理": ["値を保持する"],
  "補足": ["既定値はすべて v1 の仮の値。実測後に決める (#324)"]
}
*/
struct EvolutionConfig {
    std::size_t population{16};           // 仮の値 (#324)
    std::size_t elites{2};                // 仮の値 (#324)
    std::size_t tournament_size{3};       // 仮の値 (#324)
    double crossover_rate{0.5};           // 仮の値 (#324)
    double mutation_rate{0.1};            // 仮の値 (#324)
    double mutation_scale{0.1};           // 仮の値 (#324)
    std::size_t hall_of_fame_capacity{8}; // 仮の値 (#324)
};

/*
{
  "責務": { "FitnessConfig": "適応度の重みを保持する" },
  "フィールド": {
    "cost_weight": "平均の計算費用（正規化した tick）に掛ける重み",
    "robustness_weight": "対局結果の標準偏差に掛ける重み（seed 間の安定性）"
  },
  "処理": ["値を保持する"],
  "補足": ["補助的な手作りの将棋評価は入れない。結果と費用と安定性だけを使う (#324)"]
}
*/
struct FitnessConfig {
    double cost_weight{0.1};       // 仮の値 (#324)
    double robustness_weight{0.2}; // 仮の値 (#324)
};

/*
{
  "責務": { "colony_fitness": "対局の得点・費用・安定性から巣の適応度を計算する" },
  "処理": [
    "得点の平均を求める",
    "費用の平均に cost_weight を掛けて引く",
    "得点の標準偏差に robustness_weight を掛けて引く"
  ],
  "引数": {
    "scores": "対局ごとの得点 [0,1]（勝ち1、引き分け0.5、負け0）",
    "normalized_costs": "対局ごとの費用（使った tick を上限で割った値 [0,1]）",
    "config": "重み"
  },
  "戻り値": { "fitness": "適応度" },
  "エラー": { "std::invalid_argument": "得点が空、費用と長さが違う、または値が範囲外のとき" },
  "補足": ["得点と費用の並び順が変わっても結果は変わらない（反転 fixture で検査する）"]
}
*/
[[nodiscard]] double colony_fitness(const std::vector<double>& scores, const std::vector<double>& normalized_costs,
                                    const FitnessConfig& config);

/*
{
  "責務": { "initial_population": "seed から、範囲内の一様乱数で第0世代の巣を作る" },
  "処理": ["各巣の遺伝子を乱数で作る", "巣の識別子と系統の識別子を振る"],
  "引数": { "config": "世代交代の設定", "seed": "乱数の seed" },
  "戻り値": { "colonies": "第0世代の巣" },
  "補足": ["親は持たない。系統はそれぞれ独立に始まる"]
}
*/
[[nodiscard]] std::vector<Colony> initial_population(const EvolutionConfig& config, std::uint64_t seed);

/*
{
  "責務": { "next_generation": "適応度の高い親からエリートと子を作り、次世代を作る" },
  "処理": [
    "適応度の降順（同点は巣の識別子順）に並べる",
    "上位 elites をそのまま次世代へ残す（親を1つ記録する）",
    "残りはトーナメントで2親を選び、交叉と突然変異で子を作る",
    "子の系統は第1親から引き継ぐ"
  ],
  "引数": { "current": "現在の世代（fitness が入っていること）", "config": "設定", "seed": "乱数の seed" },
  "戻り値": { "colonies": "次世代の巣。世代番号は1増える" },
  "エラー": { "std::invalid_argument": "現在の世代が空、または elites が population を超えるとき" },
  "補足": ["同じ入力と seed なら同じ次世代になる"]
}
*/
[[nodiscard]] std::vector<Colony> next_generation(const std::vector<Colony>& current, const EvolutionConfig& config,
                                                  std::uint64_t seed);

/*
{
  "責務": { "validate_lineage": "巣の集合の親子関係が、世代の順に並ぶ有向非巡回であるかを検査する" },
  "処理": [
    "巣の識別子の重複を確かめる",
    "親が同じ集合に存在するかを確かめる",
    "親の世代が子より小さいことを確かめる（巡回を防ぐ）",
    "親が自分自身でないことを確かめる"
  ],
  "引数": { "colonies": "検査する巣の集合" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "重複・存在しない親・世代の逆転・自己参照があるとき" }
}
*/
void validate_lineage(const std::vector<Colony>& colonies);

/*
{
  "責務": { "HallOfFame": "過去の強い巣を保存し、新しい巣が過去の巣に勝つかを確かめる殿堂" },
  "フィールド": {
    "capacity_": "保存する巣の上限",
    "entries_": "適応度の高い順に並んだ殿堂の巣"
  },
  "処理": ["適応度順に保存し、上限を超えたら最も低いものを捨てる", "候補と殿堂の巣との平均得点で判定する"],
  "補足": ["殿堂の巣は遺伝子の写しを持つ。元の世代が変わっても影響されない"]
}
*/
class HallOfFame {
  public:
    struct Entry {
        std::string colony_id{};
        std::uint32_t generation{0};
        double fitness{0.0};
        Genome genome{};
    };

    // 責務: 上限を決めて空の殿堂を作る
    // 引数: capacity は保存する巣の数（1以上）
    // エラー: capacity が0のとき std::invalid_argument
    explicit HallOfFame(std::size_t capacity);

    // 責務: 巣を殿堂へ入れる（上限を超える場合は最も低いものを捨てる）
    // 引数: colony は候補
    // 副作用: entries_ を更新する
    void offer(const Colony& colony);

    // 責務: 候補が殿堂の巣に対して平均で負けないかを確かめる
    // 引数: candidate は候補の遺伝子, head_to_head は (候補, 殿堂の巣) の得点 [0,1] を返す関数
    // 戻り値: 平均得点が 0.5 以上なら true。殿堂が空なら true
    [[nodiscard]] bool challenge(const Genome& candidate,
                                 const std::function<double(const Genome&, const Genome&)>& head_to_head) const;

    // 責務: 殿堂の巣を適応度の高い順に返す
    [[nodiscard]] const std::vector<Entry>& entries() const noexcept {
        return entries_;
    }

  private:
    std::size_t capacity_{1};
    std::vector<Entry> entries_{};
};

/*
{
  "責務": { "GenerationSnapshot": "1つの巣の世代記録（系統・版・適応度・seed）を保持する" },
  "フィールド": {
    "colony_id": "巣の識別子",
    "generation": "世代番号",
    "parent_ids": "親の巣の識別子",
    "lineage_id": "系統の識別子",
    "operations": "子を作った操作（交叉・突然変異の記録）",
    "genome_version": "遺伝子の形式の版",
    "genome_hash": "遺伝子の正規形のハッシュ（16桁の16進）",
    "physics_engine_version": "物理世界の版",
    "environment_encoder_version": "環境符号化の版",
    "population_size": "その世代の巣の数",
    "ant_count": "アリの数",
    "training_opponents": "学習時の対戦相手の識別子",
    "fitness": "適応度",
    "seed_set": "評価に使った seed",
    "genome": "遺伝子"
  },
  "処理": ["値を保持する"],
  "補足": ["checkpoint ではなく、この記録を第一級の成果物とする (#324)"]
}
*/
struct GenerationSnapshot {
    std::string colony_id{};
    std::uint32_t generation{0};
    std::vector<std::string> parent_ids{};
    std::string lineage_id{};
    std::string operations{};
    std::string genome_version{};
    std::string genome_hash{};
    std::string physics_engine_version{};
    std::string environment_encoder_version{};
    std::size_t population_size{0};
    std::size_t ant_count{0};
    std::vector<std::string> training_opponents{};
    double fitness{0.0};
    std::vector<std::uint64_t> seed_set{};
    Genome genome{};
};

// 責務: 巣と評価の条件から世代記録を作る
// 引数: colony は巣, population_size は世代の巣の数, opponents は対戦相手, seeds は評価に使った seed
// 戻り値: 世代記録（版と遺伝子のハッシュを埋める）
[[nodiscard]] GenerationSnapshot make_snapshot(const Colony& colony, std::size_t population_size,
                                               const std::vector<std::string>& opponents,
                                               const std::vector<std::uint64_t>& seeds);

/*
{
  "責務": { "serialize_snapshot": "世代記録を、タブ区切りのUTF-8テキストにする" },
  "処理": ["ヘッダー行に形式名と版を書く", "項目を固定の順で1行ずつ書く", "数値は往復できる桁数で書く"],
  "引数": { "snapshot": "書き出す世代記録" },
  "戻り値": { "text": "形式どおりのテキスト" },
  "エラー": { "std::invalid_argument": "文字列にタブや改行が含まれるとき" }
}
*/
[[nodiscard]] std::string serialize_snapshot(const GenerationSnapshot& snapshot);

/*
{
  "責務": { "parse_snapshot": "テキストから世代記録を読み、版・ハッシュ・個体数の整合を検査する" },
  "処理": [
    "ヘッダーの形式名と版を確かめる",
    "項目の順と個数を確かめる",
    "遺伝子の範囲と、遺伝子のハッシュを確かめる",
    "ant_count が遺伝子と一致し、親が自分自身でないことを確かめる"
  ],
  "引数": { "text": "読み込むテキスト" },
  "戻り値": { "snapshot": "検査済みの世代記録" },
  "エラー": { "std::invalid_argument": "形式・版・ハッシュ・範囲・整合のどれかが不正なとき" }
}
*/
[[nodiscard]] GenerationSnapshot parse_snapshot(const std::string& text);

} // namespace kadoka::ant_colony
