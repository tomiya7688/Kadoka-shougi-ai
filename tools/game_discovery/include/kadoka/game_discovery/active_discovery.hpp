#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace kadoka::game_discovery {

/* {
  "責務": {"DiscoveryMode": "学習中の探索的な試行と対局時の既知ルール優先を切り替える"},
  "補足": ["Trainingは探索的、Tournamentは既知ルールを優先する"]
} */
enum class DiscoveryMode : std::uint8_t { Training, Tournament };

/* {
  "責務": {"exploration_beta": "対局目的に応じた情報利得の重みを返す"},
  "処理": ["Trainingなら既定の重みを返す", "Tournamentなら0を返す"],
  "引数": {"mode": "対局目的"},
  "戻り値": {"beta": "情報利得の重み。Trainingは0.5、Tournamentは0（#328）"}
} */
[[nodiscard]] double exploration_beta(DiscoveryMode mode) noexcept;

/* {
  "責務": {"ActionValueInputs": "1つの行動の価値と危険度の入力を保持する"},
  "フィールド": {
    "win_value": "勝率への寄与（有限値）",
    "information_gain": "規則に関する情報利得（0以上）",
    "illegal_risk": "違法と判明する危険（0から1）",
    "catastrophic_risk": "大きな損失に至る危険（0から1）"
  }
} */
struct ActionValueInputs {
    double win_value = 0.0;
    double information_gain = 0.0;
    double illegal_risk = 0.0;
    double catastrophic_risk = 0.0;
};

/* {
  "責務": {"score_action": "勝率・情報利得・危険度から行動のスコアを求める"},
  "処理": [
    "全入力の有限性と範囲を検証する",
    "勝率に情報利得の重み付き値を加える",
    "違法危険と壊滅的危険を引く"
  ],
  "引数": {
    "inputs": "行動の価値と危険度",
    "mode": "対局目的（情報利得の重みを決める）"
  },
  "戻り値": {"score": "行動のスコア"},
  "エラー": {"std::invalid_argument": "非有限値、情報利得が負、危険度が0から1の外"},
  "補足": ["式は WinValue + beta * InformationGain - IllegalRisk - CatastrophicRisk"]
} */
[[nodiscard]] double score_action(const ActionValueInputs& inputs, DiscoveryMode mode);

/* {
  "責務": {"RuleQueryInputs": "規則を調べる価値の入力（戦略上の価値と費用）を保持する"},
  "フィールド": {
    "strategic_value": "規則が分かった時の勝率改善の期待値（0以上）",
    "interaction_cost": "環境との相互作用の費用（0以上）",
    "compute_cost": "計算の費用（0以上）"
  }
} */
struct RuleQueryInputs {
    double strategic_value = 0.0;
    double interaction_cost = 0.0;
    double compute_cost = 0.0;
};

/* {
  "責務": {"rule_query_value": "未知の規則を調べる価値を、費用あたりの戦略価値として求める"},
  "処理": [
    "全入力が有限で0以上か検証する",
    "相互作用費用と計算費用の和で戦略価値を割る"
  ],
  "引数": {"inputs": "戦略上の価値と費用"},
  "戻り値": {"value": "規則の調べる価値"},
  "エラー": {"std::invalid_argument": "非有限値、負の値、費用の和が0"},
  "補足": ["費用の和が0の価値は無限大になるため拒否する"]
} */
[[nodiscard]] double rule_query_value(const RuleQueryInputs& inputs);

/* {
  "責務": {"select_rule_to_query": "調べる候補の中から、規則を調べる価値が最大の候補の位置を選ぶ"},
  "処理": [
    "全候補の入力を rule_query_value で検証しながら価値を求める",
    "価値が最大の位置を選ぶ。同点なら先頭に近い位置を選ぶ"
  ],
  "引数": {"candidates": "調べる候補ごとの戦略上の価値と費用"},
  "戻り値": {"index": "選んだ候補の位置。候補が空なら空"},
  "エラー": {"std::invalid_argument": "いずれかの候補の入力が不正（rule_query_value と同じ）"},
  "補足": ["どの規則を先に調べるかの選択だけを担う。候補の列挙はゲーム側の Adapter の仕事（#328 の依存先）"]
} */
[[nodiscard]] std::optional<std::size_t> select_rule_to_query(const std::vector<RuleQueryInputs>& candidates);

/* {
  "責務": {"kRecoveryThreshold": "ルール変更後に精度が回復したとみなす正解率の下限（0.9、#328）"}
} */
inline constexpr double kRecoveryThreshold = 0.9; // 回復の判定に使う正解率。#328

/* {
  "責務": {"interactions_to_recover": "ルール変更後、正解率が閾値に達するまでの相互作用数を求める"},
  "処理": [
    "閾値と各正解率の範囲を検証する",
    "先頭から順に正解率が閾値以上になった最初の位置を探す"
  ],
  "引数": {
    "accuracy_after_change": "変更後の相互作用ごとの正解率（0から1）",
    "threshold": "回復とみなす正解率の下限（0より大きく1以下）"
  },
  "戻り値": {"interactions": "閾値に達するまでの相互作用数（先頭の要素は1回目の相互作用後）。達しなければ空"},
  "エラー": {"std::invalid_argument": "閾値や正解率が範囲外、または非有限値"},
  "補足": ["RulePlasticityの速さを測る指標。変更前の知識に固執した場合は空になりうる"]
} */
[[nodiscard]] std::optional<std::size_t> interactions_to_recover(const std::vector<double>& accuracy_after_change,
                                                                 double threshold = kRecoveryThreshold);

} // namespace kadoka::game_discovery
