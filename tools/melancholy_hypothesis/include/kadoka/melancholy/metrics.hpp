#pragma once

/*
{
  "責務": "どこか物憂げな少女（#418）の同一性指標（予測精度・反証率・改訂カバー率）を、仮説集合から純粋関数として計算する",
  "依存": "仮説集合（#418）に依存する。盤面・探索・Engine には依存しない"
}
*/

#include "kadoka/melancholy/hypothesis.hpp"

#include <cstdint>
#include <optional>
#include <vector>

namespace kadoka::melancholy {

/*
{
  "責務": { "HypothesisMetrics": "仮説集合（#418）から計算した同一性指標の組を保持する。分母が 0 の指標は未定義（nullopt）とし、0 や 1 に丸めない" },
  "フィールド": {
    "prediction_accuracy": "検査済み予測のうち支持された割合（支持 / 検査済み）。検査済みが 0 件なら未定義",
    "falsification_rate": "検査済み予測を1つ以上持つ仮説（#418）のうち Falsified の割合。対象が 0 件なら未定義",
    "revision_coverage_rate": "Falsified または Revised の仮説（#418）のうち、改訂後継（parent を持つ仮説が存在する）が作られた割合。対象が 0 件なら未定義"
  },
  "補足": ["割合は標本数が少ない時に過信されやすい。閾値は実測後に定義する（ここでは閾値を持たない）"]
}
*/
struct HypothesisMetrics {
    std::optional<double> prediction_accuracy;
    std::optional<double> falsification_rate;
    std::optional<double> revision_coverage_rate;
};

/*
{
  "責務": { "prediction_accuracy": "集合内の検査済み予測のうち、反例にならず支持された割合を求める" },
  "処理": [
    "全仮説（#418）の予測を走査し、tested が true のものだけを数える",
    "failed が false のものを支持として数える",
    "検査済みが 0 件なら未定義を返す"
  ],
  "引数": { "set": "仮説（#418）集合" },
  "戻り値": { "accuracy": "支持された検査済み予測の割合（0以上1以下）。検査済みが無ければ nullopt" },
  "副作用": ["なし（集合は変更しない）"]
}
*/
std::optional<double> prediction_accuracy(const HypothesisSet& set);

/*
{
  "責務": { "falsification_rate": "検査済み予測を持つ仮説（#418）のうち、反証された（Falsified）仮説の割合を求める" },
  "処理": [
    "tested な予測を1つ以上持つ仮説（#418）を分母に数える",
    "そのうち状態が Falsified の仮説（#418）を分子に数える",
    "分母が 0 なら未定義を返す"
  ],
  "引数": { "set": "仮説（#418）集合" },
  "戻り値": { "rate": "反証された仮説（#418）の割合（0以上1以下）。分母が 0 なら nullopt" },
  "副作用": ["なし（集合は変更しない）"]
}
*/
std::optional<double> falsification_rate(const HypothesisSet& set);

/*
{
  "責務": { "revision_coverage_rate": "反証または改訂で終了した仮説（#418）のうち、改訂後継が作られた割合を求める" },
  "処理": [
    "状態が Falsified または Revised の仮説（#418）を分母に数える",
    "その仮説（#418）の id を parent に持つ仮説が集合内にあれば分子に数える",
    "分母が 0 なら未定義を返す"
  ],
  "引数": { "set": "仮説（#418）集合" },
  "戻り値": { "rate": "後継を持つ終了仮説（#418）の割合（0以上1以下）。分母が 0 なら nullopt" },
  "副作用": ["なし（集合は変更しない）"]
}
*/
std::optional<double> revision_coverage_rate(const HypothesisSet& set);

/*
{
  "責務": { "compute_metrics": "仮説集合（#418）の同一性指標の組を一度に計算する" },
  "引数": { "set": "仮説（#418）集合" },
  "戻り値": { "metrics": "3つの指標の組" },
  "副作用": ["なし（集合は変更しない）"]
}
*/
HypothesisMetrics compute_metrics(const HypothesisSet& set);

/*
{
  "責務": { "AblationConfig": "どこか物憂げな少女（#418）の ablation 比較の構成名を表す。実対局の実行は含まず、結果の集計だけに使う" },
  "値": {
    "NoHypotheses": "仮説を使わない基底エンジン",
    "HypothesesNoFalsification": "仮説はあるが反証を行わない",
    "SupportOnly": "支持の証拠だけを集める（反証なし）",
    "FalsificationEnabled": "反証を有効にする",
    "NoRevision": "改訂を行わない",
    "NoJournal": "永続ジャーナルを使わない",
    "Full": "全機能を有効にする"
  },
  "補足": ["Issue #418 の ablation 必須7構成に対応する。対局の実行は #418 の League 登録（未実装）に依存する"]
}
*/
enum class AblationConfig : std::uint8_t {
    NoHypotheses,
    HypothesesNoFalsification,
    SupportOnly,
    FalsificationEnabled,
    NoRevision,
    NoJournal,
    Full
};

/*
{
  "責務": { "AblationScore": "1つの ablation 構成（#418）の得点を保持する。得点の単位（勝率など）は呼び出し側が決め、ここでは閾値を持たない" },
  "フィールド": {
    "config": "構成の名前",
    "score": "得点。未測定なら nullopt"
  },
  "副作用": ["なし"]
}
*/
struct AblationScore {
    AblationConfig config = AblationConfig::Full;
    std::optional<double> score;
};

/*
{
  "責務": { "falsification_gain": "主要指標 FalsificationGain（#418）= Full の得点 - SupportOnly の得点を求める" },
  "処理": [
    "構成 Full と SupportOnly の得点をそれぞれ1件ずつ探す",
    "どちらかが無い、または得点が未測定（nullopt）なら未定義を返す",
    "同じ構成が複数あれば曖昧なので未定義を返す",
    "両方そろえば差を返す"
  ],
  "引数": { "scores": "ablation 構成ごとの得点の列" },
  "戻り値": { "gain": "Full - SupportOnly の差。比較できなければ nullopt" },
  "副作用": ["なし"],
  "補足": ["差の正負や大きさの採用判定の閾値は持たない（閾値は実測後に定義する、#418）"]
}
*/
std::optional<double> falsification_gain(const std::vector<AblationScore>& scores);

} /* namespace kadoka::melancholy */
