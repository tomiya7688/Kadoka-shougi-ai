#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::counterfactual {

// 反事実の学習材料の source 表記。通常の観測 sample と区別するために使う。
inline constexpr const char* kSourceCounterfactual = "counterfactual";

/*
{
  "責務": {
    "CandidateEvaluation": "1つの候補手の推定評価を、推定器・信頼度・不確かさ・探索量とともに保持する"
  },
  "フィールド": {
    "candidate_action": "候補手のUSI表記（空不可）",
    "estimated_return": "手番側から見た推定の結果。有限で -1 以上 1 以下",
    "uncertainty": "推定の不確かさ。有限で 0 以上 1 以下。省略不可（無いものは保存も学習材料化もしない）",
    "estimator": "推定器の識別子（search・reanalysis・ensemble などの名前。空不可）",
    "confidence": "推定の信頼度。有限で 0 以上 1 以下",
    "search_budget": "推定に使った探索量（1以上）",
    "hindsight_result": "対局の事後結果（1は勝ち、0は引き分け、-1は負け）。任意。推定値の計算には使わない"
  },
  "補足": [
    "hindsight_result は事後の実績であり、反事実の真値ではない。負けた後に別の手が勝ちだったと短絡しない（#264）",
    "信頼度 confidence と不確かさ uncertainty は別々の値として保持する（#264）"
  ]
}
*/
struct CandidateEvaluation {
    std::string candidate_action{};
    double estimated_return{0.0};
    std::optional<double> uncertainty{};
    std::string estimator{};
    double confidence{0.0};
    std::size_t search_budget{0};
    std::optional<int> hindsight_result{};
};

/*
{
  "責務": {
    "CounterfactualRecord": "1局面について、実際に指した手と指さなかった候補手の評価を分けて保持する"
  },
  "フィールド": {
    "position_sfen": "評価した局面のSFEN（空不可）",
    "observed_action": "実際に指した手の評価（観測。反事実ではない）",
    "unplayed_candidates": "指さなかった候補手の評価の一覧（observed_action と同じ手は含めない。同じ手の重複も不可）"
  }
}
*/
struct CounterfactualRecord {
    std::string position_sfen{};
    CandidateEvaluation observed_action{};
    std::vector<CandidateEvaluation> unplayed_candidates{};
};

/*
{
  "責務": {
    "UnplayedValue": "指さなかった候補手の評価を重み付きで集計した結果を表す"
  },
  "フィールド": {
    "has_value": "重みの合計が正で、weighted_return が意味を持つ場合に真",
    "weighted_return": "重み付き平均の推定結果（has_value が真のときだけ意味を持つ）",
    "total_weight": "候補の重みの合計（0以上）",
    "count": "集計した指さなかった候補の件数"
  }
}
*/
struct UnplayedValue {
    bool has_value{false};
    double weighted_return{0.0};
    double total_weight{0.0};
    std::size_t count{0};
};

/*
{
  "責務": {
    "TargetConfig": "反事実の候補を学習材料にする採用条件を保持する"
  },
  "フィールド": {
    "min_confidence": "採用する最低の信頼度（0以上1以下の有限値。既定 0.5 は #264 で決めた値で、学習基盤の検証後に見直す）",
    "max_uncertainty": "採用する最大の不確かさ（0以上1以下の有限値。既定 0.5 は #264 で決めた値で、学習基盤の検証後に見直す）",
    "min_search_budget": "採用する最低の探索量（1以上。既定 1 は #264 で決めた値で、探索量の桁は評価計算の実装時に見直す）"
  },
  "補足": [
    "採用条件には常に confidence が 0 より大きいことを含む（重みが 0 の教師を作らない）"
  ]
}
*/
struct TargetConfig {
    double min_confidence{0.5};
    double max_uncertainty{0.5};
    std::size_t min_search_budget{1};
};

/*
{
  "責務": {
    "CounterfactualTarget": "採用された反事実の候補1件を、学習材料の形で保持する"
  },
  "フィールド": {
    "position_sfen": "局面のSFEN",
    "candidate_action": "教師の対象となる指さなかった候補手のUSI表記",
    "estimator": "推定値を出した推定器の識別子",
    "target_return": "教師の値（推定の結果。-1以上1以下）",
    "uncertainty": "推定の不確かさ（0以上1以下）。学習側で損失の重みに使える",
    "weight": "教師の重み（confidence / (1 + uncertainty)）",
    "source": "常に kSourceCounterfactual。観測 sample と区別する"
  }
}
*/
struct CounterfactualTarget {
    std::string position_sfen{};
    std::string candidate_action{};
    std::string estimator{};
    double target_return{0.0};
    double uncertainty{0.0};
    double weight{0.0};
    std::string source{kSourceCounterfactual};
};

/*
{
  "責務": {
    "TargetConversion": "1局面の変換結果（採用した教師と、条件を満たさず捨てた件数）を保持する"
  },
  "フィールド": {
    "targets": "採用した教師の一覧（指さなかった候補の順）",
    "rejected": "採用条件を満たさず捨てた指さなかった候補の件数"
  }
}
*/
struct TargetConversion {
    std::vector<CounterfactualTarget> targets{};
    std::size_t rejected{0};
};

/*
{
  "責務": {
    "validate_evaluation": "1つの候補手の評価が有効か検査し、不正なら例外にする"
  },
  "処理": [
    "候補手と推定器の識別子が空でないか確認する",
    "推定の結果・信頼度・不確かさが有限で範囲内か確認する（不確かさは省略不可）",
    "探索量が1以上か、事後結果があれば -1・0・1 のいずれかか確認する"
  ],
  "引数": {
    "evaluation": "検査する候補手の評価"
  },
  "戻り値": {},
  "副作用": {},
  "エラー": {
    "std::invalid_argument": "いずれかの項目が不正、または不確かさが省略されている"
  }
}
*/
void validate_evaluation(const CandidateEvaluation& evaluation);

/*
{
  "責務": {
    "validate_record": "局面の評価記録が有効か検査し、不正なら例外にする"
  },
  "処理": [
    "局面のSFENが空でないか確認する",
    "実際に指した手の評価を検査する",
    "指さなかった候補の各評価を検査する",
    "指さなかった候補が実際に指した手と同じでないこと、候補同士で重複しないことを確認する"
  ],
  "引数": {
    "record": "検査する評価記録"
  },
  "戻り値": {},
  "副作用": {},
  "エラー": {
    "std::invalid_argument": "局面が空、いずれかの評価が不正、または同じ手が重複している"
  }
}
*/
void validate_record(const CounterfactualRecord& record);

/*
{
  "責務": {
    "counterfactual_weight": "1つの候補手の集計・教師に使う重みを返す"
  },
  "処理": [
    "評価が有効か検査する",
    "重みを confidence / (1 + uncertainty) として計算する。信頼度が高く不確かさが小さいほど大きくなる"
  ],
  "引数": {
    "evaluation": "重みを求める候補手の評価"
  },
  "戻り値": {
    "weight": "0以上の重み"
  },
  "副作用": {},
  "エラー": {
    "std::invalid_argument": "評価が不正、または不確かさが省略されている"
  },
  "補足": [
    "重みの式は #264 で決めた値である。信頼度 0 の候補の重みは 0 になる"
  ]
}
*/
double counterfactual_weight(const CandidateEvaluation& evaluation);

/*
{
  "責務": {
    "aggregate_unplayed_value": "指さなかった候補手の推定結果を重み付き平均で集計する。実際に指した手は集計に含めない"
  },
  "処理": [
    "記録が有効か検査する",
    "各指さなかった候補の重みと、重みを掛けた推定結果を合算する",
    "重みの合計が正なら重み付き平均を求め、0 なら値なしとする"
  ],
  "引数": {
    "record": "集計する評価記録"
  },
  "戻り値": {
    "value": "集計結果（件数・重みの合計・重み付き平均・値の有無）"
  },
  "副作用": {},
  "エラー": {
    "std::invalid_argument": "記録が不正"
  },
  "補足": [
    "指さなかった候補が無い場合は has_value が偽になる",
    "hindsight_result は集計に使わない"
  ]
}
*/
UnplayedValue aggregate_unplayed_value(const CounterfactualRecord& record);

/*
{
  "責務": {
    "validate_target_config": "採用条件の値が有効か検査し、不正なら例外にする"
  },
  "処理": [
    "最低信頼度と最大不確かさが有限で 0 以上 1 以下か確認する",
    "最低探索量が 1 以上か確認する"
  ],
  "引数": {
    "config": "検査する採用条件"
  },
  "戻り値": {},
  "副作用": {},
  "エラー": {
    "std::invalid_argument": "いずれかの値が範囲外または非有限"
  }
}
*/
void validate_target_config(const TargetConfig& config);

/*
{
  "責務": {
    "to_training_targets": "指さなかった候補手を、採用条件を満たすものだけ学習材料へ変換する。実際に指した手は変換しない"
  },
  "処理": [
    "採用条件と記録が有効か検査する",
    "指さなかった候補ごとに、信頼度が最低値以上（かつ 0 より大きい）、不確かさが最大値以下、探索量が最低値以上かを確認する",
    "条件を満たす候補を教師にし、条件を満たさない候補は rejected に数える"
  ],
  "引数": {
    "record": "変換する評価記録",
    "config": "採用条件"
  },
  "戻り値": {
    "conversion": "採用した教師と捨てた件数"
  },
  "副作用": {},
  "エラー": {
    "std::invalid_argument": "採用条件または記録が不正"
  },
  "補足": [
    "教師の値は推定の結果そのものを使う。事後の実績 hindsight_result は教師の値にしない（#264）",
    "評価の計算（探索）と学習本体への接続は未実装（依存: 学習基盤 / Core）。この関数は計算済みの評価だけを受け取る"
  ]
}
*/
TargetConversion to_training_targets(const CounterfactualRecord& record, const TargetConfig& config);

} // namespace kadoka::counterfactual
