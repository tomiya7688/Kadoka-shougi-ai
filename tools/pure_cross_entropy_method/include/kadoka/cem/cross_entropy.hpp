#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace kadoka::shogi::cem {

/*
{
  "責務": { "CrossEntropyConfig": "交差エントロピー法の標本数・精鋭率・平滑化・探索下限・反復上限と乱数の種を保持する" },
  "フィールド": {
    "seed": "乱数の種。同じ値なら同じ標本列になる（暫定 preset、#487）",
    "samples_per_iteration": "1 反復で分布から引く標本数。既定は 64（暫定 preset、#487）",
    "elite_fraction": "標本のうち上位として精鋭にする割合。既定は 0.2（上位 20%、暫定 preset、#487）",
    "smoothing": "分布の更新を旧分布の重みで行う係数 α。p ← α p + (1 - α) 精鋭頻度。既定は 0.7（暫定 preset、#487）",
    "exploration_floor": "各候補手の最小確率（探索下限）。全候補に付与して再正規化する。既定は 0.001（暫定 preset、#487）",
    "max_iterations": "反復の上限。試行が全て重複でも必ずここで止まるための上限（暫定 preset、#487）",
    "adapt_distribution": "true なら精鋭で分布を更新する。false なら一様な標本のまま（uniform sampling の対照群、#487）"
  },
  "補足": [
    "精鋭数は max(1, floor(samples_per_iteration * elite_fraction)) で決める",
    "暫定 preset の値は設定と一緒に search_config_hash へ記録する（#487）"
  ]
}
*/
struct CrossEntropyConfig {
    std::uint64_t seed{1};
    std::size_t samples_per_iteration{64};
    double elite_fraction{0.2};
    double smoothing{0.7};
    double exploration_floor{0.001};
    std::uint32_t max_iterations{50};
    bool adapt_distribution{true};
};

/*
{
  "責務": { "validate_cross_entropy_config": "設定の値が交差エントロピー法として有効かを確かめる" },
  "処理": [
    "標本数と反復上限は 1 以上、精鋭率は (0,1]、平滑化は [0,1]、探索下限は 0 以上であることを確かめる",
    "候補数 arm_count と探索下限の積が 1 未満であることを確かめる（下限を付けても確率の和が 1 になるため）"
  ],
  "引数": {
    "config": "確かめる設定",
    "arm_count": "候補手の数"
  },
  "戻り値": { "valid": "有効なら空、無効なら理由の文字列" }
}
*/
[[nodiscard]] std::optional<std::string> validate_cross_entropy_config(const CrossEntropyConfig& config,
                                                                       std::size_t arm_count);

/*
{
  "責務": { "elite_count_of": "設定から 1 反復の精鋭数を求める" },
  "処理": ["samples_per_iteration に elite_fraction を掛けて切り捨て、1 未満なら 1 にする"],
  "引数": { "config": "交差エントロピー法の設定" },
  "戻り値": { "count": "精鋭数。1 以上 samples_per_iteration 以下" }
}
*/
[[nodiscard]] std::size_t elite_count_of(const CrossEntropyConfig& config);

/*
{
  "責務": { "CrossEntropySampler": "候補手の上の categorical 分布を保持し、標本を引き、精鋭の頻度で分布を更新する" },
  "処理": [
    "初期分布は一様。確率の和は常に 1 で、各候補は探索下限以上",
    "draw_arm は累積分布の逆関数で候補を 1 つ引く",
    "update_from_elites は p ← α p + (1 - α) 頻度 の後に探索下限を混ぜる"
  ],
  "フィールド": {
    "arm_count_": "候補手の数",
    "config_": "交差エントロピー法の設定",
    "probabilities_": "候補ごとの確率。和は 1",
    "engine_": "標本に使う 64 bit 乱数列（std::mt19937_64。処理系依存の分布を使わず決定性を保つ）"
  },
  "補足": [
    "分布を変えるのは update_from_elites だけ。draw_arm は乱数列だけを進める",
    "adapt_distribution が false の時は update_from_elites が何もしない（uniform sampling）"
  ]
}
*/
class CrossEntropySampler {
  public:
    /*
    {
      "責務": { "CrossEntropySampler": "候補数と設定を受けて、一様分布の標本器を作る" },
      "引数": {
        "arm_count": "候補手の数。1 以上",
        "config": "交差エントロピー法の設定。validate_cross_entropy_config が通ること"
      },
      "副作用": { "状態": "分布を一様にし、乱数列を seed で初期化する" },
      "エラー": { "std::invalid_argument": "候補数が 0、または設定が無効なとき" }
    }
    */
    CrossEntropySampler(std::size_t arm_count, const CrossEntropyConfig& config);

    /*
    {
      "責務": { "arm_count": "候補手の数を返す" },
      "戻り値": { "count": "候補手の数" }
    }
    */
    [[nodiscard]] std::size_t arm_count() const noexcept;

    /*
    {
      "責務": { "probabilities": "現在の分布を読み取り専用で返す" },
      "戻り値": { "probabilities": "候補ごとの確率。和は 1、各要素は探索下限以上" }
    }
    */
    [[nodiscard]] const std::vector<double>& probabilities() const noexcept;

    /*
    {
      "責務": { "draw_arm": "現在の分布から候補を 1 つ引く" },
      "処理": ["[0,1) の一様乱数 u を作り、累積確率が u を超える最初の候補を返す。丸めで超えなければ最後の候補"],
      "戻り値": { "arm": "引かれた候補の添字" },
      "副作用": { "状態": "乱数列を 1 つ進める。分布は変えない" }
    }
    */
    [[nodiscard]] std::size_t draw_arm();

    /*
    {
      "責務": { "update_from_elites": "精鋭の候補の頻度で分布を更新する" },
      "処理": [
        "精鋭の各候補の頻度 f_i（精鋭数で割った個数）を作る",
        "p_i ← α p_i + (1 - α) f_i を計算する",
        "探索下限 ε を (1 - n ε) 倍と ε の混合で付け、和を 1 に保つ"
      ],
      "引数": { "elite_arms": "精鋭の標本の候補添字（重複を含む。個数は精鋭数）" },
      "副作用": { "状態": "probabilities を変える。adapt_distribution が false なら何もしない" },
      "エラー": { "std::out_of_range": "精鋭の添字が候補数以上のとき", "std::invalid_argument": "精鋭が空のとき" }
    }
    */
    void update_from_elites(const std::vector<std::size_t>& elite_arms);

    /*
    {
      "責務": { "config": "設定を読み取り専用で返す" },
      "戻り値": { "config": "交差エントロピー法の設定への参照" }
    }
    */
    [[nodiscard]] const CrossEntropyConfig& config() const noexcept;

  private:
    /*
    {
      "責務": { "next_unit": "[0,1) の一様乱数を返す" },
      "処理": ["64 bit 乱数の上位 53 bit を 2^-53 倍する"],
      "戻り値": { "value": "[0,1) の実数" },
      "副作用": { "状態": "乱数列を 1 つ進める" }
    }
    */
    [[nodiscard]] double next_unit();

    std::size_t arm_count_;
    CrossEntropyConfig config_;
    std::vector<double> probabilities_;
    std::mt19937_64 engine_;
};

/*
{
  "責務": { "StopReason": "交差エントロピー法の反復が止まった理由を表す" },
  "値": {
    "IterationLimit": "反復上限に達して終わった",
    "ScorerStopped": "評価関数が空を返したため止めた（予算切れ・中断・時間切れ）"
  }
}
*/
enum class CrossEntropyStop : std::uint8_t {
    IterationLimit,
    ScorerStopped,
};

/*
{
  "責務": { "CrossEntropyTrace": "1 反復の分布の推移（収束の記録）を保持する" },
  "フィールド": {
    "iteration": "反復の番号（0 から）",
    "best_score": "この反復の終わりまでに得た最良の評価値",
    "max_probability": "分布を更新した後の最大確率",
    "entropy": "分布を更新した後のエントロピー（単位は nat）"
  }
}
*/
struct CrossEntropyTrace {
    std::uint32_t iteration{0};
    int best_score{0};
    double max_probability{0.0};
    double entropy{0.0};
};

/*
{
  "責務": { "CrossEntropyResult": "交差エントロピー法の探索結果を保持する" },
  "フィールド": {
    "best_arm": "評価値が最大の候補（同値は添字が小さい方）。1 つも評価できなければ空",
    "best_score": "best_arm の評価値",
    "iterations": "実行した反復数",
    "samples": "引いた標本の総数",
    "evaluations": "評価関数を呼んで得た候補数（重複を除いた数）",
    "duplicate_trials": "既に評価済みの候補を引いた回数。計算量には数えない",
    "stop": "止まった理由",
    "final_probabilities": "最後の分布",
    "trace": "完了した反復ごとの分布の推移（打ち切られた反復は含まない）"
  }
}
*/
struct CrossEntropyResult {
    std::optional<std::size_t> best_arm{};
    int best_score{0};
    std::uint32_t iterations{0};
    std::uint64_t samples{0};
    std::uint64_t evaluations{0};
    std::uint64_t duplicate_trials{0};
    CrossEntropyStop stop{CrossEntropyStop::IterationLimit};
    std::vector<double> final_probabilities{};
    std::vector<CrossEntropyTrace> trace{};
};

/*
{
  "責務": { "ArmScorer": "候補手の評価を行う関数の型。評価値を返し、打ち切るなら空を返す" },
  "引数": { "arm": "評価する候補の添字" },
  "戻り値": { "score": "候補の評価値（根の手番から見た値）。予算切れ・中断なら空" }
}
*/
using ArmScorer = std::function<std::optional<int>(std::size_t arm)>;

/*
{
  "責務": { "run_cross_entropy": "交差エントロピー法の反復で候補を評価し、評価値最大の候補を返す" },
  "処理": [
    "分布から標本を samples_per_iteration 個引く",
    "未評価の候補だけ scorer で評価し、評価済みは結果を再利用して duplicate_trials を増やす",
    "評価値の高い順に精鋭を選び、分布を精鋭の頻度で更新する",
    "scorer が空を返したら、その評価を捨てて止める。反復上限でも止める"
  ],
  "引数": {
    "arm_count": "候補手の数。1 以上",
    "config": "交差エントロピー法の設定",
    "scorer": "候補の評価関数"
  },
  "戻り値": { "result": "最良の候補と統計" },
  "副作用": { "状態": "なし（分布は関数内の標本器で作り直す）" },
  "エラー": { "std::invalid_argument": "候補数が 0、または設定が無効なとき" },
  "補足": ["評価値の比較は同値のとき添字の小さい候補を優先し、決定性を保つ"]
}
*/
[[nodiscard]] CrossEntropyResult run_cross_entropy(std::size_t arm_count, const CrossEntropyConfig& config,
                                                   const ArmScorer& scorer);

} // namespace kadoka::shogi::cem
