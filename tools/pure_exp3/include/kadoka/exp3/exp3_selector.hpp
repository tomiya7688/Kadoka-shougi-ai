#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <vector>

namespace kadoka::shogi::exp3 {

// 探索混合 γ の暫定 preset。Issue #489 の実装仕様 v1 に従う。
inline constexpr double kDefaultGamma = 0.1; // 仮の値（#489）

/*
{
  "責務": { "Exp3Rng": "seed から決まる乱数列を作り、(0,1] の実数と添字を返す" },
  "処理": [
    "std::mt19937_64 の生成値の上位 53 bit から (0,1] の実数を作る",
    "添字は 64 bit 乱数を個数で割った余りで作る"
  ],
  "フィールド": { "engine_": "std::mt19937_64 の状態。同じ seed なら同じ列を返す" },
  "補足": [
    "std::uniform_real_distribution は処理系依存のため使わず、決定性を保つ（#489）",
    "(0,1] は 0 を含まないため、対数や確率の逆数の引数として安全に使える"
  ]
}
*/
class Exp3Rng {
  public:
    /*
    {
      "責務": { "Exp3Rng": "seed を受けて乱数列を初期化する" },
      "引数": { "seed": "乱数の種。同じ値なら同じ列になる" },
      "副作用": { "状態": "内部の mt19937_64 を seed で初期化する" }
    }
    */
    explicit Exp3Rng(std::uint64_t seed);

    /*
    {
      "責務": { "next_u64": "次の 64 bit の乱数を返す" },
      "戻り値": { "value": "一様な 64 bit 整数" },
      "副作用": { "状態": "内部の乱数列を 1 つ進める" }
    }
    */
    [[nodiscard]] std::uint64_t next_u64();

    /*
    {
      "責務": { "next_unit_open": "(0,1] の一様乱数を返す" },
      "処理": ["上位 53 bit に 1 を足し、2^-53 を掛ける"],
      "戻り値": { "value": "(0,1] の実数。0 は返さない" },
      "副作用": { "状態": "内部の乱数列を 1 つ進める" }
    }
    */
    [[nodiscard]] double next_unit_open();

    /*
    {
      "責務": { "next_index": "[0, count) の一様な添字を返す" },
      "引数": { "count": "添字の個数。0 は呼び出し側の不正" },
      "戻り値": { "index": "0 以上 count 未満の添字" },
      "副作用": { "状態": "内部の乱数列を 1 つ進める" },
      "エラー": { "std::invalid_argument": "count が 0 のとき" },
      "補足": ["剰余のため count が 2^64 に近い場合のわずかな偏りは許容する（#489）"]
    }
    */
    [[nodiscard]] std::size_t next_index(std::size_t count);

  private:
    std::mt19937_64 engine_;
};

/*
{
  "責務": { "Exp3Selector": "候補手ごとの対数重みと報酬統計を保持し、EXP3 の混合分布から候補を引き、重要度補正した報酬で重みを更新する" },
  "処理": [
    "確率は p_i = (1 - γ) softmax(logw)_i + γ / K で作り、logsumexp の最大値を引いて安定化する",
    "select_arm は p に従って候補を 1 つ引く。重みは変えない",
    "update は選ばれた候補だけ logw_i += γ * r / (K * p_i) で更新し、最大値を 0 に寄せる",
    "best_mean_arm は試行済みの候補のうち平均報酬が最大の添字を返す（最終選択の固定 preset）"
  ],
  "フィールド": {
    "arms_": "候補ごとの対数重み・報酬の合計・試行数。添字は候補の並びに対応する",
    "gamma_": "探索混合率 γ。(0,1] であること",
    "rng_": "候補の抽選に使う決定的な乱数列"
  },
  "補足": [
    "select_arm と update は交互に呼ぶ前提。update は直前に引いた候補の確率を現在の重みから再計算する",
    "報酬 r は [0,1] のため、1 回の更新幅は γ * r / (K p_i) <= r <= 1 に有界（p_i >= γ / K）",
    "最終選択は平均報酬（報酬の合計 / 試行数）の最大とし、未試行の候補は対象外（#489 の preset）"
  ]
}
*/
class Exp3Selector {
  public:
    /*
    {
      "責務": { "Exp3Selector": "候補数・seed・探索混合率を受けて選択器を作る" },
      "引数": {
        "arm_count": "候補手の数。1 以上であること",
        "seed": "乱数の種",
        "gamma": "探索混合率 γ。(0,1] であること。既定は暫定 preset（#489）"
      },
      "副作用": { "状態": "全候補の対数重みを 0 で初期化する" },
      "エラー": { "std::invalid_argument": "arm_count が 0、または γ が (0,1] の外・非有限のとき" }
    }
    */
    Exp3Selector(std::size_t arm_count, std::uint64_t seed, double gamma = kDefaultGamma);

    /*
    {
      "責務": { "probabilities": "全候補の混合確率を返す" },
      "処理": [
        "対数重みの最大値を引いて指数を取り、和で割る",
        "(1 - γ) を掛けて γ / K を足す"
      ],
      "戻り値": { "probabilities": "各候補の確率。和は 1、各要素は γ / K 以上" },
      "副作用": { "状態": "なし" }
    }
    */
    [[nodiscard]] std::vector<double> probabilities() const;

    /*
    {
      "責務": { "probability": "1 候補の混合確率を返す" },
      "引数": { "arm": "候補の添字" },
      "戻り値": { "probability": "候補の確率" },
      "副作用": { "状態": "なし" },
      "エラー": { "std::out_of_range": "arm が候補数以上のとき" }
    }
    */
    [[nodiscard]] double probability(std::size_t arm) const;

    /*
    {
      "責務": { "select_arm": "混合確率に従って候補を 1 つ引く" },
      "処理": ["(0,1] の一様乱数を取り、確率の累積和で候補を決める。丸め誤差で届かなければ末尾を選ぶ"],
      "戻り値": { "arm": "選ばれた候補の添字" },
      "副作用": { "状態": "乱数列を 1 つ進める。重みは変えない" }
    }
    */
    [[nodiscard]] std::size_t select_arm();

    /*
    {
      "責務": { "update": "選ばれた候補に報酬を 1 回与え、重要度補正で対数重みを更新する" },
      "処理": [
        "p を現在の重みから計算する",
        "logw_arm += γ * reward / (K * p) を加える",
        "報酬の合計と試行数を増やし、対数重みの最大値を 0 に寄せる"
      ],
      "引数": {
        "arm": "報酬を与える候補の添字",
        "reward": "根の手番から見た報酬。[0,1] の有限値"
      },
      "副作用": { "状態": "対象候補の対数重み・報酬の合計・試行数を変える" },
      "エラー": {
        "std::out_of_range": "arm が候補数以上のとき",
        "std::invalid_argument": "reward が [0,1] の外、または非有限のとき"
      }
    }
    */
    void update(std::size_t arm, double reward);

    /*
    {
      "責務": { "best_mean_arm": "試行済みの候補のうち平均報酬が最大の添字を返す" },
      "処理": [
        "trials が 1 以上の候補だけを対象にする",
        "平均報酬（報酬の合計 / 試行数）が最大の候補を返す（同値は小さい添字）"
      ],
      "戻り値": { "arm": "試行済み候補の添字。試行が無ければ空" },
      "副作用": { "状態": "なし" }
    }
    */
    [[nodiscard]] std::optional<std::size_t> best_mean_arm() const;

    /*
    {
      "責務": { "log_weight": "候補の対数重みを読み取り専用で返す" },
      "引数": { "arm": "候補の添字" },
      "戻り値": { "log_weight": "対数重み" },
      "エラー": { "std::out_of_range": "arm が候補数以上のとき" }
    }
    */
    [[nodiscard]] double log_weight(std::size_t arm) const;

    /*
    {
      "責務": { "mean_reward": "候補の平均報酬を返す" },
      "引数": { "arm": "候補の添字" },
      "戻り値": { "mean": "報酬の合計 / 試行数。未試行なら 0" },
      "エラー": { "std::out_of_range": "arm が候補数以上のとき" }
    }
    */
    [[nodiscard]] double mean_reward(std::size_t arm) const;

    /*
    {
      "責務": { "trials": "候補に報酬を与えた回数を返す" },
      "引数": { "arm": "候補の添字" },
      "戻り値": { "trials": "試行数" },
      "エラー": { "std::out_of_range": "arm が候補数以上のとき" }
    }
    */
    [[nodiscard]] std::uint64_t trials(std::size_t arm) const;

    /*
    {
      "責務": { "arm_count": "候補の数を返す" },
      "戻り値": { "count": "候補の数" }
    }
    */
    [[nodiscard]] std::size_t arm_count() const noexcept;

    /*
    {
      "責務": { "gamma": "探索混合率 γ を返す" },
      "戻り値": { "gamma": "探索混合率" }
    }
    */
    [[nodiscard]] double gamma() const noexcept;

    /*
    {
      "責務": { "rng": "同じ乱数列を rollout に使うため、内部の乱数器への参照を返す" },
      "戻り値": { "rng": "内部の Exp3Rng への参照" },
      "副作用": { "状態": "参照を通じて乱数列を進められる" },
      "補足": ["呼び出し側は選択と rollout で同じ乱数列を使い、決定性を保つ（#489）"]
    }
    */
    [[nodiscard]] Exp3Rng& rng() noexcept;

  private:
    /*
    {
      "責務": { "Arm": "1 候補の対数重みと報酬統計を保持する" },
      "フィールド": {
        "log_weight": "対数重み。初期値は 0",
        "reward_sum": "報酬の合計",
        "trials": "報酬を与えた回数"
      }
    }
    */
    struct Arm {
        double log_weight{0.0};
        double reward_sum{0.0};
        std::uint64_t trials{0};
    };

    std::vector<Arm> arms_;
    double gamma_;
    Exp3Rng rng_;
};

} // namespace kadoka::shogi::exp3
