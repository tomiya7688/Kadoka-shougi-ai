#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <string_view>
#include <vector>

namespace kadoka::shogi::thompson {

/*
{
  "責務": { "BetaPosterior": "1つの候補手について、勝敗報酬の Beta 事後分布と試行数を保持する" },
  "フィールド": {
    "alpha": "Beta 分布の α。初期値は 1（Beta(1,1)）",
    "beta": "Beta 分布の β。初期値は 1（Beta(1,1)）",
    "trials": "この候補に報酬を与えた試行数"
  },
  "補足": [
    "報酬 r は [0,1]。更新は α += r、β += 1 - r の分数更新（近似として明記）",
    "α と β は常に 1 以上のため、ガンマ分布のサンプリングが正しく定義される"
  ]
}
*/
struct BetaPosterior {
    double alpha{1.0};
    double beta{1.0};
    std::uint64_t trials{0};

    /*
    {
      "責務": { "mean": "事後平均 α / (α + β) を返す" },
      "戻り値": { "mean": "事後平均。範囲は (0,1)" },
      "副作用": { "状態": "なし" }
    }
    */
    [[nodiscard]] double mean() const;
};

/*
{
  "責務": { "DeterministicRng": "seed から決まる乱数列を作り、Beta・ガンマ・正規のサンプルを返す" },
  "処理": [
    "std::mt19937_64 の生成値を使い、一様乱数を作る",
    "ガンマは Marsaglia-Tsang、正規は Box-Muller で作る",
    "Beta(α,β) は X/(X+Y)（X~Gamma(α)、Y~Gamma(β)）で作る"
  ],
  "フィールド": { "engine_": "std::mt19937_64 の状態。同じ seed なら同じ列を返す" },
  "補足": [
    "std::uniform_real_distribution などの処理系依存の分布は使わず、決定性を保つ",
    "正規分布の log と cos は標準ライブラリの数学関数を使うため、極端な環境差は未検証（#488）"
  ]
}
*/
class DeterministicRng {
  public:
    /*
    {
      "責務": { "DeterministicRng": "seed を受けて乱数列を初期化する" },
      "引数": { "seed": "乱数の種。同じ値なら同じ列になる" },
      "副作用": { "状態": "内部の mt19937_64 を seed で初期化する" }
    }
    */
    explicit DeterministicRng(std::uint64_t seed);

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
      "副作用": { "状態": "内部の乱数列を 1 つ進める" },
      "補足": ["0 を返さないため、log と累乗の引数として安全に使える"]
    }
    */
    [[nodiscard]] double next_unit_open();

    /*
    {
      "責務": { "next_index": "[0, count) の一様な添字を返す" },
      "引数": { "count": "添字の個数。0 は呼び出し側の不正" },
      "戻り値": { "index": "0 以上 count 未満の添字" },
      "処理": ["64 bit 乱数を count で割った余りを返す"],
      "副作用": { "状態": "内部の乱数列を 1 つ進める" },
      "エラー": { "std::invalid_argument": "count が 0 のとき" },
      "補足": ["剰余のため count が 2^64 に近い場合のわずかな偏りは許容する"]
    }
    */
    [[nodiscard]] std::size_t next_index(std::size_t count);

    /*
    {
      "責務": { "next_normal": "標準正規分布 N(0,1) のサンプルを 1 つ返す" },
      "処理": ["Box-Muller 法で 2 つの一様乱数から 1 つを作る"],
      "戻り値": { "value": "標準正規分布の実数" },
      "副作用": { "状態": "内部の乱数列を 2 つ進める" }
    }
    */
    [[nodiscard]] double next_normal();

    /*
    {
      "責務": { "next_gamma": "形状 shape、尺度 1 のガンマ分布のサンプルを 1 つ返す" },
      "処理": [
        "shape < 1 のときは shape + 1 で作り、一様乱数の累乗を掛ける",
        "それ以外は Marsaglia-Tsang の棄却法で作る"
      ],
      "引数": { "shape": "形状パラメータ。0 より大きいこと" },
      "戻り値": { "value": "0 より大きい実数" },
      "副作用": { "状態": "内部の乱数列を進める" },
      "エラー": { "std::invalid_argument": "shape が 0 以下、または非有限のとき" }
    }
    */
    [[nodiscard]] double next_gamma(double shape);

    /*
    {
      "責務": { "next_beta": "Beta(alpha, beta) のサンプルを 1 つ返す" },
      "処理": ["X ~ Gamma(alpha)、Y ~ Gamma(beta) を作り、X / (X + Y) を返す"],
      "引数": { "alpha": "α。1 以上であること", "beta": "β。1 以上であること" },
      "戻り値": { "value": "[0,1] の実数" },
      "副作用": { "状態": "内部の乱数列を進める" },
      "エラー": { "std::invalid_argument": "α または β が 1 未満、または非有限のとき" }
    }
    */
    [[nodiscard]] double next_beta(double alpha, double beta);

  private:
    std::mt19937_64 engine_;
};

/*
{
  "責務": { "RolloutOutcome": "1 回の rollout の結果を、勝敗・真の引分・未完了・中断に分けて表す（#541）" },
  "値": {
    "Win": "根の手番が勝った（Core の終局判定）",
    "Loss": "根の手番が負けた（Core の終局判定）",
    "TrueDraw": "Core が千日手の引分と判定した。真の引分",
    "Truncated": "最大手数に達した。未確定で、真の引分ではない",
    "Undetermined": "合法手 0 の未終局など Core の判定が矛盾した。未確定",
    "Cancelled": "中断旗で打ち切った。集計も更新もしない"
  },
  "補足": ["Truncated と Undetermined は未完了として扱い、TrueDraw へ数えない（#541）"]
}
*/
enum class RolloutOutcome : std::uint8_t {
    Win,
    Loss,
    TrueDraw,
    Truncated,
    Undetermined,
    Cancelled,
};

/*
{
  "責務": { "IncompletePolicy": "未完了の rollout を事後分布へどう反映するかを選ぶ（#541）" },
  "値": {
    "NeutralHalf": "報酬 0.5 として更新する（旧実装と同じ対照条件。既定値は暫定、#541）",
    "Exclude": "更新に使わない（完了した結果の条件付き平均。選択バイアスあり）",
    "AsLoss": "報酬 0 として更新する（感度分析の下端、#541）",
    "AsWin": "報酬 1 として更新する（感度分析の上端、#541）"
  }
}
*/
enum class IncompletePolicy : std::uint8_t {
    NeutralHalf,
    Exclude,
    AsLoss,
    AsWin,
};

/*
{
  "責務": { "incomplete_policy_name": "未完了の扱いを設定 hash と報告に使う固定名へ変換する（#541）" },
  "引数": { "policy": "未完了の扱い" },
  "戻り値": { "name": "neutral_half・exclude・as_loss・as_win のいずれか" }
}
*/
[[nodiscard]] std::string_view incomplete_policy_name(IncompletePolicy policy) noexcept;

/*
{
  "責務": { "ArmTally": "1 候補の rollout の結果の件数を、種類ごとに保持する（#541）" },
  "フィールド": {
    "selected": "select_arm で選ばれた回数（中断された試行を含む）",
    "wins": "Win の件数",
    "losses": "Loss の件数",
    "true_draws": "TrueDraw の件数",
    "truncated": "Truncated の件数",
    "undetermined": "Undetermined の件数",
    "cancelled": "Cancelled の件数"
  },
  "補足": ["completed は Win・Loss・TrueDraw の和、incomplete は Truncated と Undetermined の和"]
}
*/
struct ArmTally {
    std::uint64_t selected{0};
    std::uint64_t wins{0};
    std::uint64_t losses{0};
    std::uint64_t true_draws{0};
    std::uint64_t truncated{0};
    std::uint64_t undetermined{0};
    std::uint64_t cancelled{0};

    /*
    {
      "責務": { "completed": "完了した rollout の件数を返す" },
      "戻り値": { "count": "Win・Loss・TrueDraw の件数の和" },
      "副作用": { "状態": "なし" }
    }
    */
    [[nodiscard]] std::uint64_t completed() const;

    /*
    {
      "責務": { "incomplete": "未完了の rollout の件数を返す" },
      "戻り値": { "count": "Truncated と Undetermined の件数の和" },
      "副作用": { "状態": "なし" }
    }
    */
    [[nodiscard]] std::uint64_t incomplete() const;
};

/*
{
  "責務": { "ValueBounds": "候補の全試行の平均報酬の下界と上界を保持する（#541）" },
  "フィールド": {
    "lower": "未完了を報酬 0 とみなした平均",
    "upper": "未完了を報酬 1 とみなした平均"
  },
  "補足": ["事後分布の更新には使わない。感度分析の報告値として使う"]
}
*/
struct ValueBounds {
    double lower{0.0};
    double upper{1.0};
};

/*
{
  "責務": { "ThompsonSelector": "候補手ごとの Beta 事後分布を保持し、サンプル最大の候補を選び、報酬で更新する" },
  "処理": [
    "select_arm は全候補の Beta サンプルを引き、最大の添字を返す（同値は小さい添字）",
    "update は選ばれた候補の α と β を報酬で更新する",
    "best_mean_arm は試行済みの候補のうち事後平均が最大のものを返す"
  ],
  "フィールド": {
    "arms_": "候補ごとの事後分布。添字は候補の並びに対応する",
    "prior_": "全候補の事前分布。感度分析の平均計算に使う（#541）",
    "rng_": "選択と Beta サンプルに使う決定的な乱数列"
  },
  "補足": [
    "報酬の観測は update でのみ行う。select_arm は状態を変えない（乱数列のみ進む）",
    "未試行の候補は best_mean_arm の対象外とし、最終手として選ばない"
  ]
}
*/
class ThompsonSelector {
  public:
    /*
    {
      "責務": { "ThompsonSelector": "候補数と seed と事前分布を受けて選択器を作る" },
      "引数": {
        "arm_count": "候補手の数。0 は呼び出し側の不正",
        "seed": "乱数の種",
        "prior": "全候補に与える事前分布。既定は Beta(1,1)"
      },
      "副作用": { "状態": "全候補を prior で初期化する" },
      "エラー": { "std::invalid_argument": "arm_count が 0 のとき" }
    }
    */
    ThompsonSelector(std::size_t arm_count, std::uint64_t seed, BetaPosterior prior = {});

    /*
    {
      "責務": { "select_arm": "各候補の事後分布から sample を引き、最大 sample の候補を返す" },
      "処理": ["候補ごとに Beta(α,β) のサンプルを引く", "最大値の添字を返す（同値は小さい添字）"],
      "戻り値": { "arm": "選ばれた候補の添字" },
      "副作用": { "状態": "乱数列を進める。選ばれた候補の selected を 1 増やす。事後分布は変えない" }
    }
    */
    [[nodiscard]] std::size_t select_arm();

    /*
    {
      "責務": { "update": "候補に報酬を 1 回与えて事後分布を更新する" },
      "処理": ["α += reward、β += 1 - reward、試行数を 1 増やす"],
      "引数": {
        "arm": "報酬を与える候補の添字",
        "reward": "報酬。[0,1] の有限値（引分は 0.5）"
      },
      "副作用": { "状態": "対象候補の α・β・trials を変える" },
      "エラー": {
        "std::out_of_range": "arm が候補数以上のとき",
        "std::invalid_argument": "reward が [0,1] の外、または非有限のとき"
      }
    }
    */
    void update(std::size_t arm, double reward);

    /*
    {
      "責務": { "record": "rollout の結果を候補の件数へ数え、未完了の扱いに従って事後分布を更新する（#541）" },
      "処理": [
        "Win は 1、Loss は 0、TrueDraw は 0.5 の報酬で update する",
        "Truncated と Undetermined は NeutralHalf なら 0.5 で update し、Exclude なら更新しない",
        "Cancelled は件数だけを増やし、事後分布へは入れない"
      ],
      "引数": {
        "arm": "結果を受け取る候補の添字",
        "outcome": "rollout の結果の種類",
        "policy": "未完了の扱い"
      },
      "副作用": { "状態": "対象候補の件数と、必要なら事後分布を変える" },
      "エラー": { "std::out_of_range": "arm が候補数以上のとき" }
    }
    */
    void record(std::size_t arm, RolloutOutcome outcome, IncompletePolicy policy);

    /*
    {
      "責務": { "tally": "候補の rollout 件数を読み取り専用で返す（#541）" },
      "引数": { "arm": "候補の添字" },
      "戻り値": { "tally": "候補の件数への参照" },
      "エラー": { "std::out_of_range": "arm が候補数以上のとき" }
    }
    */
    [[nodiscard]] const ArmTally& tally(std::size_t arm) const;

    /*
    {
      "責務": { "value_bounds": "候補の全試行の平均報酬の下界と上界を計算する（#541）" },
      "処理": [
        "N を中断を除く試行数、S を完了した報酬の和（Win は 1、TrueDraw は 0.5）とする",
        "下界は S / N、上界は (S + 未完了数) / N"
      ],
      "引数": { "arm": "候補の添字" },
      "戻り値": { "bounds": "試行が 1 回以上あれば下界と上界。無ければ空" },
      "エラー": { "std::out_of_range": "arm が候補数以上のとき" },
      "副作用": { "状態": "なし" }
    }
    */
    [[nodiscard]] std::optional<ValueBounds> value_bounds(std::size_t arm) const;

    /*
    {
      "責務": { "best_arm_if_incomplete": "未完了をすべて指定の報酬とみなした場合の最良候補を、記録済みの件数から返す（#541）" },
      "処理": [
        "中断を除く試行が 1 回以上の候補を対象にする",
        "平均 (事前α + 完了報酬の和 + x × 未完了数) / (事前α + 事前β + 試行数) が最大の候補を返す（同値は小さい添字）"
      ],
      "引数": { "incomplete_reward": "未完了に与える仮の報酬 x。[0,1]（#541）" },
      "戻り値": { "arm": "最良候補の添字。試行が無ければ空" },
      "エラー": { "std::invalid_argument": "x が [0,1] の外、または非有限のとき" },
      "副作用": { "状態": "なし" },
      "補足": [
        "各候補の平均は x の一次式なので、x=0 と x=1 の最良が同じなら全ての x で同じになる",
        "記録済みの件数の再評価であり、扱いを変えた場合の試行配分の変化は含まない"
      ]
    }
    */
    [[nodiscard]] std::optional<std::size_t> best_arm_if_incomplete(double incomplete_reward) const;

    /*
    {
      "責務": { "best_mean_arm": "試行済みの候補のうち事後平均が最大の添字を返す" },
      "処理": [
        "trials が 1 以上の候補だけを対象にする",
        "事後平均が最大の候補を返す（同値は小さい添字）"
      ],
      "戻り値": { "arm": "試行済み候補の添字。試行が無ければ空" },
      "副作用": { "状態": "なし" },
      "補足": ["未試行の候補は事後平均が prior のままで、最終手に選ばない（#488）"]
    }
    */
    [[nodiscard]] std::optional<std::size_t> best_mean_arm() const;

    /*
    {
      "責務": { "posterior": "候補の事後分布を読み取り専用で返す" },
      "引数": { "arm": "候補の添字" },
      "戻り値": { "posterior": "候補の事後分布への参照" },
      "エラー": { "std::out_of_range": "arm が候補数以上のとき" }
    }
    */
    [[nodiscard]] const BetaPosterior& posterior(std::size_t arm) const;

    /*
    {
      "責務": { "arm_count": "候補の数を返す" },
      "戻り値": { "count": "候補の数" }
    }
    */
    [[nodiscard]] std::size_t arm_count() const noexcept;

    /*
    {
      "責務": { "rng": "同じ乱数列を使う rollout 用に、内部の乱数器への参照を返す" },
      "戻り値": { "rng": "内部の DeterministicRng への参照" },
      "副作用": { "状態": "参照を通じて乱数列を進められる" },
      "補足": ["呼び出し側は選択と rollout で同じ乱数列を使い、決定性を保つ"]
    }
    */
    [[nodiscard]] DeterministicRng& rng() noexcept;

  private:
    std::vector<BetaPosterior> arms_;
    std::vector<ArmTally> tallies_;
    BetaPosterior prior_;
    DeterministicRng rng_;
};

} // namespace kadoka::shogi::thompson
