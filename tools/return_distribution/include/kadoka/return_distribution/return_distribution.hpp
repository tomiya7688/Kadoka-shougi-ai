#pragma once

/* { "責務": "結果の分布（return distribution）を有限個の値と確率で表し、平均・分散・下側の期待値を求め、危険度の好みに応じて候補を選び、対局結果から分布を更新する", "依存": "標準ライブラリのみ" } */

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <vector>

namespace kadoka::return_distribution {

/* {
  "責務": {"ReturnDistribution": "1局の結果（勝敗・得点・順位など）の分布を、有限個の結果値と確率の組で表す"},
  "フィールド": {
    "support": "結果の値。有限な数であり、値の大きいほど手番側に良い",
    "probabilities": "support と同じ順序の確率。0以上で、合計は1（許容誤差内）"
  },
  "補足": ["期待値が同じでも分布が違えば、分散や下側の期待値が違う", "検証は validate_distribution で行う"]
} */
struct ReturnDistribution {
    std::vector<double> support;
    std::vector<double> probabilities;
};

/* {
  "責務": {"RiskPreference": "危険度の好みを、分散に掛ける重みで表す"},
  "フィールド": {
    "variance_weight": "分散の重み。0は平均だけを見る中立、正は分散の小さい安定を好む、負は分散の大きい逆転狙いを好む"
  },
  "補足": ["有限な値のみ有効", "重みの大きさは利用側（Orchestrator や Opponent Exploit Router）が決める"]
} */
struct RiskPreference {
    double variance_weight = 0.0;
};

/* {
  "責務": {"validate_distribution": "分布が学習や選択に使える形かを検査する"},
  "処理": [
    "値と確率の個数が一致し、空でないことを確かめる",
    "値と確率が有限で、確率が0以上であることを確かめる",
    "確率の合計が1に許容誤差内で等しいことを確かめる"
  ],
  "引数": {"distribution": "検査する分布"},
  "戻り値": {},
  "エラー": {"std::invalid_argument": "上の条件のどれかに違反する"}
} */
void validate_distribution(const ReturnDistribution& distribution);

/* {
  "責務": {"mean": "分布の期待値（平均）を求める"},
  "処理": ["分布を検証する", "値と確率の積の和を返す"],
  "引数": {"distribution": "対象の分布"},
  "戻り値": {"mean": "期待値"},
  "エラー": {"std::invalid_argument": "分布が不正"}
} */
[[nodiscard]] double mean(const ReturnDistribution& distribution);

/* {
  "責務": {"variance": "分布の分散を求める"},
  "処理": ["分布を検証する", "期待値を求める", "確率で重みを付けた（値 - 期待値）の二乗の和を返す"],
  "引数": {"distribution": "対象の分布"},
  "戻り値": {"variance": "分散。0以上"},
  "エラー": {"std::invalid_argument": "分布が不正"}
} */
[[nodiscard]] double variance(const ReturnDistribution& distribution);

/* {
  "責務": {"lower_tail_mean": "最も悪い alpha の割合の結果の平均（条件付き期待値、CVaR）を求める"},
  "処理": [
    "分布と alpha を検証する",
    "値の小さい順に確率を alpha の分だけ取り出す",
    "最後の確率は必要な分だけ使う",
    "取り出した確率の重みつき平均を返す"
  ],
  "引数": {
    "distribution": "対象の分布",
    "alpha": "下側の割合。0より大きく1以下。1のときは期待値と同じ"
  },
  "戻り値": {"lower_tail_mean": "下側 alpha の割合の平均"},
  "エラー": {"std::invalid_argument": "分布が不正、または alpha が範囲外"}
} */
[[nodiscard]] double lower_tail_mean(const ReturnDistribution& distribution, double alpha);

/* {
  "責務": {"utility": "分布の期待値から、危険度の好みに応じた効用を求める"},
  "処理": ["分布と好みを検証する", "期待値から好みの重みに分散を掛けたものを引く"],
  "引数": {
    "distribution": "対象の分布",
    "preference": "危険度の好み"
  },
  "戻り値": {"utility": "効用（mean - variance_weight * variance）"},
  "エラー": {"std::invalid_argument": "分布または好みが不正"}
} */
[[nodiscard]] double utility(const ReturnDistribution& distribution, const RiskPreference& preference);

/* {
  "責務": {"select_by_preference": "候補の分布のうち、危険度の好みで効用が最大の候補の番号を選ぶ"},
  "処理": [
    "好みと全候補を検証する",
    "候補を順に効用で比べ、厳密に大きい時だけ更新する",
    "同じ効用では番号の小さい候補を残す"
  ],
  "引数": {
    "candidates": "候補ごとの結果の分布",
    "preference": "危険度の好み"
  },
  "戻り値": {"index": "選んだ候補の番号。候補が無ければ nullopt"},
  "エラー": {"std::invalid_argument": "候補の分布または好みが不正"}
} */
[[nodiscard]] std::optional<std::size_t> select_by_preference(std::span<const ReturnDistribution> candidates,
                                                              const RiskPreference& preference);

/* {
  "責務": {"OutcomeTable": "局面（文脈）ごとに、観測した結果の回数から結果分布を予測し、対局結果で更新する経験の表"},
  "フィールド": {
    "support": "結果の値の一覧。全文脈で共通",
    "prior_count": "各結果値に最初から与える疑似回数。正の値",
    "counts_": "文脈ごとの、結果値ごとの観測重みの合計"
  },
  "処理": [
    "観測があった文脈の結果値に重みを足す",
    "予測では疑似回数と観測重みを足し、正規化して分布にする",
    "観測の無い文脈は、全結果値に同じ疑似回数だけを与えた一様分布を返す"
  ],
  "補足": ["予測は観測重みの平均（事後平均）である", "文脈は呼び出し側が決める整数の番号で、盤面の同一性は扱わない"]
} */
class OutcomeTable {
  public:
    /* {
      "責務": {"OutcomeTable": "結果値の一覧と疑似回数を受け取り、空の表を作る"},
      "処理": ["support が空でなく有限かを検査する", "prior_count が正の有限値かを検査する", "表を空で初期化する"],
      "引数": {
        "support": "結果の値の一覧",
        "prior_count": "各結果値の疑似回数"
      },
      "戻り値": {},
      "エラー": {"std::invalid_argument": "support が空、非有限、または prior_count が正でない"}
    } */
    OutcomeTable(std::vector<double> support, double prior_count);

    /* {
      "責務": {"observe": "文脈で観測した結果値の番号に、重みを加える"},
      "処理": ["文脈の番号と結果値の番号を検査する", "重みを該当する結果値に加算する"],
      "引数": {
        "context_id": "局面などの文脈の番号",
        "outcome_index": "観測した結果値の support 上の番号",
        "weight": "加える観測重み。正の有限値（既定は1）"
      },
      "戻り値": {},
      "副作用": {"counts_": "文脈の観測重みを増やす"},
      "エラー": {"std::invalid_argument": "結果値の番号が範囲外、または重みが正の有限値でない"}
    } */
    void observe(std::uint64_t context_id, std::size_t outcome_index, double weight = 1.0);

    /* {
      "責務": {"predict": "文脈の結果分布を、疑似回数と観測重みから予測する"},
      "処理": ["文脈の観測重みを読む（無ければ0）", "各結果値に疑似回数と観測重みを足す", "合計で割って分布にする"],
      "引数": {"context_id": "局面などの文脈の番号"},
      "戻り値": {"distribution": "予測した結果分布。合計は1"},
      "補足": ["観測の無い文脈は一様分布になる"]
    } */
    [[nodiscard]] ReturnDistribution predict(std::uint64_t context_id) const;

    /* {
      "責務": {"observed_weight": "文脈で観測した重みの合計を返す"},
      "処理": ["文脈の観測重みを合計する"],
      "引数": {"context_id": "局面などの文脈の番号"},
      "戻り値": {"weight": "観測重みの合計（観測が無ければ0）"}
    } */
    [[nodiscard]] double observed_weight(std::uint64_t context_id) const;

    /* {
      "責務": {"support": "結果の値の一覧を返す"},
      "引数": {},
      "戻り値": {"support": "全文脈で共通の結果値の一覧"}
    } */
    [[nodiscard]] const std::vector<double>& support() const noexcept;

  private:
    std::vector<double> support_;
    double prior_count_;
    std::map<std::uint64_t, std::vector<double>> counts_;
};

} /* namespace kadoka::return_distribution */
