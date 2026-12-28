#pragma once

// {
//   責務: [標準CMA-ES（共分散行列適応進化戦略）を、対局評価とは独立した純粋な最適化器として提供する],
//   依存: [標準ライブラリのみ]
// }

#include <cstddef>
#include <cstdint>
#include <random>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::pure_cma_es {

// 保存形式（チェックポイント）のバージョン。形式を変えたら上げる。
inline constexpr std::uint32_t kCheckpointSchemaVersion = 1;

/*
{
  "責務": { "CmaEsConfig": "CMA-ESの初期平均・初期step size・乱数seedを保持する" },
  "フィールド": {
    "initial_mean": "初期平均（特徴重みの基準値）。空でなく、全要素が有限であること",
    "sigma": "初期step size。0より大きく有限であること（既定 0.1）",
    "seed": "乱数seed。同じseedと同じ評価なら同じ候補列になる"
  },
  "補足": [
    "世代あたりの候補数 lambda は 4 + floor(3 ln d) で決まり、設定しない（d は次元数）",
    "値の初期設定（既定 0.1 など）は仮の値。Issue #486 の実装仕様 v1 に従う"
  ]
}
*/
struct CmaEsConfig {
    std::vector<double> initial_mean{};
    double sigma = 0.1;
    std::uint64_t seed = 1;
};

/*
{
  "責務": { "CmaEsOptimizer": "標準CMA-ESの平均・共分散・step size・経路を世代ごとに更新し、候補の標本抽出と更新を行う" },
  "処理": [
    "ask で平均・共分散・step size から候補を標本抽出する",
    "tell で評価値の高い上位 mu 個から平均・経路・共分散・step size を更新する",
    "serialize と deserialize で状態（平均・共分散・step size・経路・乱数・世代）を保存・復元する"
  ],
  "フィールド": {
    "dimension_": "次元数 d（特徴重みの個数）",
    "lambda_・mu_": "候補数と、更新に使う上位候補数（mu = floor(lambda / 2)）",
    "generation_": "完了した世代数",
    "sigma_": "step size",
    "mean_・covariance_": "平均と共分散行列（行優先の d×d）",
    "ps_・pc_": "step size 用・共分散用の進化経路",
    "eigen_vectors_・eigen_values_": "共分散行列の固有分解（標本抽出と C^(-1/2) に使う）",
    "rng_": "乱数生成器（標準の mt19937_64）"
  },
  "補足": [
    "評価値は大きいほど良い（対局スコアを想定）。同点は候補の番号が小さい方を優先する",
    "候補の評価は呼び出し側が行う（対局評価は本クラスの責務ではない）",
    "固有分解は Jacobi 法。固有値は 1e-12 未満に切り上げる（退化防止）"
  ]
}
*/
class CmaEsOptimizer {
  public:
    /* {
      "責務": { "CmaEsOptimizer": "設定から初期状態（平均・単位共分散・経路0）を作る" },
      "処理": ["設定を検証する", "平均・step size・共分散（単位行列）・乱数を初期化する", "固有分解を計算する"],
      "引数": { "config": "初期平均・step size・seed" },
      "戻り値": { "optimizer": "最適化器" },
      "エラー": { "std::invalid_argument": "初期平均が空・非有限、またはstep sizeが0以下・非有限" }
    } */
    explicit CmaEsOptimizer(const CmaEsConfig& config);

    /* {
      "責務": { "ask": "現在の分布から lambda 個の候補を標本抽出する" },
      "処理": [
        "標準正規乱数 z（d 次元）を lambda 個作る（Box-Muller）",
        "候補 x = m + sigma * B * (D * z) を作る"
      ],
      "戻り値": { "candidates": "lambda 個の候補（各 d 次元）" },
      "副作用": { "乱数": "乱数生成器の状態が進む" },
      "エラー": { "なし": "" }
    } */
    [[nodiscard]] std::vector<std::vector<double>> ask();

    /* {
      "責務": { "tell": "候補とその評価値から分布を1世代分更新する" },
      "処理": [
        "評価値の高い順に候補を並べる（同点は番号順）",
        "上位 mu 個の重み付き平均で平均を更新する",
        "step size 経路と共分散経路を更新する",
        "共分散行列を更新して対称化し、固有分解し直す",
        "step size を更新し、世代数を1つ増やす"
      ],
      "引数": {
        "candidates": "ask が返した lambda 個の候補（各 d 次元）",
        "fitness": "候補ごとの評価値（大きいほど良い、有限値）"
      },
      "副作用": { "状態": "平均・共分散・step size・経路・世代を更新する" },
      "エラー": {
        "std::invalid_argument": "候補数・評価値の個数・次元が合わない、または評価値が有限でない"
      }
    } */
    void tell(const std::vector<std::vector<double>>& candidates, const std::vector<double>& fitness);

    // {
    //   責務: [dimension: 次元数 d を返す],
    //   戻り値: [dimension: 特徴重みの個数],
    //   副作用: [なし]
    // }
    [[nodiscard]] std::size_t dimension() const noexcept;

    // {
    //   責務: [lambda: 世代あたりの候補数を返す],
    //   戻り値: [lambda: 4 + floor(3 ln d)],
    //   副作用: [なし]
    // }
    [[nodiscard]] std::size_t lambda() const noexcept;

    // {
    //   責務: [mu: 更新に使う上位候補数を返す],
    //   戻り値: [mu: floor(lambda / 2)],
    //   副作用: [なし]
    // }
    [[nodiscard]] std::size_t mu() const noexcept;

    // {
    //   責務: [generation: 完了した世代数を返す],
    //   戻り値: [generation: tell を成功させた回数],
    //   副作用: [なし]
    // }
    [[nodiscard]] std::uint64_t generation() const noexcept;

    // {
    //   責務: [sigma: 現在の step size を返す],
    //   戻り値: [sigma: step size],
    //   副作用: [なし]
    // }
    [[nodiscard]] double sigma() const noexcept;

    // {
    //   責務: [mean: 現在の平均を参照で返す],
    //   戻り値: [mean: d 次元の平均],
    //   副作用: [なし]
    // }
    [[nodiscard]] const std::vector<double>& mean() const noexcept;

    // {
    //   責務: [covariance: 現在の共分散行列を参照で返す],
    //   戻り値: [covariance: 行優先の d×d 行列],
    //   副作用: [なし]
    // }
    [[nodiscard]] const std::vector<double>& covariance() const noexcept;

    /* {
      "責務": { "serialize": "平均・共分散・step size・経路・乱数・世代をバージョン付きテキストにする" },
      "処理": ["ヘッダ行と各項目を1行ずつ書く", "実数は17桁で書き、復元時に同じ値になるようにする"],
      "戻り値": { "text": "チェックポイントの本文" },
      "副作用": { "なし": "" },
      "エラー": { "なし": "" }
    } */
    [[nodiscard]] std::string serialize() const;

    /* {
      "責務": { "deserialize": "serialize の本文から最適化器の状態を復元する" },
      "処理": [
        "ヘッダのバージョンを確かめる",
        "各項目を読み、次元・個数を検証する",
        "固有分解を計算し直す"
      ],
      "引数": { "text": "serialize が返した本文" },
      "戻り値": { "optimizer": "復元した最適化器（続きの ask/tell は保存時と同じ結果になる）" },
      "エラー": { "std::invalid_argument": "ヘッダ・バージョン・項目・数値・次元が不正" }
    } */
    [[nodiscard]] static CmaEsOptimizer deserialize(std::string_view text);

  private:
    // {
    //   責務: [CmaEsOptimizer: 復元用に全状態を受け取って作る（外部からは deserialize を使う）],
    //   引数: [dimension: 次元数] [sigma: step size] [generation: 世代数] [mean: 平均] [covariance: 共分散] [ps: step size 経路] [pc: 共分散経路] [rng: 乱数の状態]
    // }
    CmaEsOptimizer(std::size_t dimension, double sigma, std::uint64_t generation, std::vector<double> mean,
                   std::vector<double> covariance, std::vector<double> ps, std::vector<double> pc, std::mt19937_64 rng);

    // {
    //   責務: [recompute_eigen: 共分散行列の固有分解を計算し直し、対称化する],
    //   処理: ["共分散を対称化する" "Jacobi 法で固有値・固有ベクトルを求める" "固有値を1e-12未満なら1e-12にする"],
    //   副作用: [eigen_values_・eigen_vectors_を書き換える]
    // }
    void recompute_eigen();

    std::size_t dimension_{0};
    std::size_t lambda_{0};
    std::size_t mu_{0};
    std::uint64_t generation_{0};
    double sigma_{0.0};
    std::vector<double> mean_{};
    std::vector<double> covariance_{};
    std::vector<double> ps_{};
    std::vector<double> pc_{};
    std::vector<double> eigen_values_{};
    std::vector<double> eigen_vectors_{};
    std::vector<double> recombination_weights_{};
    double mueff_{0.0};
    double cc_{0.0};
    double cs_{0.0};
    double c1_{0.0};
    double cmu_{0.0};
    double damps_{0.0};
    double chi_n_{0.0};
    std::mt19937_64 rng_{};
};

} // namespace kadoka::pure_cma_es
