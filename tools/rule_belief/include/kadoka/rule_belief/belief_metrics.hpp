#pragma once

#include "kadoka/rule_belief/rule_belief.hpp"

#include <cstddef>
#include <vector>

namespace kadoka::rule_belief {

/*
{
  "責務": { "BeliefSummary": "Rule Belief Graph の現在の状態を、確定・未確定・競合の件数と不確実性で要約する" },
  "フィールド": {
    "hypothesis_count": "登録済みの命題数",
    "confirmed_count": "確定している命題数",
    "uncertain_count": "未確定の命題数",
    "contested_count": "競合している命題数",
    "mean_entropy_bits": "各命題の信頼度の二値エントロピー（ビット）の平均。0以上1以下",
    "total_contradictions": "現在保持している反例の総数",
    "total_reopens": "反例蓄積で未確定へ戻された回数の総数"
  }
}
*/
struct BeliefSummary {
    std::size_t hypothesis_count = 0;
    std::size_t confirmed_count = 0;
    std::size_t uncertain_count = 0;
    std::size_t contested_count = 0;
    double mean_entropy_bits = 0.0;
    std::size_t total_contradictions = 0;
    std::size_t total_reopens = 0;
};

/*
{
  "責務": { "CalibrationSample": "1件の予測について、予測確率と実際の結果を保持する（較正の評価に使う）" },
  "フィールド": {
    "predicted": "予測確率。0以上1以下の有限値",
    "observed": "実際の結果（true が正例）"
  }
}
*/
struct CalibrationSample {
    double predicted = 0.0;
    bool observed = false;
};

/*
{
  "責務": { "binary_entropy_bits": "確率 p の二値エントロピーをビット単位で返す。不確実性の大きさの指標に使う" },
  "処理": [
    "p が有限で 0 以上 1 以下かを検査する",
    "p が 0 または 1 なら 0 を返す",
    "-p log2 p - (1-p) log2 (1-p) を計算する"
  ],
  "引数": { "p": "確率" },
  "戻り値": { "entropy": "0以上1以下のビット数" },
  "エラー": { "std::invalid_argument": "p が範囲外または非有限" }
}
*/
double binary_entropy_bits(double p);

/*
{
  "責務": { "summarize_beliefs": "graph の命題を走査し、件数・不確実性・反例の要約を作る" },
  "処理": [
    "命題IDの昇順に各命題の状態を判定する",
    "信頼度の二値エントロピーを平均する（空なら0）",
    "反例数と reopen 回数を合計する"
  ],
  "引数": { "graph": "要約する Rule Belief Graph" },
  "戻り値": { "summary": "要約値" }
}
*/
BeliefSummary summarize_beliefs(const RuleBeliefGraph& graph);

/*
{
  "責務": { "expected_calibration_error": "予測確率と実際の結果のずれを、等間隔の区間ごとの重み付き平均で測る（ECE）" },
  "処理": [
    "bins が 1 以上かを検査する",
    "各サンプルの予測確率が有限で 0 以上 1 以下かを検査する",
    "予測確率 p を floor(p * bins) の区間へ入れる（p = 1 は最後の区間）",
    "区間ごとに 予測平均 と 観測の正例率 の差の絶対値を、件数の比で重み付けして合計する"
  ],
  "引数": {
    "samples": "予測と結果の組の一覧（空なら誤差は0）",
    "bins": "区間数。既定値は呼び出し側が与える（#330 初期値は 10 を想定）"
  },
  "戻り値": { "ece": "0以上1以下の較正誤差" },
  "エラー": { "std::invalid_argument": "bins が 0、または予測確率が範囲外・非有限" }
}
*/
double expected_calibration_error(const std::vector<CalibrationSample>& samples, std::size_t bins);

} // namespace kadoka::rule_belief
