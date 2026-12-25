#pragma once

/* {
  "責務": { "sog_components": "Student of Games 型の実験に使う独立部品（レグレット最小化、ベイズ更新による信念、対局結果による選択、同一予算の検査）を提供する" },
  "処理": ["各部品は標準ライブラリだけで動く", "ゲーム固有の盤面・合法手には依存しない", "同じ入力なら同じ結果を返す（乱数を使わない）"],
  "補足": ["Game Adapter（#208）と Benchmark（#214）が無い段階でも検証できる部品に限る", "探索と学習の統合本体は含まない"]
} */

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace kadoka::student_of_games {

/* {
  "責務": { "RegretMatcher": "レグレット・マッチングで行動の確率を決め、平均戦略を累積する（不完全情報のゲーム理論部品）" },
  "フィールド": {
    "regret_": "行動ごとの累積レグレット",
    "strategy_sum_": "行動ごとの重み付き戦略の累積和",
    "iterations_": "accumulate を呼んだ回数"
  },
  "処理": ["現在の戦略は正の累積レグレットに比例させる", "全て非正なら一様にする", "平均戦略は戦略の累積和を正規化する"]
} */
class RegretMatcher {
  public:
    /* {
      "責務": { "RegretMatcher": "行動数を指定して作る" },
      "引数": { "action_count": "行動の数（1以上）" },
      "戻り値": { "matcher": "作ったレグレット・マッチャー" },
      "エラー": { "invalid_argument": "行動数が0のとき" }
    } */
    explicit RegretMatcher(std::size_t action_count);

    /* {
      "責務": { "action_count": "行動の数を返す" },
      "戻り値": { "count": "行動の数" }
    } */
    [[nodiscard]] std::size_t action_count() const noexcept;

    /* {
      "責務": { "iterations": "accumulate を呼んだ回数を返す" },
      "戻り値": { "count": "累積の回数" }
    } */
    [[nodiscard]] std::uint64_t iterations() const noexcept;

    /* {
      "責務": { "current_strategy": "累積レグレットから現在の戦略を返す" },
      "処理": ["正の累積レグレットの合計を求める", "合計が正なら各レグレットを合計で割る", "合計が0なら一様な戦略を返す"],
      "戻り値": { "strategy": "行動ごとの確率（合計は1）" }
    } */
    [[nodiscard]] std::vector<double> current_strategy() const;

    /* {
      "責務": { "accumulate": "行動ごとの効用から累積レグレットと戦略の累積和を更新する" },
      "処理": ["現在の戦略で効用の期待値を求める", "各行動のレグレットに（効用 - 期待値）を重み付きで加える", "現在の戦略を重み付きで戦略の累積和に加える"],
      "引数": {
        "action_utilities": "行動ごとの効用（有限値。行動数と同じ長さ）",
        "weight": "この更新の重み（0以上の有限値。到達確率など）"
      },
      "副作用": { "regret_": "累積レグレットが変わる", "strategy_sum_": "戦略の累積和が変わる", "iterations_": "1増える" },
      "エラー": { "invalid_argument": "長さが行動数と違う、効用が非有限、重みが負または非有限のとき。状態は変えない" }
    } */
    void accumulate(std::span<const double> action_utilities, double weight = 1.0);

    /* {
      "責務": { "average_strategy": "戦略の累積和を正規化した平均戦略を返す（不完全情報では収束先）" },
      "処理": ["戦略の累積和の合計を求める", "合計が正なら割り算で正規化する", "合計が0なら一様な戦略を返す"],
      "戻り値": { "strategy": "行動ごとの平均確率（合計は1）" }
    } */
    [[nodiscard]] std::vector<double> average_strategy() const;

  private:
    std::vector<double> regret_;
    std::vector<double> strategy_sum_;
    std::uint64_t iterations_ = 0;
};

/* {
  "責務": { "update_belief": "事前の信念（隠れ状態ごとの確率）を観測の尤度でベイズ更新し、事後の信念を返す（不完全情報の public state 派生の部品）" },
  "処理": ["事前と尤度の長さ、値の範囲を検証する", "事前と尤度の積を作る", "合計で割って正規化する"],
  "引数": {
    "prior": "隠れ状態ごとの事前確率（0以上の有限値）",
    "likelihood": "同じ隠れ状態で観測が起きる尤度（0以上の有限値。prior と同じ長さ）"
  },
  "戻り値": { "posterior": "事後確率（合計は1）" },
  "エラー": { "invalid_argument": "長さが違う、値が負または非有限、全状態の積が0のとき" }
} */
[[nodiscard]] std::vector<double> update_belief(std::span<const double> prior, std::span<const double> likelihood);

/* {
  "責務": { "ResultSelector": "対局結果（0から1）の経験から候補を選ぶ UCB1 型の選択器（学習による調整の最小部品）" },
  "フィールド": {
    "exploration_": "探索係数 c（0以上の有限値）",
    "games_": "候補ごとの対局数",
    "score_sum_": "候補ごとの結果の合計"
  },
  "処理": ["未対局の候補を添字の小さい順に先に選ぶ", "平均結果と c * sqrt(ln N / n) の和が最大の候補を選ぶ", "同点は添字の小さい候補を選ぶ"],
  "補足": ["結果は勝ち 1、引き分け 0.5、負け 0 のように 0 から 1 の値で記録する", "対局の実行と局面の生成は含まない"]
} */
class ResultSelector {
  public:
    /* {
      "責務": { "ResultSelector": "候補数と探索係数を指定して作る" },
      "引数": {
        "arm_count": "候補の数（1以上）",
        "exploration": "探索係数 c（0以上の有限値）"
      },
      "戻り値": { "selector": "作った選択器" },
      "エラー": { "invalid_argument": "候補数が0、または c が負または非有限のとき" }
    } */
    ResultSelector(std::size_t arm_count, double exploration);

    /* {
      "責務": { "select": "次に対局させる候補の添字を選ぶ" },
      "処理": ["未対局の候補があれば最小の添字を返す", "全候補が対局済みなら UCB1 のスコアを計算する", "最大の候補の添字を返す"],
      "戻り値": { "arm": "選んだ候補の添字" }
    } */
    [[nodiscard]] std::size_t select() const;

    /* {
      "責務": { "record": "候補の対局結果を1回分記録する" },
      "処理": ["候補の添字と結果を検証する", "対局数を1増やす", "結果を合計に加える"],
      "引数": {
        "arm": "対局した候補の添字",
        "result": "結果（0以上1以下の有限値。勝ち 1、引き分け 0.5、負け 0）"
      },
      "副作用": { "games_": "対局数が1増える", "score_sum_": "結果の合計が変わる" },
      "エラー": { "out_of_range": "候補の添字が範囲外のとき", "invalid_argument": "結果が0から1の外または非有限のとき。状態は変えない" }
    } */
    void record(std::size_t arm, double result);

    /* {
      "責務": { "mean": "候補の平均結果を返す（未対局は0）" },
      "引数": { "arm": "候補の添字" },
      "戻り値": { "mean": "平均結果" },
      "エラー": { "out_of_range": "候補の添字が範囲外のとき" }
    } */
    [[nodiscard]] double mean(std::size_t arm) const;

    /* {
      "責務": { "games": "候補の対局数を返す" },
      "引数": { "arm": "候補の添字" },
      "戻り値": { "games": "対局数" },
      "エラー": { "out_of_range": "候補の添字が範囲外のとき" }
    } */
    [[nodiscard]] std::uint64_t games(std::size_t arm) const;

  private:
    double exploration_;
    std::vector<std::uint64_t> games_;
    std::vector<double> score_sum_;
};

/* {
  "責務": { "has_equal_budget": "各候補が使った計算量（探索回数など）が全て同じかを検査する（同一予算の比較の前提確認）" },
  "処理": ["空なら偽を返す", "全要素が先頭と同じなら真を返す"],
  "引数": { "used_units": "候補ごとに使った計算量の単位数" },
  "戻り値": { "equal": "全候補の予算が同じなら真" }
} */
[[nodiscard]] bool has_equal_budget(std::span<const std::uint64_t> used_units) noexcept;

} /* namespace kadoka::student_of_games */
