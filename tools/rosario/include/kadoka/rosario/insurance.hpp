#pragma once

// 十字架のロザリオ v0（事故後の復旧可能性を保険として評価する純粋関数群）を提供する。
// 依存: 標準ライブラリのみ

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::rosario {

/*
{
  "責務": { "AccidentType": "候補手の後に起こりうる事故の種類を表す（v0 の 8 分類）" },
  "補足": ["SearchUncertainty は探索結果が不確かな事故を表す"]
}
*/
enum class AccidentType {
    TacticalRefutation,
    MajorPieceLoss,
    KingAttack,
    FailedAttack,
    FailedSacrifice,
    PromotionFailure,
    StructureCollapse,
    SearchUncertainty,
};

/*
{
  "責務": { "RecoveryCategory": "事故後に復旧に使える手段の種類を表す（v0 の 5 分類）。多様性の数え方に使う" }
}
*/
enum class RecoveryCategory {
    KingEscape,
    ForcingCounter,
    Simplification,
    MaterialRecovery,
    PieceRetreat,
};

/*
{
  "責務": { "InsuranceConfig": "保険の評価に使う係数と予算の設定を保持する" },
  "フィールド": {
    "lambda": "保険の補償の加点係数（仮の値 #388）",
    "mu": "保険料の減点係数（仮の値 #388）",
    "nu": "無保険の尾部の減点係数（仮の値 #388）",
    "coverage_scale": "復旧後の評価を [0,1] へ正規化する幅（センチポーン。仮の値 #388）",
    "cvar_alpha": "補償の下側尾部の平均を取る質量の割合（(0,1]。仮の値 #388）",
    "diversity_full_count": "この数の異なる復旧カテゴリで多様性が 1 になる（1 以上。仮の値 #388）",
    "accident_top_k": "候補ごとに評価する事故数の上限（仮の値 #388）"
  },
  "補足": ["根の候補数の上限（root_top_n）は Engine 連携の責務で、この設定には含めない（#388）"]
}
*/
struct InsuranceConfig {
    double lambda{1.0};                  // 仮の値 #388
    double mu{1.0};                      // 仮の値 #388
    double nu{1.0};                      // 仮の値 #388
    double coverage_scale{1000.0};       // 仮の値 #388
    double cvar_alpha{0.2};              // 仮の値 #388
    std::size_t diversity_full_count{3}; // 仮の値 #388
    std::size_t accident_top_k{4};       // 仮の値 #388
};

/*
{
  "責務": { "RecoveryRoute": "事故後に復旧できる1本の経路（カテゴリ・救済資源・成功の見込み・確信度・復旧後の評価）を表す" },
  "フィールド": {
    "category": "復旧カテゴリ",
    "resource_id": "救済資源の識別子。同じ資源を使う経路は二重に数えない",
    "probability": "探索で得た復旧成功の見込み（[0,1]）",
    "confidence": "見込みの確信度（[0,1]）。低いほど割り引く",
    "final_value": "復旧後の評価（センチポーン）"
  }
}
*/
struct RecoveryRoute {
    RecoveryCategory category{RecoveryCategory::KingEscape};
    std::string resource_id;
    double probability{0.0};
    double confidence{0.0};
    double final_value{0.0};
};

/*
{
  "責務": { "AccidentScenario": "候補手の後の1つの事故の場面（種類・質量・事故直後の評価・生存の下限・復旧経路の列）を表す" },
  "フィールド": {
    "type": "事故の種類",
    "accident_weight": "事故の質量（0 以上。合計で正規化する）",
    "crash_value": "事故直後の評価（センチポーン）",
    "survival_floor": "復旧後の評価がこの値以上の時だけ復旧を成功とみなす（センチポーン）",
    "routes": "復旧経路の列"
  }
}
*/
struct AccidentScenario {
    AccidentType type{AccidentType::SearchUncertainty};
    double accident_weight{0.0};
    double crash_value{0.0};
    double survival_floor{0.0};
    std::vector<RecoveryRoute> routes;
};

/*
{
  "責務": { "AccidentCoverage": "1つの事故の場面を評価した結果（復旧確率・多様性・補償・偽の保険の有無）を表す" },
  "フィールド": {
    "type": "事故の種類",
    "accident_weight": "事故の質量",
    "crash_value": "事故直後の評価",
    "recovered_value": "有効な復旧経路の復旧後の評価の最大。無ければ事故直後の評価",
    "recovery_probability": "資源ごとに最大を取り独立に合わせた復旧確率 [0,1]",
    "diversity": "有効な復旧カテゴリ数 ÷ diversity_full_count（1 で頭打ち）",
    "coverage": "復旧確率 × 正規化した復旧後の評価 × 多様性",
    "false_insurance": "見込みの正の経路はあるが、有効な復旧が無い（見かけの逃げ道）"
  }
}
*/
struct AccidentCoverage {
    AccidentType type{AccidentType::SearchUncertainty};
    double accident_weight{0.0};
    double crash_value{0.0};
    double recovered_value{0.0};
    double recovery_probability{0.0};
    double diversity{0.0};
    double coverage{0.0};
    bool false_insurance{false};
};

/*
{
  "責務": { "PremiumInput": "保険料の内訳（直接の駒の損失・手番の損失・受け身の駒のコスト・機会損失）を表す。すべて 0 以上" },
  "フィールド": {
    "immediate_value_sacrifice": "直接の駒の損失（センチポーン）",
    "tempo_cost": "手番の損失（センチポーン）",
    "passive_piece_cost": "駒を遊ばせるコスト（センチポーン）",
    "opportunity_cost": "機会損失（センチポーン）"
  }
}
*/
struct PremiumInput {
    double immediate_value_sacrifice{0.0};
    double tempo_cost{0.0};
    double passive_piece_cost{0.0};
    double opportunity_cost{0.0};
};

/*
{
  "責務": { "InsurancePolicy": "候補手1手ぶんの保険契約（基準評価・保険料・補償・無保険の尾部・InsuredScore・事故ごとの内訳）を表す" },
  "フィールド": {
    "candidate_index": "候補手の添字",
    "primary_value": "基準評価（保険を加える前）",
    "premium": "保険料（InsurancePremium）",
    "coverage": "保険の補償（InsuranceCoverage）。根拠が無い時は 0",
    "uninsured_tail": "復旧できない事故の質量の割合（UninsuredTail）。根拠が無い時は 0",
    "insured_score": "InsuredScore",
    "has_accident_evidence": "事故の場面があり、質量の合計が正か",
    "accidents": "予算内で評価した事故ごとの内訳"
  }
}
*/
struct InsurancePolicy {
    std::size_t candidate_index{0};
    double primary_value{0.0};
    double premium{0.0};
    double coverage{0.0};
    double uninsured_tail{0.0};
    double insured_score{0.0};
    bool has_accident_evidence{false};
    std::vector<AccidentCoverage> accidents;
};

/*
{
  "責務": { "accident_type_name": "事故の種類を telemetry 用の英語の名前にする" },
  "処理": ["種類ごとの固定の名前を返す"],
  "引数": { "type": "事故の種類" },
  "戻り値": { "name": "名前（固定文字列）" },
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] const char* accident_type_name(AccidentType type);

/*
{
  "責務": { "recovery_category_name": "復旧カテゴリを telemetry 用の英語の名前にする" },
  "処理": ["カテゴリごとの固定の名前を返す"],
  "引数": { "category": "復旧カテゴリ" },
  "戻り値": { "name": "名前（固定文字列）" },
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] const char* recovery_category_name(RecoveryCategory category);

/*
{
  "責務": { "route_success_probability": "1本の経路の有効な見込みを求める（確信度を掛け、生存の下限に届かなければ 0）" },
  "処理": [
    "経路と事故の場面の値が有限で、確率と確信度が [0,1] か検査する",
    "復旧後の評価が survival_floor 未満なら 0 を返す",
    "見込み × 確信度を返す"
  ],
  "引数": {
    "route": "検査する復旧経路",
    "survival_floor": "生存の下限（センチポーン）"
  },
  "戻り値": { "probability": "有効な見込み [0,1]" },
  "副作用": {},
  "エラー": { "invalid_argument": "確率・確信度が [0,1] の外、または値が非有限" }
}
*/
[[nodiscard]] double route_success_probability(const RecoveryRoute& route, double survival_floor);

/*
{
  "責務": { "recovery_probability": "事故の場面の復旧確率を求める（救済資源ごとに有効な見込みの最大を取り、資源を独立として合わせる）" },
  "処理": [
    "各経路の有効な見込みを求める",
    "同じ resource_id の経路は最大だけを残す",
    "残った見込みについて 1 - Π(1 - p) を返す"
  ],
  "引数": { "scenario": "評価する事故の場面" },
  "戻り値": { "probability": "復旧確率 [0,1]。経路が無ければ 0" },
  "副作用": {},
  "エラー": { "invalid_argument": "経路の検査に失敗した場合（route_success_probability と同じ）" }
}
*/
[[nodiscard]] double recovery_probability(const AccidentScenario& scenario);

/*
{
  "責務": { "recovery_diversity": "有効な復旧経路の異なるカテゴリ数から多様性（[0,1]）を求める" },
  "処理": [
    "有効な見込みが正の経路のカテゴリを集める",
    "異なるカテゴリ数を diversity_full_count で割り、1 で頭打ちにする"
  ],
  "引数": {
    "scenario": "評価する事故の場面",
    "config": "保険の設定（diversity_full_count を使う）"
  },
  "戻り値": { "diversity": "多様性 [0,1]" },
  "副作用": {},
  "エラー": { "invalid_argument": "diversity_full_count が 0、または経路の検査に失敗した場合" }
}
*/
[[nodiscard]] double recovery_diversity(const AccidentScenario& scenario, const InsuranceConfig& config);

/*
{
  "責務": { "final_recovered_value": "有効な復旧経路のうち復旧後の評価の最大を求める。有効な経路が無ければ事故直後の評価を返す" },
  "処理": [
    "有効な見込みが正の経路の復旧後の評価の最大を求める",
    "無ければ crash_value を返す"
  ],
  "引数": { "scenario": "評価する事故の場面" },
  "戻り値": { "value": "復旧後の評価（センチポーン）" },
  "副作用": {},
  "エラー": { "invalid_argument": "経路の検査に失敗した場合" }
}
*/
[[nodiscard]] double final_recovered_value(const AccidentScenario& scenario);

/*
{
  "責務": { "evaluate_accident": "1つの事故の場面を評価し、復旧確率・多様性・補償・偽の保険の有無を求める" },
  "処理": [
    "事故の質量が 0 以上、値が有限かを検査する",
    "復旧確率・復旧後の評価・多様性を求める",
    "復旧後の評価を coverage_scale で [0,1] に正規化する",
    "補償 = 復旧確率 × 正規化した値 × 多様性を求める",
    "見込みの正の経路があり復旧確率が 0 なら偽の保険とする"
  ],
  "引数": {
    "scenario": "評価する事故の場面",
    "config": "保険の設定（coverage_scale と diversity_full_count を使う）"
  },
  "戻り値": { "accident": "事故ごとの評価結果（AccidentCoverage）" },
  "副作用": {},
  "エラー": { "invalid_argument": "質量・値・設定が不正な場合、または経路の検査に失敗した場合" },
  "補足": ["事故直後の評価（crash_value）の大きさは補償に使わない。報酬の抜け道を防ぐため"]
}
*/
[[nodiscard]] AccidentCoverage evaluate_accident(const AccidentScenario& scenario, const InsuranceConfig& config);

/*
{
  "責務": { "insurance_coverage": "事故ごとの補償を、質量で重み付けした下側尾部の平均（CVaR 型）として集計する" },
  "処理": [
    "事故の質量の合計が 0 なら 0 を返す",
    "補償の低い順に並べ、質量の割合で重み付ける",
    "下側 cvar_alpha の質量の補償の平均を返す"
  ],
  "引数": {
    "accidents": "評価済みの事故の列",
    "cvar_alpha": "下側尾部の質量の割合（(0,1]）"
  },
  "戻り値": { "coverage": "保険の補償 [0,1]。根拠が無ければ 0" },
  "副作用": {},
  "エラー": { "invalid_argument": "cvar_alpha が (0,1] の外、または質量が負" }
}
*/
[[nodiscard]] double insurance_coverage(std::span<const AccidentCoverage> accidents, double cvar_alpha);

/*
{
  "責務": { "uninsured_tail": "復旧確率が 0 の事故の質量の割合（無保険の尾部）を求める" },
  "処理": [
    "事故の質量の合計が 0 なら 0 を返す",
    "復旧確率が 0 の事故の質量を合計し、全体で割る"
  ],
  "引数": { "accidents": "評価済みの事故の列" },
  "戻り値": { "tail": "無保険の尾部 [0,1]" },
  "副作用": {},
  "エラー": { "invalid_argument": "質量が負、または非有限" }
}
*/
[[nodiscard]] double uninsured_tail(std::span<const AccidentCoverage> accidents);

/*
{
  "責務": { "insurance_premium": "保険料の内訳を合計する" },
  "処理": ["各内訳の 0 以上と有限性を検査する", "4 つの内訳の和を返す"],
  "引数": { "input": "保険料の内訳" },
  "戻り値": { "premium": "保険料（センチポーン）" },
  "副作用": {},
  "エラー": { "invalid_argument": "内訳が負、または非有限" }
}
*/
[[nodiscard]] double insurance_premium(const PremiumInput& input);

/*
{
  "責務": { "insured_score": "保険を加味した選択スコア（InsuredScore）を求める" },
  "処理": ["引数が有限か検査する", "primary + lambda × coverage - mu × premium - nu × tail を返す"],
  "引数": {
    "primary_value": "基準評価",
    "coverage": "保険の補償 [0,1]",
    "premium": "保険料",
    "tail": "無保険の尾部 [0,1]",
    "config": "係数（lambda・mu・nu）を含む設定"
  },
  "戻り値": { "score": "InsuredScore（有限）" },
  "副作用": {},
  "エラー": { "invalid_argument": "引数が非有限、または係数が負" }
}
*/
[[nodiscard]] double insured_score(double primary_value, double coverage, double premium, double tail,
                                   const InsuranceConfig& config);

/*
{
  "責務": { "clip_accident_budget": "事故の場面を質量の大きい順に上位 top_k 件へ絞る（予算）" },
  "処理": [
    "元の添字を持つ列を作る",
    "質量の降順・同点は元の順序で安定に並べる",
    "先頭 top_k 件を元の順序で返す"
  ],
  "引数": {
    "scenarios": "事故の場面の列",
    "top_k": "残す件数"
  },
  "戻り値": { "scenarios": "絞った事故の場面の列" },
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] std::vector<AccidentScenario> clip_accident_budget(std::span<const AccidentScenario> scenarios,
                                                                 std::size_t top_k);

/*
{
  "責務": { "build_policy": "候補手1手ぶんの保険契約を、基準評価・保険料の内訳・事故の場面から作る" },
  "処理": [
    "accident_top_k で事故の場面を絞る",
    "各事故を evaluate_accident で評価する",
    "質量の合計が 0 または事故が無ければ根拠なしとし、補償と尾部を 0 にする",
    "根拠があれば insurance_coverage と uninsured_tail を求める",
    "保険料と InsuredScore を求める"
  ],
  "引数": {
    "candidate_index": "候補手の添字",
    "primary_value": "基準評価",
    "premium_input": "保険料の内訳",
    "scenarios": "事故の場面の列",
    "config": "保険の設定"
  },
  "戻り値": { "policy": "候補手1手ぶんの保険契約" },
  "副作用": {},
  "エラー": { "invalid_argument": "設定・事故・保険料・基準評価が不正な場合" },
  "補足": ["根拠が無い時は保険を加点しない（保険料だけを引く）"]
}
*/
[[nodiscard]] InsurancePolicy build_policy(std::size_t candidate_index, double primary_value,
                                           const PremiumInput& premium_input,
                                           std::span<const AccidentScenario> scenarios, const InsuranceConfig& config);

/*
{
  "責務": { "select_insured_index": "InsuredScore が最大の方策の添字を選ぶ" },
  "処理": [
    "InsuredScore が有限か検査する",
    "空なら nullopt を返す",
    "最大の InsuredScore を持つ方策を選ぶ（同点は candidate_index の小さい方）"
  ],
  "引数": { "policies": "候補手ごとの保険契約の列" },
  "戻り値": { "index": "選んだ方策の添字（policies 内の位置）。空なら nullopt" },
  "副作用": {},
  "エラー": { "invalid_argument": "InsuredScore が非有限" }
}
*/
[[nodiscard]] std::optional<std::size_t> select_insured_index(std::span<const InsurancePolicy> policies);

/*
{
  "責務": { "policy_to_json_line": "保険契約1手ぶんを telemetry の1行 JSON（schema は rosario_policy_v0）にする" },
  "処理": [
    "候補手の添字と各指標を書く",
    "事故ごとに種類・質量・復旧後の評価・復旧確率・多様性・補償・偽の保険を書く"
  ],
  "引数": { "policy": "保険契約1手ぶん" },
  "戻り値": { "line": "改行を含まない JSON 1行" },
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] std::string policy_to_json_line(const InsurancePolicy& policy);

} // namespace kadoka::rosario
