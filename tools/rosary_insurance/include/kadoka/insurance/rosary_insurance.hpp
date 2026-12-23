#pragma once

/*
{
  "責務": "十字架のロザリオ（Issue #388）の保険評価のうち、Core・NN・対局に依存しない数値計算・状態・検査を提供する",
  "依存": ["標準ライブラリのみ"],
  "補足": ["事故集合の生成（既存探索）と復旧探索はCoreに依存するため、AccidentSource の呼び出し側へ残す"]
}
*/

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace kadoka::insurance {

/*
{
  "責務": { "AccidentType": "候補手の後に起こり得る事故の種類を表す。v0の固定集合" },
  "値": {
    "TacticalRefutation": "戦術的な反駁を受ける",
    "MajorPieceLoss": "大駒を失う",
    "KingAttack": "王への攻撃を受ける",
    "FailedAttack": "攻めが失敗する",
    "FailedSacrifice": "捨て駒が報われない",
    "PromotionFailure": "成りが通らない",
    "StructureCollapse": "囲いや陣形が崩れる",
    "SearchUncertainty": "探索の読み抜けによる事故"
  }
}
*/
enum class AccidentType : std::uint8_t {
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
  "責務": { "RecoveryRouteKind": "事故後に残る復旧手段の種類を表す。保険の多様性は種類の数で数える" },
  "値": {
    "KingEscape": "王が安全に逃げられる",
    "Counterplay": "反撃手段が残る",
    "Compensation": "駒損を取り返せる",
    "Simplification": "大駒交換などで鎮火できる",
    "MaterialRecovery": "浅い復旧探索で駒得を回復できる",
    "KingShelter": "王を囲いへ戻せる",
    "PieceRetreat": "狙われた大駒を退避できる",
    "AlternativePlan": "別の作戦へ切り替えられる"
  }
}
*/
enum class RecoveryRouteKind : std::uint8_t {
    KingEscape,
    Counterplay,
    Compensation,
    Simplification,
    MaterialRecovery,
    KingShelter,
    PieceRetreat,
    AlternativePlan,
};

/*
{
  "責務": { "RouteStatus": "復旧経路の検証状態を表す。偽の保険を検出するために使う" },
  "値": {
    "Verified": "最悪の応手に対しても復旧が成立すると検証できた",
    "Refuted": "復旧できると見えたが、最悪の応手で成立しないと分かった（偽の保険）",
    "Unknown": "まだ検証していない。保険としては数えないが、偽の保険とも数えない"
  }
}
*/
enum class RouteStatus : std::uint8_t {
    Verified,
    Refuted,
    Unknown,
};

/*
{
  "責務": { "RecoveryRoute": "事故後の1本の復旧経路を保持する" },
  "フィールド": {
    "kind": "復旧手段の種類",
    "status": "検証状態。Verified のものだけが保険として数えられる",
    "recovered_value": "この経路で復旧できた後の評価値（大きいほど良い）"
  },
  "補足": ["同じ種類の経路が複数あっても、保険の多様性は種類の数で数えるため二重計上しない"]
}
*/
struct RecoveryRoute {
    RecoveryRouteKind kind = RecoveryRouteKind::KingEscape;
    RouteStatus status = RouteStatus::Unknown;
    double recovered_value = 0.0;
};

/*
{
  "責務": { "AccidentCoverage": "候補手の後に起こる1つの事故シナリオと、その復旧情報を保持する" },
  "フィールド": {
    "type": "事故の種類",
    "accident_weight": "事故の発生確率に比例する重み。0以上で有限",
    "crash_value": "事故直後の評価値（大きいほど良い）",
    "recovery_probability": "復旧できる確率の推定値。0以上1以下。既存の復旧探索が与える",
    "confidence": "この保険評価の信頼度。0以上1以下。低いほど補償を割り引く",
    "routes": "事故後の復旧経路の一覧"
  }
}
*/
struct AccidentCoverage {
    AccidentType type = AccidentType::TacticalRefutation;
    double accident_weight = 0.0;
    double crash_value = 0.0;
    double recovery_probability = 0.0;
    double confidence = 1.0;
    std::vector<RecoveryRoute> routes{};
};

/*
{
  "責務": { "PremiumCost": "候補手の保険料を構成する4種類の費用を保持する" },
  "フィールド": {
    "immediate_value_sacrifice": "その場で手放す評価値。0以上",
    "tempo_cost": "手番の損失による費用。0以上",
    "passive_piece_cost": "駒を遊ばせることによる費用。0以上",
    "opportunity_cost": "他の良手を逃すことによる費用。0以上"
  }
}
*/
struct PremiumCost {
    double immediate_value_sacrifice = 0.0;
    double tempo_cost = 0.0;
    double passive_piece_cost = 0.0;
    double opportunity_cost = 0.0;
};

/*
{
  "責務": { "InsuranceConfig": "保険評価の係数と集約の設定を保持する" },
  "フィールド": {
    "value_scale": "復旧後の評価値を0から1へ正規化する尺度。正の値。#388 の既定値（提案）",
    "cvar_alpha": "保険補償を集約する尾部の割合。0より大きく1以下。1なら平均。#388 の既定値（提案）",
    "max_recovery_routes": "保険の多様性の上限となる経路種類数。1以上。#388 の既定値（予算案の4）",
    "lambda": "補償の重み。0以上。評価値の単位で #388 の既定値（提案）",
    "mu": "保険料の重み。0以上。#388 の既定値（提案）",
    "nu": "補償外の尾部の重み。0以上。評価値の単位で #388 の既定値（提案）"
  },
  "補足": ["既定値は実測前の提案であり、Issueの確定値ではない"]
}
*/
struct InsuranceConfig {
    double value_scale = 1000.0;         /* #388 既定値（提案）。復旧後評価値の正規化尺度 */
    double cvar_alpha = 0.5;             /* #388 既定値（提案）。尾部集約の割合 */
    std::size_t max_recovery_routes = 4; /* #388 既定値（予算案）。多様性の上限 */
    double lambda = 300.0;               /* #388 既定値（提案）。補償の重み */
    double mu = 1.0;                     /* #388 既定値（提案）。保険料の重み */
    double nu = 500.0;                   /* #388 既定値（提案）。補償外の尾部の重み */
};

/*
{
  "責務": { "InsuranceBudget": "全候補と事故の探索量を抑える上限を保持する" },
  "フィールド": {
    "root_top_n": "保険評価する根手の上限。1以上。#388 の予算案（8）",
    "accident_top_k": "1候補あたりに評価する事故の上限。1以上。#388 の予算案（4）"
  }
}
*/
struct InsuranceBudget {
    std::size_t root_top_n = 8;     /* #388 予算案。根手の上限 */
    std::size_t accident_top_k = 4; /* #388 予算案。事故の上限 */
};

/*
{
  "責務": { "InsurancePolicy": "候補手1つ分の保険契約（評価の結果一式）を保持する。telemetry として記録する" },
  "フィールド": {
    "candidate_index": "根手の候補番号",
    "primary_value": "保険を考えない通常の評価値",
    "premium": "保険料",
    "coverage": "補償の集約値。0以上1以下",
    "uninsured_tail": "補償外の事故の確率質量。0以上1以下",
    "insured_score": "保険を含めた評価値",
    "false_insurance_count": "偽の保険（Refuted）と判定された経路の総数",
    "accidents": "上位K件に絞った事故と復旧情報"
  }
}
*/
struct InsurancePolicy {
    std::size_t candidate_index = 0;
    double primary_value = 0.0;
    double premium = 0.0;
    double coverage = 0.0;
    double uninsured_tail = 0.0;
    double insured_score = 0.0;
    std::size_t false_insurance_count = 0;
    std::vector<AccidentCoverage> accidents{};
};

/*
{
  "責務": { "AccidentSource": "候補番号を受け取り、その候補の後に起こる事故集合を返す関数。既存探索（Core）への接続口であり、本ファイルでは実装しない" },
  "引数": { "candidate_index": "根手の候補番号" },
  "戻り値": { "accidents": "事故集合。空なら事故なしとして扱う" },
  "副作用": ["探索器の内部状態は変わり得る"],
  "補足": ["同じ候補番号には同じ事故集合を返すこと"]
}
*/
using AccidentSource = std::function<std::vector<AccidentCoverage>(std::size_t candidate_index)>;

/*
{
  "責務": { "recovery_gain": "事故後の復旧幅（復旧後の評価値から事故直後の評価値を引いた値）を求める" },
  "引数": { "accident": "事故と復旧情報" },
  "戻り値": { "gain": "復旧幅。有効な復旧経路が無ければ0" },
  "処理": ["1: 検証済み経路の中で最大の復旧後評価値を求める", "2: 経路が無ければ事故直後の評価値を使う", "3: 差を返す"],
  "補足": ["復旧幅だけでは大事故ほど得をするため、補償は復旧後の絶対値で評価する"]
}
*/
double recovery_gain(const AccidentCoverage& accident);

/*
{
  "責務": { "recovered_value": "検証済みの経路の中で最大の復旧後評価値を求める" },
  "引数": { "accident": "事故と復旧情報" },
  "戻り値": { "value": "復旧後の評価値。検証済みの経路が無ければ事故直後の評価値" }
}
*/
double recovered_value(const AccidentCoverage& accident);

/*
{
  "責務": { "effective_route_kinds": "検証済みの復旧経路が持つ、重複しない種類の数を求める" },
  "引数": { "accident": "事故と復旧情報" },
  "戻り値": { "kinds": "種類の数" }
}
*/
std::size_t effective_route_kinds(const AccidentCoverage& accident);

/*
{
  "責務": { "count_refuted_routes": "偽の保険（Refuted）と判定された経路の数を求める" },
  "引数": { "accident": "事故と復旧情報" },
  "戻り値": { "count": "Refuted の経路の数" }
}
*/
std::size_t count_refuted_routes(const AccidentCoverage& accident);

/*
{
  "責務": { "recovery_diversity": "保険経路の多様性を 0 以上 1 以下で求める" },
  "引数": { "accident": "事故と復旧情報", "config": "上限となる経路種類数を含む設定" },
  "戻り値": { "diversity": "検証済みの種類数を max_recovery_routes で割り、1 で頭打ちにした値" },
  "例外": ["max_recovery_routes が 0 なら std::invalid_argument"]
}
*/
double recovery_diversity(const AccidentCoverage& accident, const InsuranceConfig& config);

/*
{
  "責務": { "accident_coverage": "1つの事故に対する補償 Coverage(a, omega) を 0 以上 1 以下で求める" },
  "引数": { "accident": "事故と復旧情報", "config": "正規化尺度などの設定" },
  "戻り値": { "coverage": "復旧確率 * 正規化した復旧後評価値 * 多様性 * 信頼度" },
  "処理": ["1: 復旧後評価値を 0 から 1 に正規化する（負の値は 0）", "2: 4つの係数を掛ける"],
  "例外": ["入力が範囲外なら std::invalid_argument"]
}
*/
double accident_coverage(const AccidentCoverage& accident, const InsuranceConfig& config);

/*
{
  "責務": { "weighted_cvar": "重み付きの値の列について、下位 alpha 割合の平均（CVaR）を求める" },
  "引数": { "values": "各事故の値", "weights": "各事故の重み（0以上）", "alpha": "尾部の割合。0より大きく1以下" },
  "戻り値": { "cvar": "下位 alpha の平均。重みの合計が 0 なら 0" },
  "処理": ["1: 重みを確率に正規化する", "2: 値の小さい順に alpha の質量を取る"],
  "例外": ["長さが違う、重みが負、alpha が範囲外なら std::invalid_argument"]
}
*/
double weighted_cvar(const std::vector<double>& values, const std::vector<double>& weights, double alpha);

/*
{
  "責務": { "insurance_coverage": "事故集合全体の補償を、尾部を無視しない CVaR で集約する" },
  "引数": { "accidents": "事故集合", "config": "尾部の割合などの設定" },
  "戻り値": { "coverage": "事故集合の補償の集約値。事故が無ければ 0" }
}
*/
double insurance_coverage(const std::vector<AccidentCoverage>& accidents, const InsuranceConfig& config);

/*
{
  "責務": { "uninsured_tail": "有効な復旧経路が 1 本も無い事故の確率質量を求める" },
  "引数": { "accidents": "事故集合" },
  "戻り値": { "tail": "補償外の重みの割合。0以上1以下。重みの合計が 0 なら 0" }
}
*/
double uninsured_tail(const std::vector<AccidentCoverage>& accidents);

/*
{
  "責務": { "insurance_premium": "保険料の4つの費用の合計を求める" },
  "引数": { "cost": "保険料の内訳" },
  "戻り値": { "premium": "合計の保険料" },
  "例外": ["どれかの費用が負または有限でなければ std::invalid_argument"]
}
*/
double insurance_premium(const PremiumCost& cost);

/*
{
  "責務": { "evaluate_policy": "1候補の保険契約を計算し、InsuredScore を含む telemetry を作る" },
  "引数": {
    "candidate_index": "根手の候補番号",
    "primary_value": "通常の評価値",
    "premium_cost": "保険料の内訳",
    "accidents": "事故集合。上位K件への絞り込みは呼び出し側で行う",
    "config": "係数などの設定"
  },
  "戻り値": { "policy": "計算した保険契約" },
  "処理": [
    "1: 入力を検査する",
    "2: 補償・補償外の尾部・保険料を求める",
    "3: InsuredScore = primary + lambda * coverage - mu * premium - nu * uninsured_tail を求める"
  ],
  "例外": ["入力が範囲外なら std::invalid_argument"]
}
*/
InsurancePolicy evaluate_policy(std::size_t candidate_index, double primary_value, const PremiumCost& premium_cost,
                                std::vector<AccidentCoverage> accidents, const InsuranceConfig& config);

/*
{
  "責務": { "apply_accident_budget": "事故を重みの大きい順に並べ、上位 accident_top_k 件だけを残す" },
  "引数": { "accidents": "事故集合", "budget": "上限" },
  "戻り値": { "accidents": "重み降順（同点は事故の種類の小さい順）に上位K件へ絞った事故集合" },
  "例外": ["accident_top_k が 0 なら std::invalid_argument"]
}
*/
std::vector<AccidentCoverage> apply_accident_budget(std::vector<AccidentCoverage> accidents,
                                                    const InsuranceBudget& budget);

/*
{
  "責務": { "select_root_candidates": "通常の評価値の高い順に根手を上位 root_top_n 件まで選ぶ" },
  "引数": { "primary_values": "各根手の通常の評価値", "budget": "上限" },
  "戻り値": { "indices": "選んだ候補番号。評価値の降順、同点は番号の小さい順" },
  "例外": ["root_top_n が 0 なら std::invalid_argument"]
}
*/
std::vector<std::size_t> select_root_candidates(const std::vector<double>& primary_values,
                                                const InsuranceBudget& budget);

/*
{
  "責務": { "evaluate_root_candidates": "上位の根手ごとに事故集合を取得し、保険契約の一覧を作る" },
  "引数": {
    "primary_values": "各根手の通常の評価値",
    "premiums": "各根手の保険料の内訳。primary_values と同じ長さ",
    "source": "事故集合を返す接続口",
    "config": "係数などの設定",
    "budget": "上限"
  },
  "戻り値": { "policies": "選んだ根手の保険契約。候補番号の順" },
  "処理": ["1: 根手を上位N件に絞る", "2: 各根手の事故集合を source から取得し、上位K件へ絞る", "3: evaluate_policy で契約を作る"],
  "例外": ["長さが違う、または入力が範囲外なら std::invalid_argument"]
}
*/
std::vector<InsurancePolicy> evaluate_root_candidates(const std::vector<double>& primary_values,
                                                      const std::vector<PremiumCost>& premiums,
                                                      const AccidentSource& source, const InsuranceConfig& config,
                                                      const InsuranceBudget& budget);

/*
{
  "責務": { "select_insured": "保険を含めた評価値（InsuredScore）が最大の契約の候補番号を選ぶ" },
  "引数": { "policies": "保険契約の一覧" },
  "戻り値": { "index": "選んだ契約の candidate_index。契約が無ければ空" },
  "処理": ["1: InsuredScore が最大の契約を選ぶ", "2: 同点なら candidate_index が小さい方を選ぶ"]
}
*/
std::optional<std::size_t> select_insured(const std::vector<InsurancePolicy>& policies);

} /* namespace kadoka::insurance */
