#pragma once

/* {
  "責務": { "information_gain_priority": "根候補の逆転確率と1回の評価による期待regret減少を計算費用で割り、次に評価する候補を選ぶ純粋関数と探索ループを提供する。局面や合法手生成には依存しない" },
  "依存": { "標準ライブラリ": "cmath・cstddef・cstdint・functional・optional・vector のみ" },
  "補足": ["Issue #555 の完了条件のうち、探索優先度の数式と予算・取消の契約だけを扱う。Engine・League・設定の版管理は別Issueの基盤に依存する"]
} */

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace kadoka::information_gain {

/* {
  "責務": { "CandidateStats": "根候補1つの統計（平均値・分散・訪問数・1回の計算費用）を保持する" },
  "フィールド": {
    "mean": "候補の評価値の平均。大きいほど良い",
    "variance": "1回の評価値の分散。0以上。訪問が無い候補では事前分散として使う",
    "visits": "評価した回数。0なら未訪問",
    "cost": "1回追加で評価する計算費用。0より大きい有限値"
  },
  "補足": ["既定値は暫定の値で、確定値ではない（#555 で確定する。実装時点の既定値）"]
} */
struct CandidateStats {
    double mean = 0.0;
    double variance = 1.0;
    std::size_t visits = 0;
    double cost = 1.0;
};

/* {
  "責務": { "SelectionRule": "探索ループが次に評価する候補の選び方を表す。InformationGain が本来の手法、Uniform は固有手法を除いた比較用（ablation）の選び方である" },
  "値": {
    "InformationGain": "select_next_candidate の優先度（逆転確率 × 期待改善 ÷ 費用）で選ぶ（#555）",
    "Uniform": "訪問数が最も少ない候補を選ぶ（同点は番号が小さい方）。情報獲得の項を外した一様な配分（#555 の固有手法除去 ablation）"
  },
  "補足": ["切替の比較そのもの（同予算比較・先後交換・League 対局）は #473 の共通比較枠に依存し、本ファイルでは実行しない"]
} */
enum class SelectionRule : std::uint8_t {
    InformationGain,
    Uniform,
};

/* {
  "責務": { "SearchConfig": "探索ループの予算・評価回数の上限・事前分散・選び方を保持する" },
  "フィールド": {
    "budget": "使ってよい計算費用の合計。0なら評価しない。0以上の有限値",
    "max_expansions": "評価回数の上限。0なら評価しない",
    "prior_variance": "未訪問候補に入れる事前分散。0より大きい有限値",
    "selection": "次に評価する候補の選び方。既定は InformationGain（#555）。Uniform は除去 ablation 用（#555）"
  },
  "補足": ["既定値は暫定の値で、確定値ではない（#555 で確定する。実装時点の既定値）"]
} */
struct SearchConfig {
    double budget = 0.0;
    std::size_t max_expansions = 64;
    double prior_variance = 1.0;
    SelectionRule selection = SelectionRule::InformationGain;
};

/* {
  "責務": { "StopReason": "探索ループが止まった理由を表す" },
  "値": {
    "BudgetExhausted": "次の評価の計算費用を足すと予算を超えるため止まった",
    "ExpansionLimit": "評価回数の上限に達した",
    "Cancelled": "評価関数が nullopt を返したため止まった（時間切れ・取消）",
    "NoCandidates": "候補が1つも無かった"
  }
} */
enum class StopReason : std::uint8_t {
    BudgetExhausted,
    ExpansionLimit,
    Cancelled,
    NoCandidates,
};

/* {
  "責務": { "SampleFunction": "候補番号を受け取り、その候補を1回評価した値を返す関数" },
  "引数": { "candidate_index": "0以上候補数未満の候補番号" },
  "戻り値": { "value": "評価値（大きいほど良い）。取消・時間切れの時は std::nullopt を返して探索を止めさせる" },
  "副作用": ["評価器の内部状態は変わり得る"],
  "補足": ["同じ局面・同じ候補への評価は呼び出し側の責任で決定的にすること"]
} */
using SampleFunction = std::function<std::optional<double>(std::size_t candidate_index)>;

/* {
  "責務": { "SearchResult": "探索ループの結果（最良候補・評価の記録・停止理由）を保持する" },
  "フィールド": {
    "best_index": "平均値が最大の候補番号（同点なら番号の小さい方）。候補が無ければ空。未訪問の候補は事前の平均で比べる",
    "best_mean": "best_index の平均値。best_index が空なら0",
    "expansions": "評価関数を呼んで得た評価の数",
    "spent_cost": "使った計算費用の合計",
    "trace": "各評価で選んだ候補番号の列",
    "stop": "停止理由"
  }
} */
struct SearchResult {
    std::optional<std::size_t> best_index{};
    double best_mean = 0.0;
    std::size_t expansions = 0;
    double spent_cost = 0.0;
    std::vector<std::size_t> trace{};
    StopReason stop = StopReason::NoCandidates;
};

/* {
  "責務": { "normal_cdf": "標準正規分布の累積分布関数 Φ(z) を返す" },
  "引数": { "z": "標準化した値" },
  "戻り値": { "probability": "0以上1以下の確率" },
  "処理": ["erfc を使い Φ(z) = erfc(-z/√2)/2 を計算する"]
} */
double normal_cdf(double z);

/* {
  "責務": { "normal_pdf": "標準正規分布の確率密度関数 φ(z) を返す" },
  "引数": { "z": "標準化した値" },
  "戻り値": { "density": "0以上の密度" }
} */
double normal_pdf(double z);

/* {
  "責務": { "reversal_probability": "2候補の現在の順位が逆転している確率を、平均の差と標準誤差から返す" },
  "引数": { "lhs": "比較する一方の候補", "rhs": "比較するもう一方の候補" },
  "戻り値": { "probability": "0以上0.5以下の確率。平均が同じなら0.5" },
  "処理": [
    "標準誤差 se = sqrt(variance / max(visits, 1)) を両候補で求める",
    "s = sqrt(se_lhs^2 + se_rhs^2) とし、s が0なら平均の差で 0 か 0.5 を返す",
    "gap = |mean_lhs - mean_rhs| として Φ(-gap / s) を返す"
  ],
  "補足": ["どちらが上でも同じ値になる。順位が逆転する確率を表すため、符号は使わない"]
} */
double reversal_probability(const CandidateStats& lhs, const CandidateStats& rhs);

/* {
  "責務": { "value_of_information": "候補を1回追加で評価した時の期待改善（knowledge gradient型）を、比較相手との関係で返す" },
  "引数": { "candidate": "評価する候補", "reference": "比較相手の候補" },
  "戻り値": { "gain": "0以上の期待改善量" },
  "処理": [
    "n = max(visits, 1)、平均の変化の標準偏差 σ~ = sqrt(variance / (n (n+1))) を求める",
    "d = |mean_candidate - mean_reference| とし、σ~ が0なら 0 を返す",
    "z = -d / σ~ として σ~ (z Φ(z) + φ(z)) を返す"
  ],
  "補足": ["1回の評価で、候補の平均がどれだけ比較相手を超えうるかを見る。エントロピーは使わない"]
} */
double value_of_information(const CandidateStats& candidate, const CandidateStats& reference);

/* {
  "責務": { "priority_index": "逆転確率と期待改善を計算費用で割った、探索先の優先度を返す" },
  "引数": { "candidate": "評価先の候補", "reference": "比較相手の候補" },
  "戻り値": { "index": "0以上の優先度。大きいほど先に評価する" },
  "処理": ["reversal_probability × value_of_information ÷ cost を返す"],
  "補足": ["cost が0以下の時は呼び出し側で弾く。select_next_candidate は入力を検証してから呼ぶ"]
} */
double priority_index(const CandidateStats& candidate, const CandidateStats& reference);

/* {
  "責務": { "select_next_candidate": "候補の中から次に評価すべき候補番号を選ぶ" },
  "引数": { "candidates": "根候補の統計の一覧" },
  "戻り値": { "index": "選んだ候補番号。候補が空なら std::nullopt。候補が1つならその番号 0" },
  "処理": [
    "平均が最大の候補（同点は番号が小さい方）を首位、次点を2位とする",
    "首位以外の候補は首位と、首位は2位と比べて priority_index を求める",
    "優先度が最大の候補を返す（同点は番号が小さい方）"
  ],
  "例外": { "std::invalid_argument": "平均が有限でない、分散が負、計算費用が0以下、のいずれかの候補がある時" }
} */
std::optional<std::size_t> select_next_candidate(const std::vector<CandidateStats>& candidates);

/* {
  "責務": { "select_uniform_candidate": "除去 ablation 用に、訪問数が最も少ない候補を次の評価先として選ぶ（情報獲得の項を使わない）" },
  "引数": { "candidates": "根候補の統計の一覧" },
  "戻り値": { "index": "訪問数が最小の候補番号（同点は番号が小さい方）。候補が空なら std::nullopt" },
  "処理": ["訪問数が最小の候補を、番号の小さい順に先頭から比べて選ぶ"],
  "副作用": ["なし"],
  "例外": ["なし（候補の値は検査しない。検査は run_search が行う）"],
  "補足": ["#555 の固有手法（逆転確率・期待改善・費用）を外した比較用。固有手法の効果を測る時の基準として使う"]
} */
std::optional<std::size_t> select_uniform_candidate(const std::vector<CandidateStats>& candidates);

/* {
  "責務": { "run_search": "予算と評価回数の上限の内で、優先度の高い候補から評価を繰り返し、平均が最大の候補を返す" },
  "引数": {
    "candidates": "根候補の統計の初期値。未訪問の候補は事前の平均と分散を持つ",
    "config": "予算・評価回数の上限・事前分散",
    "sample": "候補を1回評価する関数"
  },
  "戻り値": { "result": "最良候補・評価回数・使った費用・停止理由" },
  "処理": [
    "候補が無ければ NoCandidates で止まる",
    "評価回数が上限に達していれば ExpansionLimit で止まる",
    "次の候補の費用を足して予算を超えるなら BudgetExhausted で止まる",
    "select_next_candidate で候補を選び sample で評価する。nullopt なら Cancelled で止まる",
    "評価値で平均を更新し、偏差平方和 M2 から分散を (M2 + 事前分散) / (訪問数 + 1) で求める。事前分散を1回分の擬似観測とみなし、分散が0にならないようにする"
  ],
  "副作用": ["sample を呼ぶ"],
  "例外": { "std::invalid_argument": "設定が不正な時（予算が負・非有限、事前分散が0以下、候補の検証に失敗）" },
  "補足": ["時間・取消は sample が nullopt を返す形で受ける。合法手の fallback は呼び出し側が行う"]
} */
SearchResult run_search(std::vector<CandidateStats> candidates, const SearchConfig& config,
                        const SampleFunction& sample);

} // namespace kadoka::information_gain
