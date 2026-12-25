#pragma once

/*
{
  "責務": "仮説の証拠台帳と信念更新を提供する（#418）。同じ根拠由来の証拠は減衰させ、厳密な事後確率とは呼ばない",
  "依存": "hypothesis.hpp（HypothesisSet の識別子）と標準ライブラリ"
}
*/

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace kadoka::melancholy {

/*
{
  "責務": { "EvidenceDirection": "証拠が仮説（#418）を支持するか反証するかを表す" },
  "値": {
    "Support": "仮説（#418）の予測が観測された、または支持する証拠",
    "Refute": "仮説（#418）の予測が外れた、または反証する証拠（反例）"
  }
}
*/
enum class EvidenceDirection : std::uint8_t {
    Support,
    Refute,
};

/*
{
  "責務": { "Evidence": "1つの証拠（対象・向き・強さ・独立性グループ・出所）を保持する" },
  "フィールド": {
    "hypothesis_id": "証拠の対象となる仮説（#418）の識別子",
    "direction": "支持か反証か",
    "strength": "証拠の強さ。[0,1]",
    "independence_group": "根拠の独立性グループ名。同じPV・同じ探索由来の証拠には同じ名前を付ける",
    "source": "出所の説明（探索 PV・相手の実着手・反実仮想（#418）など）",
    "depth": "探索の深さ。証拠を作らない場合は0",
    "prediction_id": "反例になった予測の識別子。支持の証拠なら空",
    "reason": "反証の理由の説明。Negative evidence を残すため空にしない場合が望ましい"
  }
}
*/
struct Evidence {
    std::uint32_t hypothesis_id = 0;
    EvidenceDirection direction = EvidenceDirection::Support;
    double strength = 0.0;
    std::string independence_group;
    std::string source;
    std::uint32_t depth = 0;
    std::string prediction_id;
    std::string reason;
};

/*
{
  "責務": { "LedgerConfig": "信念更新の設定（相関の減衰・ロジットの尺度・信念の下限と上限）を保持する" },
  "フィールド": {
    "correlation_decay": "同じ独立性グループ内で、強さ順の k 番目（0始まり）の証拠に掛ける係数 decay^k。(0,1]",
    "logit_scale": "証拠の正味値をロジットへ換算する尺度。正の値",
    "min_confidence": "信念の下限。(0,1)",
    "max_confidence": "信念の上限。(0,1) で min_confidence より大きい"
  },
  "補足": ["既定値は実測前の初期値。#418 の自動 tuning で決める"]
}
*/
struct LedgerConfig {
    double correlation_decay = 0.5;
    double logit_scale = 2.0;
    double min_confidence = 0.01;
    double max_confidence = 0.99;
};

/*
{
  "責務": { "update_confidence": "事前の信念と証拠から、相関を減衰させた信念を計算する（厳密な事後確率ではない）" },
  "処理": [
    "証拠を独立性グループごとに分ける",
    "各グループ内で強さの降順に並べ、k 番目の証拠に decay^k を掛けて符号付きに合計する",
    "全グループの合計 net を、prior のロジットに logit_scale を掛けて加える",
    "ロジットをシグモイドで信念へ戻し、min_confidence と max_confidence の範囲に収める"
  ],
  "引数": {
    "prior": "事前の信念。(0,1) の開区間",
    "evidence": "対象仮説（#418）の証拠の列",
    "config": "信念更新の設定"
  },
  "戻り値": { "confidence": "更新後の信念" },
  "エラー": { "std::invalid_argument": "prior が (0,1) の外、strength が [0,1] の外、または設定が不正" },
  "副作用": ["なし。引数を変えない"],
  "補足": ["同じ根拠の証拠を数だけ掛け合わせない（EvidenceCorrelationPenalty）"]
}
*/
double update_confidence(double prior, std::span<const Evidence> evidence, const LedgerConfig& config);

/*
{
  "責務": { "EvidenceLedger": "仮説（#418）ごとの証拠と反例（Negative evidence）を追加された順に保持する" },
  "補足": ["棄却された仮説（#418）の証拠も消さない。系譜と再提案の防止に使う"]
}
*/
class EvidenceLedger {
  public:
    /*
    {
      "責務": { "add": "証拠を検査して台帳へ追加する" },
      "引数": { "evidence": "追加する証拠" },
      "エラー": { "std::invalid_argument": "strength が [0,1] の外、または独立性グループが空" },
      "副作用": ["台帳へ追加する"]
    }
    */
    void add(Evidence evidence);

    /*
    {
      "責務": { "for_hypothesis": "1仮説（#418）の証拠を追加された順に返す" },
      "引数": { "hypothesis_id": "対象の仮説（#418）の識別子" },
      "戻り値": { "evidence": "その仮説（#418）の証拠の列（コピー）" }
    }
    */
    std::vector<Evidence> for_hypothesis(std::uint32_t hypothesis_id) const;

    /*
    {
      "責務": { "counterexamples": "1仮説（#418）の反証（Refute）の数を返す" },
      "引数": { "hypothesis_id": "対象の仮説（#418）の識別子" },
      "戻り値": { "count": "Refute の証拠の数" }
    }
    */
    std::size_t counterexamples(std::uint32_t hypothesis_id) const;

  private:
    std::vector<Evidence> items_;
};

} /* namespace kadoka::melancholy */
