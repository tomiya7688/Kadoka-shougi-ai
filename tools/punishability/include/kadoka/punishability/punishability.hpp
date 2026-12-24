#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::punishability {

// 教師sourceの識別名。実戦で実際に咎められたことを示す（#298）
inline constexpr const char* kSourceObserved = "observed";

// 教師sourceの識別名。反事実の再評価で見つけた罰せられやすさであることを示す（#298）
inline constexpr const char* kSourceCounterfactual = "counterfactual";

// 教師sourceの識別名。詰みや強制手順など証明に近い根拠で罰せられることを示す（#298）
inline constexpr const char* kSourceProven = "proven";

// 評価値の下限。手の評価と応手の評価はいずれも手番側から見た値で、-1以上1以下に入る（#298）
inline constexpr double kValueMin = -1.0;

// 評価値の上限。手番側から見た値の上限（#298）
inline constexpr double kValueMax = 1.0;

// 閾値に近い手とみなす、閾値からの距離の上限。サンプリングの優先度3で使う。仮の値で、#298の実測後に決める（#298）
inline constexpr double kNearBoundaryWindow = 0.1;

// 評価器の不一致がこの値以上の手を不一致が大きい手とみなす。サンプリングの優先度4で使う。仮の値で、#298の実測後に決める（#298）
inline constexpr double kDisagreementMin = 0.2;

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
  "責務": { "PunishabilityProvenance": "教師がどの根拠・評価器・探索深さで作られたかを保持する（来歴）" },
  "フィールド": {
    "source": "教師の出所。observed、counterfactual、proven のいずれか",
    "evaluator": "再評価や観測に使った評価器・記録の識別子。空は不可",
    "search_depth": "再評価の探索深さ。0以上（observed は 0 でよい）。counterfactual は 1 以上"
  },
  "補足": ["source を混同しないため、教師ごとに来歴を metadata として残す（#298）"]
}
*/
struct PunishabilityProvenance {
    std::string source;
    std::string evaluator;
    int search_depth = 0;
};

/*
{
  "責務": { "PunishabilityTarget": "採用された罰せられやすさの教師1件を保持する" },
  "フィールド": {
    "candidate_action": "罰せられ得る候補手（手の表記）",
    "degree": "正規化した罰せる度合い（0より大きく1以下）",
    "weight": "学習時の重み。度合いと同じ値",
    "source": "教師の出所。反事実の再評価では counterfactual",
    "provenance": "来歴。未設定なら std::nullopt。attach_provenance で設定する"
  },
  "補足": ["教師の値は観測結果ではなく、再評価で得た値から作る（#298）"]
}
*/
struct PunishabilityTarget {
    std::string candidate_action;
    double degree = 0.0;
    double weight = 0.0;
    std::string source = kSourceCounterfactual;
    std::optional<PunishabilityProvenance> provenance;
};

/*
{
  "責務": { "ReviewedMove": "1つの候補手について、評価器の判定・実戦の結果・反事実の度合いをまとめて保持する" },
  "フィールド": {
    "candidate_action": "候補手の表記。空は不可",
    "safe_by_evaluator": "評価器が安全と判定したか",
    "observed_punished": "実戦で相手に実際に咎められたか",
    "degree": "反事実の罰せる度合い（0以上1以下）"
  },
  "補足": ["hidden false negative の抽出（mine_hidden_false_negatives）の入力に使う（#298）"]
}
*/
struct ReviewedMove {
    std::string candidate_action;
    bool safe_by_evaluator = false;
    bool observed_punished = false;
    double degree = 0.0;
};

/*
{
  "責務": { "SamplingCandidate": "再評価の予算配分（サンプリング）に使う候補手1件の属性を保持する" },
  "フィールド": {
    "candidate_action": "候補手の表記。空は不可",
    "safe_high_confidence": "評価器が高い確信度で安全と判定したか",
    "played_in_practice": "実戦で採用された手か",
    "distance_to_threshold": "罰せる度合いと閾値の差の絶対値（0以上の有限値）",
    "disagreement": "評価器どうしの不一致（0以上1以下）"
  },
  "補足": ["優先度は SamplingPriority の順に決め、同じ優先度では入力の順を保つ（#298）"]
}
*/
struct SamplingCandidate {
    std::string candidate_action;
    bool safe_high_confidence = false;
    bool played_in_practice = false;
    double distance_to_threshold = 0.0;
    double disagreement = 0.0;
};

/*
{
  "責務": { "is_known_source": "教師の出所の識別名が既知（observed、counterfactual、proven）か判定する" },
  "処理": ["3つの既知の識別名と一致するか確認する"],
  "引数": { "source": "判定する出所の識別名" },
  "戻り値": { "result": "既知の識別名なら真" }
}
*/
[[nodiscard]] bool is_known_source(std::string_view source);

/*
{
  "責務": { "validate_provenance": "来歴の値が整合しているか検査する" },
  "処理": [
    "source が既知の識別名か確認する",
    "evaluator が空でないか確認する",
    "search_depth が0以上か確認する",
    "source が counterfactual なら search_depth が1以上か確認する"
  ],
  "引数": { "provenance": "検査する来歴" },
  "戻り値": { "void": "問題がなければ何も返さない" },
  "エラー": { "std::invalid_argument": "上記のいずれかに反するとき" }
}
*/
void validate_provenance(const PunishabilityProvenance& provenance);

/*
{
  "責務": { "attach_provenance": "教師に来歴を設定した新しい教師を返す" },
  "処理": [
    "来歴を検査する",
    "来歴の source が教師の source と一致するか確認する",
    "一致すれば来歴を設定した教師を返す"
  ],
  "引数": {
    "target": "来歴を設定する教師",
    "provenance": "設定する来歴"
  },
  "戻り値": { "target": "来歴を設定した教師" },
  "エラー": { "std::invalid_argument": "来歴が不正、または教師の source と来歴の source が一致しないとき" }
}
*/
[[nodiscard]] PunishabilityTarget attach_provenance(PunishabilityTarget target,
                                                    const PunishabilityProvenance& provenance);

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
  "責務": { "reply_cvar": "相手の応手の評価のうち、相手に有利な下位 alpha 割の平均（CVaR）を求める" },
  "処理": [
    "alpha が 0 より大きく 1 以下か検査する",
    "応手の評価の有限性と範囲を検査する",
    "評価を昇順に並べ、下位 ceil(alpha * 件数) 件の平均を求める（件数は1以上）"
  ],
  "引数": {
    "reply_values": "相手の各応手を指した後の評価（手番側から見た値、-1以上1以下）。空は不可",
    "alpha": "下位の割合（0より大きく1以下）。1で全応手の平均、件数が1件になる小さい値で最悪応手と一致する"
  },
  "戻り値": { "cvar": "下位 alpha 割の平均値（-1以上1以下）" },
  "エラー": { "std::invalid_argument": "alpha が範囲外、応手が空、または評価が不正なとき" },
  "補足": ["浮動小数の誤差で件数が増えないよう、alpha * 件数 から 1e-9 を引いてから切り上げる"]
}
*/
[[nodiscard]] double reply_cvar(std::span<const double> reply_values, double alpha);

/*
{
  "責務": { "punishability_degree_cvar": "手の評価と相手の応手の CVaR の差を0以上1以下の罰せる度合いに正規化する" },
  "処理": [
    "手の評価の有限性と範囲を検査する",
    "reply_cvar で応手の下位 alpha 割の平均を求める",
    "差を値域の幅 2 で割り、0以上1以下に切り詰める"
  ],
  "引数": {
    "move_value": "候補手を指した後の局面の評価（手番側から見た値、-1以上1以下）",
    "reply_values": "相手の各応手を指した後の評価。空は不可",
    "alpha": "CVaR の下位割合（0より大きく1以下）"
  },
  "戻り値": { "degree": "0以上1以下の罰せる度合い" },
  "エラー": { "std::invalid_argument": "入力が不正なとき" },
  "補足": ["alpha を十分小さくすると punishability_degree（最悪応手）と一致する"]
}
*/
[[nodiscard]] double punishability_degree_cvar(double move_value, std::span<const double> reply_values, double alpha);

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

/*
{
  "責務": { "is_hidden_false_negative": "評価器が安全と判定したが実戦では咎められず、反事実では罰せられる手かを判定する" },
  "処理": [
    "評価器が安全と判定し、実戦で咎められていないことを確認する",
    "度合いが0より大きく、かつ min_degree 以上であることを確認する"
  ],
  "引数": {
    "move": "判定する候補手の判定結果",
    "config": "採用条件（min_degree）"
  },
  "戻り値": { "result": "hidden false negative なら真" },
  "エラー": { "std::invalid_argument": "候補手の表記が空、度合いが範囲外、または採用条件が不正なとき" },
  "補足": ["安全と誤判定した手を教師にするための抽出であり、浅い探索だけが危険と判定した手（false positive 候補）は対象外（#298）"]
}
*/
[[nodiscard]] bool is_hidden_false_negative(const ReviewedMove& move, const PunishabilityConfig& config);

/*
{
  "責務": { "mine_hidden_false_negatives": "候補手の一覧から hidden false negative の候補手名を入力の順に抽出する" },
  "処理": [
    "各候補手を is_hidden_false_negative で判定する",
    "該当した候補手の表記を入力の順に集める"
  ],
  "引数": {
    "moves": "判定結果の一覧",
    "config": "採用条件（min_degree）"
  },
  "戻り値": { "actions": "hidden false negative の候補手の表記の一覧" },
  "エラー": { "std::invalid_argument": "いずれかの入力が不正なとき" }
}
*/
[[nodiscard]] std::vector<std::string> mine_hidden_false_negatives(std::span<const ReviewedMove> moves,
                                                                   const PunishabilityConfig& config);

/*
{
  "責務": { "sample_for_relabeling": "再評価の予算（件数）の中で、優先度の高い候補手から順に選ぶ" },
  "処理": [
    "全候補手の属性を検査する",
    "優先度を付ける: 1 安全判定かつ高確信度、2 実戦採用、3 閾値に近い（距離が kNearBoundaryWindow 以下）、4 評価器の不一致が大きい（kDisagreementMin 以上）",
    "優先度が無い候補手は選ばない",
    "優先度の小さい順に、同じ優先度では入力の順を保って budget 件まで選ぶ"
  ],
  "引数": {
    "candidates": "候補手の属性の一覧",
    "budget": "再評価できる件数の上限"
  },
  "戻り値": { "actions": "再評価に回す候補手の表記の一覧" },
  "エラー": { "std::invalid_argument": "候補手の表記が空、距離が不正、または不一致が範囲外のとき" },
  "補足": ["全合法手を深掘りせず、予算の中で選ぶための規則（#298）。予算 0 なら空を返す"]
}
*/
[[nodiscard]] std::vector<std::string> sample_for_relabeling(std::span<const SamplingCandidate> candidates,
                                                             std::size_t budget);

/*
{
  "責務": { "DepthReview": "同じ候補手を浅い探索と深い探索で再評価した結果を保持する" },
  "フィールド": {
    "candidate_action": "候補手の表記。空は不可",
    "shallow_degree": "浅い探索で求めた罰せる度合い（0以上1以下）",
    "deep_degree": "深い探索で求めた罰せる度合い（0以上1以下）",
    "shallow_depth": "浅い探索の深さ（1以上）",
    "deep_depth": "深い探索の深さ（shallow_depth より大きいこと）"
  },
  "補足": ["false positive 候補（浅い探索だけが危険と判定した手）の抽出に使う（#298）。探索の実行は対象外で、結果は呼び出し側が用意する"]
}
*/
struct DepthReview {
    std::string candidate_action;
    double shallow_degree = 0.0;
    double deep_degree = 0.0;
    int shallow_depth = 0;
    int deep_depth = 0;
};

/*
{
  "責務": { "is_false_positive_candidate": "浅い探索では危険と判定され、深い探索では危険と判定されなかった手かを判定する" },
  "処理": [
    "候補手の表記、度合いの範囲、探索の深さ（浅い < 深い）、採用条件を検査する",
    "浅い探索の度合いが採用条件を満たす（0より大きく min_degree 以上）ことを確認する",
    "深い探索の度合いが採用条件を満たさない（危険と判定されない）ことを確認する"
  ],
  "引数": {
    "review": "浅い探索と深い探索の再評価結果",
    "config": "採用条件（min_degree）"
  },
  "戻り値": { "result": "false positive 候補なら真" },
  "エラー": { "std::invalid_argument": "候補手が空、度合いが範囲外、探索の深さが不正、または採用条件が不正なとき" },
  "補足": ["深い探索で安全だった手は、浅い探索の危険判定を誤りとみなす候補であり、安全の教師にはしない（#298）。閾値は min_degree と同じ値を使う（仮の扱い。実測後に見直す）"]
}
*/
[[nodiscard]] bool is_false_positive_candidate(const DepthReview& review, const PunishabilityConfig& config);

/*
{
  "責務": { "mine_false_positive_candidates": "再評価結果の一覧から false positive 候補の候補手名を入力の順に抽出する" },
  "処理": [
    "各結果を is_false_positive_candidate で判定する",
    "該当した候補手の表記を入力の順に集める"
  ],
  "引数": {
    "reviews": "浅い探索と深い探索の再評価結果の一覧",
    "config": "採用条件（min_degree）"
  },
  "戻り値": { "actions": "false positive 候補の候補手の表記の一覧" },
  "エラー": { "std::invalid_argument": "いずれかの入力が不正なとき" }
}
*/
[[nodiscard]] std::vector<std::string> mine_false_positive_candidates(std::span<const DepthReview> reviews,
                                                                      const PunishabilityConfig& config);

} // namespace kadoka::punishability
