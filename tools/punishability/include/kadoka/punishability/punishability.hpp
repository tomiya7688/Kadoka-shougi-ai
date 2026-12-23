#pragma once

#include <optional>
#include <span>
#include <string>

namespace kadoka::punishability {

// 教師sourceの識別名。反事実の再評価で見つけた罰せられやすさであることを示す（#298）
inline constexpr const char* kSourceCounterfactual = "counterfactual";

// 評価値の下限。手の評価と応手の評価はいずれも手番側から見た値で、-1以上1以下に入る（#298）
inline constexpr double kValueMin = -1.0;

// 評価値の上限。手番側から見た値の上限（#298）
inline constexpr double kValueMax = 1.0;

/*
{
  "責務": { "PunishabilityConfig": "罰せる度合いを教師にする採用条件を保持する" },
  "フィールド": {
    "min_degree": "採用する最低の度合い（0以上1以下の有限値）。初期値0.5は#264の採用閾値と同じ桁で、#298の実測後に見直す"
  },
  "処理": ["既定値を min_degree = 0.5 として保持する"],
  "補足": ["度合いが min_degree 未満の手は教師にしない（#298）"]
}
*/
struct PunishabilityConfig {
    double min_degree{0.5};
};

/*
{
  "責務": { "PunishabilityTarget": "採用された罰せられやすさの教師1件を保持する" },
  "フィールド": {
    "candidate_action": "罰せられ得る候補手（手の表記）",
    "degree": "正規化した罰せる度合い（0より大きく1以下）",
    "weight": "学習時の重み。度合いと同じ値",
    "source": "教師の出所。反事実の再評価では counterfactual"
  },
  "補足": ["教師の値は観測結果ではなく、再評価で得た値から作る（#298）"]
}
*/
struct PunishabilityTarget {
    std::string candidate_action;
    double degree = 0.0;
    double weight = 0.0;
    std::string source = kSourceCounterfactual;
};

/*
{
  "責務": { "punishability_degree": "手の評価と相手の最善応手の評価の差を0以上1以下に正規化した罰せる度合いを求める" },
  "処理": [
    "入力の有限性と範囲を検査する",
    "応手の評価の最小値（相手にとって最も有利な応手の評価）を求める",
    "差（手の評価 - 最小応手評価）を値域の幅 2 で割る",
    "0未満は0、1超は1に切り詰める"
  ],
  "引数": {
    "move_value": "候補手を指した後の局面の評価（手番側から見た値、-1以上1以下）",
    "reply_values": "相手の各応手を指した後の評価（手番側から見た値、-1以上1以下）。空は不可"
  },
  "戻り値": { "degree": "0以上1以下の罰せる度合い" },
  "エラー": { "std::invalid_argument": "値が非有限・範囲外、または応手が空のとき" },
  "補足": [
    "差を値域の幅 2 で割るのは、-1以上1以下の評価差の最大が2であるため（#298）",
    "差が0以下（相手が報復できない）の場合は度合い0とする"
  ]
}
*/
[[nodiscard]] double punishability_degree(double move_value, std::span<const double> reply_values);

/*
{
  "責務": { "validate_punishability_config": "採用条件の値が有限で0以上1以下か検査する" },
  "処理": ["min_degree の有限性と範囲を確認する"],
  "引数": { "config": "検査する採用条件" },
  "戻り値": { "void": "問題がなければ何も返さない" },
  "エラー": { "std::invalid_argument": "min_degree が非有限、または0未満・1超のとき" }
}
*/
void validate_punishability_config(const PunishabilityConfig& config);

/*
{
  "責務": { "to_punishability_target": "候補手の罰せる度合いが閾値以上なら教師1件に変換する" },
  "処理": [
    "採用条件を検査する",
    "罰せる度合いを求める",
    "度合いが0より大きく、かつ min_degree 以上なら重みを度合いとして教師を作る",
    "満たさなければ採用しない"
  ],
  "引数": {
    "candidate_action": "罰せられ得る候補手の表記",
    "move_value": "候補手を指した後の局面の評価（手番側から見た値）",
    "reply_values": "相手の各応手を指した後の評価（手番側から見た値）",
    "config": "採用条件"
  },
  "戻り値": { "target": "採用された教師。採用しない場合は std::nullopt" },
  "エラー": { "std::invalid_argument": "候補手が空、評価が不正、または採用条件が不正なとき" },
  "補足": ["反事実の評価の実行は対象外であり、評価値は呼び出し側が用意する（#298）"]
}
*/
[[nodiscard]] std::optional<PunishabilityTarget> to_punishability_target(const std::string& candidate_action,
                                                                         double move_value,
                                                                         std::span<const double> reply_values,
                                                                         const PunishabilityConfig& config);

} // namespace kadoka::punishability
