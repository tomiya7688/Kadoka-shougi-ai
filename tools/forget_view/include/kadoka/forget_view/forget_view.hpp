#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace kadoka::forget_view {

// 忘却 view の既定の仕様版（MaskSet の生成規則を変えたら上げる）。
inline constexpr std::uint32_t kMaskSetVersion = 1;

/*
{
  "責務": { "StateField": "忘却の対象になる観測情報の区分を表す。rule-critical な区分は忘却できない" },
  "区分": {
    "CanonicalBoard・Hands・SideToMove・PromotionState・RepetitionState・LegalMoveValidation・ClockContract": "rule-critical。忘却の対象にしない（NeverForget）",
    "BoardRegion": "評価器へ渡す盤面の一部領域（合法手生成には使わない）",
    "PieceValueFeature・MaterialFeature・ControlFeature・MobilityFeature・KingSafetyFeature": "評価 feature の群",
    "HistoryContext": "N 手以前の履歴・文脈",
    "OpeningKnowledge・RetrievalMemory・SearchEvidenceDetail": "定跡・検索された記憶・深い探索の根拠"
  },
  "補足": ["数値は保存形式に使わない（Issue #392 の区分名に合わせた内部表現）"]
}
*/
enum class StateField : std::uint8_t {
    CanonicalBoard,
    Hands,
    SideToMove,
    PromotionState,
    RepetitionState,
    LegalMoveValidation,
    ClockContract,
    BoardRegion,
    PieceValueFeature,
    MaterialFeature,
    ControlFeature,
    MobilityFeature,
    KingSafetyFeature,
    HistoryContext,
    OpeningKnowledge,
    RetrievalMemory,
    SearchEvidenceDetail,
};

/*
{
  "責務": { "ForgetType": "忘却の種類を表す。v0 の Forget Types（Region・Feature・History・Search Detail・Memory）を含む" },
  "区分": {
    "Region": "盤面の一部を評価器から隠す",
    "History": "N 手以前の履歴を文脈から切る",
    "PieceValue": "駒価値の feature を隠す",
    "Control・Mobility・KingSafetyFeature・MaterialFeature": "評価 feature の群を隠す",
    "OpeningKnowledge・RetrievalMemory": "定跡・検索記憶を部分的に無効化する",
    "SearchEvidenceDetail": "深い探索の根拠を使わず要約だけにする"
  }
}
*/
enum class ForgetType : std::uint8_t {
    Region,
    History,
    PieceValue,
    Control,
    Mobility,
    KingSafetyFeature,
    MaterialFeature,
    OpeningKnowledge,
    RetrievalMemory,
    SearchEvidenceDetail,
};

/*
{
  "責務": { "MaskCheck": "InformationMask の検査結果。Ok 以外は拒否理由を表す" },
  "区分": {
    "Ok": "検査に通った",
    "RuleCriticalField": "rule-critical な区分を忘却しようとした（NeverForget 違反）",
    "FieldTypeMismatch": "忘却の種類と区分が対応していない",
    "SeverityOutOfRange": "severity が (0, 1] の外にある、または有限でない"
  }
}
*/
enum class MaskCheck : std::uint8_t {
    Ok,
    RuleCriticalField,
    FieldTypeMismatch,
    SeverityOutOfRange,
};

/*
{
  "責務": { "InformationMask": "1 つの忘却を表す。対象区分・種類・強さ・乱数の種を保持する" },
  "フィールド": {
    "type": "忘却の種類",
    "field": "忘却する観測情報の区分。type に対応する区分であること",
    "target": "対象の番号。Region は盤面領域番号、History は切る手数、それ以外は 0",
    "severity": "忘却の強さ。(0, 1] の有限値",
    "seed": "この mask を再現するための乱数の種"
  },
  "補足": ["rule-critical な区分は field に指定できない（validate_mask で拒否）"]
}
*/
struct InformationMask {
    ForgetType type{ForgetType::Region};
    StateField field{StateField::BoardRegion};
    std::uint32_t target{0};
    double severity{0.0};
    std::uint64_t seed{0};
};

/*
{
  "責務": { "ForgetConfig": "忘却 view の生成と予算の設定を保持する" },
  "フィールド": {
    "max_views": "full view を含む view 数の上限。v0 は 8（Issue #392 の公式 v0）",
    "severity_cap": "各 mask の severity の上限。(0, 1]（仮の値 #392）",
    "enabled_types": "生成に使う忘却の種類。既定は v0 の Forget Types（#392）",
    "history_cut_plies": "History 忘却で切る手数（仮の値 #392）",
    "region_count": "Region 忘却の盤面領域数（仮の値 #392）"
  },
  "補足": ["設定値は同じ値なら同じ MaskSet になる。hash_forget_config で識別する"]
}
*/
struct ForgetConfig {
    std::uint32_t max_views{8};
    double severity_cap{0.5};
    std::vector<ForgetType> enabled_types{
        ForgetType::Region,
        ForgetType::MaterialFeature,
        ForgetType::Control,
        ForgetType::Mobility,
        ForgetType::KingSafetyFeature,
        ForgetType::History,
        ForgetType::SearchEvidenceDetail,
        ForgetType::OpeningKnowledge,
        ForgetType::RetrievalMemory,
    };
    std::uint32_t history_cut_plies{8};
    std::uint32_t region_count{9};
};

/*
{
  "責務": { "MaskedView": "1 つの view を表す。mask が無ければ full view（忘却なし）" },
  "フィールド": {
    "mask": "view に適用する唯一の主要な忘却。full view では無い"
  },
  "補足": ["1 view につき主要な忘却は 1 つまで（ForgetBudget の v0 規則）"]
}
*/
struct MaskedView {
    std::optional<InformationMask> mask;
};

/*
{
  "責務": { "MaskSet": "同一局面・同一設定から決定的に作られる view の集合を保持する" },
  "フィールド": {
    "version": "生成規則の版（kMaskSetVersion）",
    "position_key": "正本局面の識別子。呼び出し側が与える",
    "config_hash": "ForgetConfig の識別値（hash_forget_config）",
    "seed": "生成に使った乱数の種",
    "views": "views[0] は必ず full view（mask なし）。以降は忘却 view"
  },
  "補足": ["同じ (position_key, config_hash, version, seed) からは同じ MaskSet が作られる"]
}
*/
struct MaskSet {
    std::uint32_t version{kMaskSetVersion};
    std::uint64_t position_key{0};
    std::uint64_t config_hash{0};
    std::uint64_t seed{0};
    std::vector<MaskedView> views;
};

/*
{
  "責務": { "ViewScores": "候補手ごとに、各 view での評価値を保持する（行が view、列が候補手）" },
  "フィールド": {
    "scores": "scores[v][a] は view v での候補 a の評価値。有限値で、view 0 が full view",
    "候補の並び": "全 view で同じ候補順を使う"
  },
  "補足": ["評価値の単位は呼び出し側が決める。robust_forget_scores は bounded_weight で上限を制限する"]
}
*/
struct ViewScores {
    std::vector<std::vector<double>> scores;
};

/*
{
  "責務": { "RobustConfig": "頑健性の補正の係数を保持する（仮の値 #392）" },
  "フィールド": {
    "lambda": "分散に掛ける罰則の係数。0 以上",
    "mu": "合意（ForgottenConsensus）に掛ける加点の係数。0 以上",
    "bounded_weight": "最終補正の上限の重み。[0, 1]。BaseScore との二重計上を抑える"
  }
}
*/
struct RobustConfig {
    double lambda{0.5};
    double mu{0.25};
    double bounded_weight{0.1};
};

// 以下の関数は、局面を変更せず、同じ入力から同じ結果を返す純粋関数である。

/*
{
  "責務": { "is_rule_critical": "区分が rule-critical（忘却してはならない）かを判定する（NeverForget 契約）" },
  "引数": { "field": "判定する区分" },
  "戻り値": { "critical": "rule-critical なら true" }
}
*/
[[nodiscard]] bool is_rule_critical(StateField field);

/*
{
  "責務": { "field_for": "忘却の種類に対応する観測区分を返す" },
  "引数": { "type": "忘却の種類" },
  "戻り値": { "field": "対応する区分" }
}
*/
[[nodiscard]] StateField field_for(ForgetType type);

/*
{
  "責務": { "validate_mask": "InformationMask が NeverForget 契約と型・強さの規則に従うかを検査する" },
  "処理": [
    "field が rule-critical なら RuleCriticalField",
    "field が type に対応しなければ FieldTypeMismatch",
    "severity が有限かつ (0, 1] の外なら SeverityOutOfRange",
    "上記に当たらなければ Ok"
  ],
  "引数": { "mask": "検査する mask" },
  "戻り値": { "result": "検査結果" }
}
*/
[[nodiscard]] MaskCheck validate_mask(const InformationMask& mask);

/*
{
  "責務": { "mask_check_name": "MaskCheck を検査名の文字列に変換する（テストと報告に使う）" },
  "引数": { "result": "検査結果" },
  "戻り値": { "name": "検査結果の英語名" }
}
*/
[[nodiscard]] const char* mask_check_name(MaskCheck result);

/*
{
  "責務": { "hash_forget_config": "ForgetConfig の全フィールドから 64bit の識別値を作る" },
  "処理": ["各フィールドを固定の順で混ぜ合わせる。double はビット表現で扱う"],
  "引数": { "config": "識別する設定" },
  "戻り値": { "hash": "設定の識別値。同じ設定なら同じ値" }
}
*/
[[nodiscard]] std::uint64_t hash_forget_config(const ForgetConfig& config);

/*
{
  "責務": { "validate_config": "ForgetConfig の予算と値の範囲を検査し、違反は例外にする" },
  "処理": [
    "max_views は 1 以上",
    "severity_cap は (0, 1] の有限値",
    "enabled_types は空でなく、rule-critical な区分に対応する種類を含まない（すべて対応する）",
    "region_count は 1 以上、history_cut_plies は 1 以上"
  ],
  "引数": { "config": "検査する設定" },
  "副作用": { "なし": "設定は変更しない" },
  "エラー": { "std::invalid_argument": "上記のいずれかに違反したとき" }
}
*/
void validate_config(const ForgetConfig& config);

/*
{
  "責務": { "generate_mask_set": "正本局面の識別子と設定から、決定的に MaskSet を作る（候補手に依存しない）" },
  "処理": [
    "views[0] を full view とする",
    "残りの max_views - 1 個の view に、enabled_types から seed 付きで 1 つずつ mask を割り当てる",
    "各 mask の対象番号と seed を (position_key, config_hash, version, seed, view 番号) から求める",
    "作った各 mask は validate_mask に通す"
  ],
  "引数": {
    "position_key": "正本局面の識別子",
    "config": "忘却の設定",
    "seed": "生成の乱数の種"
  },
  "戻り値": { "mask_set": "決定的に作られた MaskSet" },
  "副作用": { "なし": "引数を変更しない" },
  "エラー": { "std::invalid_argument": "validate_config に違反したとき" }
}
*/
[[nodiscard]] MaskSet generate_mask_set(std::uint64_t position_key, const ForgetConfig& config, std::uint64_t seed);

/*
{
  "責務": { "validate_view_scores": "ViewScores の形（view 数・候補数・有限値）を検査する" },
  "処理": ["views が 1 以上、全 view の候補数が同じ、候補数が 1 以上、すべての値が有限"],
  "引数": { "view_scores": "検査する評価値" },
  "副作用": { "なし": "引数を変更しない" },
  "エラー": { "std::invalid_argument": "上記のいずれかに違反したとき" }
}
*/
void validate_view_scores(const ViewScores& view_scores);

/*
{
  "責務": { "competition_ranks": "1 つの view の候補評価値から、1 始まりの競技順位（同点は同順位）を求める" },
  "処理": ["各候補の順位は 1 + そのview で自分より厳密に高い候補の数"],
  "引数": { "scores": "候補ごとの評価値（有限値）" },
  "戻り値": { "ranks": "候補ごとの順位" }
}
*/
[[nodiscard]] std::vector<std::size_t> competition_ranks(const std::vector<double>& scores);

/*
{
  "責務": { "invariance": "候補 a の順位が、full view からどれだけ動かないかを [0, 1] で測る（Invariance(a)）" },
  "処理": [
    "候補数が 1 以下なら 1.0",
    "忘却 view ごとの |順位 - full 順位| の平均を求め、(候補数 - 1) で割る",
    "1 から引き、[0, 1] に丸める"
  ],
  "引数": {
    "view_scores": "評価値（検査済みとする）",
    "candidate": "候補の番号"
  },
  "戻り値": { "value": "1 に近いほど順位が保たれる" },
  "エラー": { "std::invalid_argument": "candidate が範囲外、または view_scores が不正" }
}
*/
[[nodiscard]] double invariance(const ViewScores& view_scores, std::size_t candidate);

/*
{
  "責務": { "collapse_sensitivity": "1 つの忘却 view で候補順位がどれだけ崩れたかを [0, 1] で測る（Sensitivity）" },
  "処理": [
    "候補数が 1 以下なら 0",
    "全候補の |view の順位 - full の順位| の合計を、floor(候補数^2 / 2) で割る",
    "[0, 1] に丸める"
  ],
  "引数": {
    "view_scores": "評価値（検査済みとする）",
    "view": "忘却 view の番号（1 以上）"
  },
  "戻り値": { "value": "大きいほど、その情報への判断の依存が強い" },
  "エラー": { "std::invalid_argument": "view が 1 未満または範囲外、または view_scores が不正" }
}
*/
[[nodiscard]] double collapse_sensitivity(const ViewScores& view_scores, std::size_t view);

/*
{
  "責務": { "forgotten_consensus": "忘却 view の多くで 1 位に残る候補ほど高い合意値を返す（ForgottenConsensus）" },
  "処理": [
    "忘却 view（1 以上）ごとに、その view の順位 1 の候補へ 1 を加える（同点は全員に加える）",
    "加算値を忘却 view の数で割る"
  ],
  "引数": { "view_scores": "評価値（検査済みとする）" },
  "戻り値": { "consensus": "候補ごとの合意値 [0, 1]。忘却 view が無ければ全て 0" },
  "エラー": { "std::invalid_argument": "view_scores が不正" }
}
*/
[[nodiscard]] std::vector<double> forgotten_consensus(const ViewScores& view_scores);

/*
{
  "責務": { "robust_forget_scores": "忘却 view 間の平均・分散・合意から、候補ごとの頑健性スコアを求める（RobustForgetScore）" },
  "処理": [
    "忘却 view（1 以上）の評価値の平均 mean と母分散 variance を候補ごとに求める",
    "RobustForgetScore(a) = mean - lambda * variance + mu * consensus(a)",
    "忘却 view が無いときは full view の値を平均とし、分散と合意は 0 とする"
  ],
  "引数": {
    "view_scores": "評価値（検査済みとする）",
    "config": "係数"
  },
  "戻り値": { "scores": "候補ごとのスコア" },
  "エラー": { "std::invalid_argument": "係数が負・非有限、または view_scores が不正" }
}
*/
[[nodiscard]] std::vector<double> robust_forget_scores(const ViewScores& view_scores, const RobustConfig& config);

/*
{
  "責務": { "final_scores": "基礎評価値に、上限つきの頑健性補正を足して最終スコアを求める（FinalScore）" },
  "処理": [
    "補正 = bounded_weight * clamp(RobustForgetScore(a), -1, 1)",
    "FinalScore(a) = base[a] + 補正"
  ],
  "引数": {
    "base": "候補ごとの基礎評価値（有限値）",
    "view_scores": "評価値（検査済みとする）。候補数は base と一致すること",
    "config": "係数と上限の重み（bounded_weight は [0, 1]）"
  },
  "戻り値": { "scores": "候補ごとの最終スコア" },
  "エラー": { "std::invalid_argument": "候補数が一致しない、重みが範囲外、または係数が不正" }
}
*/
[[nodiscard]] std::vector<double> final_scores(const std::vector<double>& base, const ViewScores& view_scores,
                                               const RobustConfig& config);

/*
{
  "責務": { "PureReference": "Pure / Reference の純粋関数の名前に対応する識別子を表す（Issue #392）" },
  "区分": {
    "RegionForgetting": "pure_region_forgetting_v1",
    "FeatureForgetting": "pure_feature_forgetting_v1",
    "HistoryForgetting": "pure_history_forgetting_v1",
    "SearchDetailForgetting": "pure_search_detail_forgetting_v1",
    "ForgottenConsensus": "pure_forgotten_consensus_v1",
    "ForgetInvariance": "pure_forget_invariance_v1"
  },
  "補足": ["名前は報告と照合に使う。対応する関数の意味を変えたら版を上げる"]
}
*/
enum class PureReference : std::uint8_t {
    RegionForgetting,
    FeatureForgetting,
    HistoryForgetting,
    SearchDetailForgetting,
    ForgottenConsensus,
    ForgetInvariance,
};

/*
{
  "責務": { "pure_reference_name": "PureReference を参照名の文字列に変換する" },
  "引数": { "reference": "参照の識別子" },
  "戻り値": { "name": "pure_*_v1 形式の参照名" }
}
*/
[[nodiscard]] const char* pure_reference_name(PureReference reference);

/*
{
  "責務": { "field_visible": "1 つの view で、観測区分が評価器から見えるかを判定する（MaskedObservation の可視性）" },
  "処理": [
    "rule-critical な区分は常に見える（NeverForget）",
    "view に mask があり、その mask の区分と一致すれば見えない",
    "それ以外は見える"
  ],
  "引数": {
    "view": "判定する view",
    "field": "判定する観測区分"
  },
  "戻り値": { "visible": "見えるなら true" },
  "副作用": { "なし": "引数を変更しない" },
  "補足": [
    "隠した区分は欠損であり、0 や空の値として扱ってはならない（呼び出し側の責務）",
    "severity は可視性に使わない。部分的な隠し方は仕様不足（#392）のため未定義"
  ]
}
*/
[[nodiscard]] bool field_visible(const MaskedView& view, StateField field);

/*
{
  "責務": { "observe_value": "観測値を view で見える場合だけ返し、隠した区分は欠損（空）として返す。欠損を 0 と混同しないための関数（Issue #392）" },
  "処理": [
    "value が有限値でなければ std::invalid_argument を投げる",
    "field_visible が false なら空（欠損）を返す",
    "見える場合は value をそのまま返す"
  ],
  "引数": {
    "view": "判定に使う view",
    "field": "観測する区分",
    "value": "評価器が持つ観測値（有限値）"
  },
  "戻り値": { "observation": "見える場合は値、隠した場合は std::nullopt" },
  "副作用": { "なし": "引数を変更しない" },
  "エラー": { "std::invalid_argument": "value が有限値でないとき" },
  "補足": ["欠損は 0 ではないため、呼び出し側は std::nullopt を未観測として扱う（#392 の欠損規則）"]
}
*/
[[nodiscard]] std::optional<double> observe_value(const MaskedView& view, StateField field, double value);

/*
{
  "責務": { "within_budget": "MaskSet が ForgetBudget（v0 の予算）に収まるかを判定する" },
  "処理": [
    "validate_config で設定を検査する（違反は例外）",
    "config_hash が設定の識別値と一致し、view 数が 1 以上 max_views 以下",
    "views[0] は mask を持たない full view",
    "以降の各 view は mask を 1 つだけ持ち、validate_mask が Ok、種類が enabled_types に含まれ、severity が severity_cap 以下"
  ],
  "引数": {
    "mask_set": "判定する MaskSet",
    "config": "予算を定める設定"
  },
  "戻り値": { "ok": "予算に収まるなら true" },
  "副作用": { "なし": "引数を変更しない" },
  "エラー": { "std::invalid_argument": "config が validate_config に違反したとき" }
}
*/
[[nodiscard]] bool within_budget(const MaskSet& mask_set, const ForgetConfig& config);

/*
{
  "責務": { "kEvaluatorInputField": "評価器の入力区分の既定値。main の静的評価は駒価値（MaterialEvaluator）だけを使うため PieceValueFeature とする（Issue #392 の仮の値）" },
  "補足": ["評価器の入力区分は rule-critical な区分にしない。Material 以外の feature を評価器へ入れる時は版を上げて見直す"]
}
*/
inline constexpr StateField kEvaluatorInputField = StateField::PieceValueFeature; // 仮の値 #392

/*
{
  "責務": { "MaskedEvaluatorView": "評価器へ渡す直前の駒価値の入力を表す。隠したかどうかの結果を保持する（Issue #392）" },
  "フィールド": {
    "material": "駒価値の観測値。隠した場合は欠損（std::nullopt）。0 や空の値で代用しない",
    "hidden_field_count": "隠した評価器の入力区分の数（0 または 1）"
  },
  "補足": ["合法手生成と局面遷移には使わない。評価器へ渡す観測だけに作用させる"]
}
*/
struct MaskedEvaluatorView {
    std::optional<double> material{};
    std::size_t hidden_field_count{0};
};

/*
{
  "責務": { "masked_evaluator_view": "評価器へ渡す直前に、駒価値の観測値を view の mask で隠す（MaskedEvaluatorView、Issue #392）" },
  "処理": [
    "material_value が有限値でなければ拒否する",
    "mask があり severity が [0, 1] の外、または有限でなければ拒否する",
    "mask が無い、severity が 0、または mask の区分が kEvaluatorInputField 以外なら、観測値をそのまま見せる",
    "それ以外（severity が (0, 1]）は区分を隠し、観測値を欠損にする（部分的な隠し方は未定義のため、0 より大きい値は全て隠す #392）"
  ],
  "引数": {
    "view": "評価器へ渡す view",
    "material_value": "駒価値の観測値（有限値）"
  },
  "戻り値": { "masked": "評価器へ渡す直前の入力。隠した数と観測値を含む" },
  "副作用": { "なし": "引数を変更しない" },
  "エラー": { "std::invalid_argument": "material_value が有限でない、または severity が [0, 1] の外・有限でないとき" }
}
*/
[[nodiscard]] MaskedEvaluatorView masked_evaluator_view(const MaskedView& view, double material_value);

/*
{
  "責務": { "ForgetTelemetry": "忘却 view の記録項目。MaskSet の識別子・隠した区分数・ForgetBudget の判定結果の三つに限る（Issue #392）" },
  "フィールド": {
    "mask_set_id": "MaskSet の 64bit 識別値（mask_set_id の戻り値）",
    "hidden_field_count": "その view で隠した評価器の入力区分の数",
    "within_budget": "ForgetBudget（within_budget）の判定結果"
  },
  "補足": ["保存形式は未定義（#392）。この三つ以外の項目は記録しない"]
}
*/
struct ForgetTelemetry {
    std::uint64_t mask_set_id{0};
    std::size_t hidden_field_count{0};
    bool within_budget{false};
};

/*
{
  "責務": { "mask_set_id": "MaskSet の識別値を、version・position_key・config_hash・seed から 64bit で作る" },
  "処理": ["各フィールドを固定の順で混ぜ合わせる。同じ MaskSet なら同じ値"],
  "引数": { "mask_set": "識別する MaskSet" },
  "戻り値": { "id": "MaskSet の識別値" },
  "副作用": { "なし": "引数を変更しない" }
}
*/
[[nodiscard]] std::uint64_t mask_set_id(const MaskSet& mask_set);

/*
{
  "責務": { "forget_telemetry": "1 つの view の記録項目（MaskSet の識別子・隠した区分数・ForgetBudget の判定）を作る" },
  "処理": [
    "mask_set_id で MaskSet の識別値を求める",
    "masked の hidden_field_count をそのまま記録する",
    "within_budget で予算内かを判定する（違反は例外）"
  ],
  "引数": {
    "mask_set": "記録元の MaskSet",
    "config": "予算を定める設定",
    "masked": "評価器へ渡した直前の入力"
  },
  "戻り値": { "telemetry": "記録項目。この三つ以外は含まない" },
  "副作用": { "なし": "引数を変更しない" },
  "エラー": { "std::invalid_argument": "config が validate_config に違反したとき" }
}
*/
[[nodiscard]] ForgetTelemetry forget_telemetry(const MaskSet& mask_set, const ForgetConfig& config,
                                               const MaskedEvaluatorView& masked);

/*
{
  "責務": { "BoardCells・MaskedBoard": "評価器へ渡す盤面観測（81マス）と、その忘却後の形を表す。隠したマスは欠損で、空きマスの値と区別する（Issue #392）" },
  "補足": ["添字は 段 * 9 + 筋 の 0 始まり。マスの値の意味は評価器が決める。正本の局面ではない"]
}
*/
inline constexpr std::size_t kBoardCellCount = 81;
inline constexpr std::uint32_t kBoardRegionCount = 9; // 仮の値 #392
using BoardCells = std::array<int, kBoardCellCount>;
using MaskedBoard = std::array<std::optional<int>, kBoardCellCount>;

/*
{
  "責務": { "board_region_of": "マスが属する盤面領域（3x3 の 9 ブロック）の番号を返す" },
  "引数": { "cell": "マスの添字（0 以上 81 未満）" },
  "戻り値": { "region": "(段 / 3) * 3 + (筋 / 3)" },
  "エラー": { "std::invalid_argument": "cell が範囲外のとき" }
}
*/
[[nodiscard]] std::uint32_t board_region_of(std::size_t cell);

/*
{
  "責務": { "apply_region_forgetting": "Region の mask で、盤面観測の 1 領域を欠損にする（Region Forgetting）" },
  "処理": [
    "区分が BoardRegion でない、mask が無い、severity が 0 なら全マスを見せる",
    "それ以外は board_region_of が target のマスを欠損にする"
  ],
  "引数": { "view": "適用する view", "cells": "盤面観測（変更しない）" },
  "戻り値": { "masked": "忘却後の盤面観測" },
  "エラー": { "std::invalid_argument": "severity が [0, 1] の外・非有限、または Region の target が 9 以上のとき" }
}
*/
[[nodiscard]] MaskedBoard apply_region_forgetting(const MaskedView& view, const BoardCells& cells);

/*
{
  "責務": { "EvaluatorFeatures・MaskedFeatures": "評価 feature の 4 群と、その忘却後の形を表す。隠した群は欠損（Issue #392）" },
  "フィールド": {
    "material": "駒の損得の feature 群",
    "control": "利きの feature 群",
    "mobility": "駒の動きやすさの feature 群",
    "king_safety": "玉の安全の feature 群"
  }
}
*/
struct EvaluatorFeatures {
    double material{0.0};
    double control{0.0};
    double mobility{0.0};
    double king_safety{0.0};
};
struct MaskedFeatures {
    std::optional<double> material{};
    std::optional<double> control{};
    std::optional<double> mobility{};
    std::optional<double> king_safety{};
};

/*
{
  "責務": { "apply_feature_forgetting": "view の mask に対応する feature 群だけを欠損にする（Feature Forgetting）" },
  "引数": { "view": "適用する view", "features": "有限値の feature（変更しない）" },
  "戻り値": { "masked": "忘却後の feature。severity が 0 なら全て見える" },
  "エラー": { "std::invalid_argument": "値が非有限、または severity が [0, 1] の外・非有限のとき" }
}
*/
[[nodiscard]] MaskedFeatures apply_feature_forgetting(const MaskedView& view, const EvaluatorFeatures& features);

/*
{
  "責務": { "apply_history_forgetting": "History の mask で、任意の履歴文脈を直近の target 手だけに切る（History Forgetting）" },
  "処理": [
    "History 以外の mask、mask なし、severity 0 なら全て残す",
    "それ以外は末尾（新しい側）の target 件を順序を保って残す"
  ],
  "引数": { "view": "適用する view", "history": "古い順の履歴文脈（指し手の識別子）。千日手などの rule state は含めない" },
  "戻り値": { "kept": "残した履歴" },
  "エラー": { "std::invalid_argument": "severity が [0, 1] の外・非有限のとき" }
}
*/
[[nodiscard]] std::vector<std::uint64_t> apply_history_forgetting(const MaskedView& view,
                                                                  const std::vector<std::uint64_t>& history);

/*
{
  "責務": { "SearchEvidence": "探索の根拠を、浅い要約と深い詳細に分けて表す（Issue #392）" },
  "フィールド": {
    "shallow_score": "浅い探索の要約の評価値",
    "deep_score": "深い探索の評価値。忘却した場合は欠損",
    "deep_line": "深い読み筋（指し手の識別子）。忘却した場合は空"
  }
}
*/
struct SearchEvidence {
    double shallow_score{0.0};
    std::optional<double> deep_score{};
    std::vector<std::uint64_t> deep_line{};
};

/*
{
  "責務": { "apply_search_detail_forgetting": "SearchEvidenceDetail の mask で深い根拠を捨て、浅い要約だけを残す（Search Detail Forgetting）" },
  "引数": { "view": "適用する view", "evidence": "探索の根拠（変更しない）" },
  "戻り値": { "masked": "忘却後の根拠。該当しない view では入力と同じ" },
  "エラー": { "std::invalid_argument": "評価値が非有限、または severity が [0, 1] の外・非有限のとき" }
}
*/
[[nodiscard]] SearchEvidence apply_search_detail_forgetting(const MaskedView& view, const SearchEvidence& evidence);

/*
{
  "責務": { "CandidateEvaluator": "1 つの view で候補 1 手を評価する呼び出し口。Engine への接続は呼び出し側が行う" },
  "引数": { "view": "評価に使う view", "candidate": "候補の番号" },
  "戻り値": { "score": "有限の評価値" }
}
*/
using CandidateEvaluator = std::function<double(const MaskedView& view, std::size_t candidate)>;

/*
{
  "責務": { "score_with_shared_masks": "1 turn の全候補を同じ MaskSet の全 view で評価する（TurnContext の mask 共有）" },
  "処理": ["view ごとに、候補番号順に evaluator を呼ぶ。候補ごとに mask を作り直さない", "結果を validate_view_scores で検査する"],
  "引数": { "mask_set": "turn で 1 回だけ作った MaskSet", "candidate_count": "候補数（1 以上）", "evaluator": "評価の呼び出し口" },
  "戻り値": { "view_scores": "行が view、列が候補の評価値" },
  "エラー": { "std::invalid_argument": "view や候補が無い、evaluator が空、評価値が非有限のとき" }
}
*/
[[nodiscard]] ViewScores score_with_shared_masks(const MaskSet& mask_set, std::size_t candidate_count,
                                                 const CandidateEvaluator& evaluator);

/*
{
  "責務": { "DiagnosticRecord": "dataset・shortcut 診断の 1 件（忘却 view 1 つ分）を表す" },
  "フィールド": {
    "mask_set_id": "MaskSet の識別値",
    "view": "忘却 view の番号（1 以上）",
    "field": "忘却した区分",
    "target": "mask の対象番号",
    "decision_stable": "同点は番号の小さい候補を選ぶ規則で、full view と同じ手を選ぶ",
    "value_stable": "全候補の評価値の差が許容値以下",
    "policy_stable": "全候補の順位が full view と同じ",
    "sensitivity": "collapse_sensitivity の値"
  }
}
*/
struct DiagnosticRecord {
    std::uint64_t mask_set_id{0};
    std::size_t view{0};
    StateField field{StateField::BoardRegion};
    std::uint32_t target{0};
    bool decision_stable{false};
    bool value_stable{false};
    bool policy_stable{false};
    double sensitivity{0.0};
};

/*
{
  "責務": { "FieldDiagnosis": "区分ごとの依存の強さと ShortcutRisk を表す" },
  "フィールド": {
    "field": "区分",
    "importance": "その区分を忘却した view の sensitivity の平均（CriticalInformation）",
    "shortcut_risk": "呼び出し側が不要と宣言した区分は importance と同じ値。それ以外は欠損（判定しない）"
  }
}
*/
struct FieldDiagnosis {
    StateField field{StateField::BoardRegion};
    double importance{0.0};
    std::optional<double> shortcut_risk{};
};

/*
{
  "責務": { "DiagnosticReport": "診断モードの出力（view ごとの記録と区分ごとの集計）を表す" },
  "フィールド": { "records": "忘却 view 順の記録", "fields": "StateField の順の集計" }
}
*/
struct DiagnosticReport {
    std::vector<DiagnosticRecord> records;
    std::vector<FieldDiagnosis> fields;
};

/*
{
  "責務": { "diagnose_forgetting": "評価済みの view から dataset の記録と shortcut 診断を作る（独立の Analyzer。着手は選ばない）" },
  "処理": [
    "忘却 view ごとに decision・value・policy の安定と sensitivity を記録する",
    "区分ごとに sensitivity を平均し、不要と宣言された区分には ShortcutRisk を付ける"
  ],
  "引数": {
    "mask_set": "評価に使った MaskSet",
    "view_scores": "mask_set の view と同じ行数の評価値",
    "unnecessary_fields": "判断に本来不要と呼び出し側が考える区分",
    "value_tolerance": "value_stable の許容値（0 以上の有限値、仮の値 #392）"
  },
  "戻り値": { "report": "記録と集計" },
  "エラー": { "std::invalid_argument": "行数の不一致、mask の欠落、rule-critical な区分の指定、許容値や評価値の不正" }
}
*/
[[nodiscard]] DiagnosticReport diagnose_forgetting(const MaskSet& mask_set, const ViewScores& view_scores,
                                                   const std::vector<StateField>& unnecessary_fields,
                                                   double value_tolerance = 0.05); // 仮の値 #392

} // namespace kadoka::forget_view
