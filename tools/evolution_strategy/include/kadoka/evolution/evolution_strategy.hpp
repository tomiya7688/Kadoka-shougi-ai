#pragma once

/*
{
  "責務": "微分できないAI構成の数値を、進化戦略（対角共分散の Evolution Strategies）で最適化する純粋アルゴリズムを提供する。構成の評価（対局）と Core への接続は含まず、評価は呼び出し側の関数で与える",
  "依存": ["標準ライブラリのみ"],
  "補足": ["対局評価と Core 接続は未実装（依存: 対局評価 / Core。Issue #249）"]
}
*/

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace kadoka::evolution {

/*
{
  "責務": { "EsConfig": "進化戦略の設定（乱数seed・集団サイズ・親の数・世代数・初期の広がり・下限・分散の学習率）を保持する" },
  "フィールド": {
    "seed": "集団生成に使う乱数seed。同じseedと同じ適応度なら結果は同じになる",
    "population_size": "1世代で生成する候補の数。1以上",
    "parent_count": "適応度の上位から平均と分散の更新に使う親の数。1以上 population_size 以下",
    "generations": "世代数の上限。0なら世代を回さず初期状態を返す",
    "initial_sigma": "初期の標準偏差（全次元共通）。0より大きい",
    "min_sigma": "更新後の標準偏差の下限。これより小さくならないよう分散を底上げする。0より大きい",
    "variance_learning_rate": "分散の更新で新しい標本分散を混ぜる割合。0より大きく1以下"
  },
  "補足": [
    "既定値は population_size 16、parent_count 4、generations 32、initial_sigma 0.3、min_sigma 1e-3、variance_learning_rate 0.3 で、Simulated Annealing（#484）と同じ桁に合わせた。Issue #249 で確定する値ではなく、対局評価の実装時に確定する（#249）",
    "学習率 1 は分散を直前の世代の標本分散で置き換える。0 は分散を更新しない"
  ]
}
*/
struct EsConfig {
    std::uint64_t seed = 0;
    std::size_t population_size = 16;
    std::size_t parent_count = 4;
    std::size_t generations = 32;
    double initial_sigma = 0.3;
    double min_sigma = 1e-3;
    double variance_learning_rate = 0.3;
};

/*
{
  "責務": { "EsState": "1世代分の探索分布（平均・次元ごとの分散・完了した世代数）を保持する" },
  "フィールド": {
    "mean": "探索分布の中心。次元数と同じ長さ",
    "variance": "次元ごとの分散。mean と同じ長さで、すべて min_sigma の2乗以上",
    "generation": "更新を完了した世代数"
  }
}
*/
struct EsState {
    std::vector<double> mean{};
    std::vector<double> variance{};
    std::size_t generation = 0;
};

/*
{
  "責務": { "FitnessFunction": "構成の数値（次元ごとの値）を受け取り、適応度（大きいほど良い）を返す関数" },
  "引数": { "genes": "候補の次元ごとの値。次元数と同じ長さ" },
  "戻り値": { "fitness": "適応度。評価予算を使い切った場合は std::nullopt を返して最適化を止めさせる" },
  "副作用": ["評価関数の内部状態は変わり得る"],
  "補足": ["有限でない適応度は std::invalid_argument になる。対局評価や robustness・diversity の合成は呼び出し側が行う"]
}
*/
using FitnessFunction = std::function<std::optional<double>(const std::vector<double>& genes)>;

/*
{
  "責務": { "StopReason": "最適化が止まった理由を表す" },
  "値": {
    "GenerationLimit": "世代数の上限に達した",
    "BudgetExhausted": "適応度関数が予算切れ（nullopt）を返したため、その世代の更新を行わずに止めた"
  }
}
*/
enum class StopReason : std::uint8_t {
    GenerationLimit,
    BudgetExhausted,
};

/*
{
  "責務": { "EsResult": "進化戦略の結果（最良候補・評価の回数・世代ごとの最良の記録・最終分布・停止理由）を保持する" },
  "フィールド": {
    "best_genes": "評価した候補のうち適応度が最も高い候補（同点は先に評価した方）。1つも評価できなければ空",
    "best_fitness": "best_genes の適応度。best_genes が空なら0",
    "generations": "分布の更新を完了した世代数",
    "evaluations": "適応度関数を呼んで得た評価の数（予算切れで nullopt を返した1回を含む）",
    "best_history": "各世代の完了時点までの最良適応度の列。値は減らず、単調に増加または据え置きになる",
    "final_state": "最後の分布（平均・分散・世代数）",
    "stop": "停止理由"
  }
}
*/
struct EsResult {
    std::optional<std::vector<double>> best_genes{};
    double best_fitness = 0.0;
    std::size_t generations = 0;
    std::size_t evaluations = 0;
    std::vector<double> best_history{};
    EsState final_state{};
    StopReason stop = StopReason::GenerationLimit;
};

/*
{
  "責務": { "make_initial_state": "初期の平均から、初期の標準偏差で揃えた分布を作る" },
  "処理": [
    "設定の不正を検査する",
    "平均の次元が1以上で有限な値だけか検査する",
    "分散を initial_sigma の2乗で次元ごとに揃える（min_sigma の2乗未満なら底上げする）",
    "世代数0の状態を返す"
  ],
  "引数": {
    "initial_mean": "探索分布の初期の中心（次元数を決める）",
    "config": "進化戦略の設定"
  },
  "戻り値": { "state": "世代0の初期分布" },
  "副作用": [],
  "エラー": {
    "std::invalid_argument": "設定が範囲外、initial_mean が空、または有限でない値を含む時"
  },
  "補足": ["設定の検査は sample_population・update_distribution でも同じ条件で行う"]
}
*/
[[nodiscard]] EsState make_initial_state(const std::vector<double>& initial_mean, const EsConfig& config);

/*
{
  "責務": { "sample_population": "現在の分布から、世代ごとに決まる乱数で population_size 個の候補を生成する" },
  "処理": [
    "seed と現在の世代数から、その世代専用の乱数seedを作る（splitmix64）",
    "次元ごとに標準正規の乱数を Box-Muller 法で作る（実装系による分布の差を避けるため一様乱数から作る）",
    "候補 = mean + sqrt(variance) * z を全次元で作り、population_size 個並べる"
  ],
  "引数": {
    "state": "現在の分布",
    "config": "進化戦略の設定"
  },
  "戻り値": { "population": "候補の列。各候補は次元数と同じ長さ" },
  "副作用": [],
  "エラー": {
    "std::invalid_argument": "設定が範囲外、または state の次元が揃っていない時"
  },
  "補足": ["同じ state と同じ config なら同じ候補列になる"]
}
*/
[[nodiscard]] std::vector<std::vector<double>> sample_population(const EsState& state, const EsConfig& config);

/*
{
  "責務": { "rank_by_fitness": "適応度の大きい順に候補の番号を並べる" },
  "処理": [
    "適応度が有限かを検査する",
    "番号の列を作り、適応度の大きい順に安定ソートする（同点は番号の小さい方を先にする）"
  ],
  "引数": { "fitness": "候補ごとの適応度（番号順）" },
  "戻り値": { "ranking": "適応度の大きい順に並べた候補番号の列。fitness と同じ長さ" },
  "副作用": [],
  "エラー": {
    "std::invalid_argument": "適応度に有限でない値を含む時"
  },
  "補足": ["同点を番号順にするので、同じ入力からは同じ順位になる"]
}
*/
[[nodiscard]] std::vector<std::size_t> rank_by_fitness(const std::vector<double>& fitness);

/*
{
  "責務": { "update_distribution": "適応度の上位の候補から、平均と次元ごとの分散を標準的な進化戦略の式で更新する" },
  "処理": [
    "設定と候補・適応度の長さ、次元数を検査する",
    "rank_by_fitness で順位を求め、上位 parent_count 個に対数的に減る重み（ln(μ+1/2) - ln(i)、和が1になるよう正規化）を付ける",
    "新しい平均 = 重み付き和で、上位の候補の平均を取る",
    "分散 = (1 - 学習率) * 旧分散 + 学習率 * 重み付き和の (候補 - 旧平均)^2 で更新し、min_sigma の2乗で底上げする",
    "世代数を1増やす"
  ],
  "引数": {
    "state": "更新前の分布",
    "config": "進化戦略の設定",
    "population": "sample_population が返した候補の列",
    "fitness": "候補ごとの適応度（population と同じ順）"
  },
  "戻り値": { "state": "更新後の分布" },
  "副作用": [],
  "エラー": {
    "std::invalid_argument": "設定が範囲外、population と fitness の長さが違う、候補の次元が揃わない、または適応度が有限でない時"
  },
  "補足": ["候補数が parent_count より少なければ、全候補を親にする"]
}
*/
[[nodiscard]] EsState update_distribution(const EsState& state, const EsConfig& config,
                                          const std::vector<std::vector<double>>& population,
                                          const std::vector<double>& fitness);

/*
{
  "責務": { "run_evolution_strategy": "初期の平均から出発し、世代ごとに候補を生成・評価・更新して、適応度の最も高い構成を返す" },
  "処理": [
    "make_initial_state で初期分布を作る",
    "世代数の上限まで次を繰り返す: sample_population で候補を作り、候補を順に適応度関数で評価する",
    "評価が nullopt を返したら、その世代の更新を行わず BudgetExhausted で止める",
    "全候補を評価したら update_distribution で分布を更新し、最良の記録を世代ごとに残す"
  ],
  "引数": {
    "initial_mean": "探索分布の初期の中心",
    "config": "進化戦略の設定",
    "fitness": "構成の適応度を返す関数"
  },
  "戻り値": { "result": "最良候補・評価の回数・世代ごとの最良の記録・最終分布・停止理由" },
  "副作用": ["適応度関数を候補ごとに1回呼ぶ（予算切れの1回を除く）"],
  "エラー": {
    "std::invalid_argument": "make_initial_state と同じ条件、または適応度が有限でない時"
  },
  "補足": [
    "generations が0なら評価せず GenerationLimit で止める",
    "適応度関数は同じ候補に同じ値を返すこと。同じ候補の再評価は行わない前提で呼び出し側が管理する"
  ]
}
*/
[[nodiscard]] EsResult run_evolution_strategy(const std::vector<double>& initial_mean, const EsConfig& config,
                                              const FitnessFunction& fitness);

} // namespace kadoka::evolution
