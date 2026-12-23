#pragma once

/* {
  "責務": "[Insurance（#388）: 候補手の事故後の復旧可能性を保険として評価する決定的な式（復旧 route・被覆・保険料・無保険の尾部・保険つき評価）を提供する]",
  "依存": "[標準ライブラリのみ]",
  "学習": "[なし（入力から決まる式だけで、対局結果や経験で値は変わらない）]"
} */

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace kadoka::insurance {

/* {
  "責務": "[AccidentType: 事故シナリオの種類（#388 の v0 AccidentType の8種）を表す]",
  "値": "[TacticalRefutation: 戦術的な反駁] [MajorPieceLoss: 大駒損] [KingAttack: 王への攻撃] [FailedAttack: 攻めの失敗] [FailedSacrifice: 駒損の失敗] [PromotionFailure: 成りの失敗] [StructureCollapse: 陣形の崩壊] [SearchUncertainty: 探索の不確かさ]"
} */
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

/* {
  "責務": "[RecoveryCategory: 事故後に残る復旧手段の分類（#388 の RecoveryResources）を表す。同じ分類の route は独立とみなさない]",
  "値": "[EscapeRoute: 王の逃げ道] [Counterplay: 反撃] [Compensation: 駒損の補償] [Simplification: 単純化] [MaterialRecovery: 駒損の取り返し] [KingShelter: 王の囲い] [PieceRetreat: 駒の退却] [AlternativePlan: 別案]"
} */
enum class RecoveryCategory : std::uint8_t {
    EscapeRoute,
    Counterplay,
    Compensation,
    Simplification,
    MaterialRecovery,
    KingShelter,
    PieceRetreat,
    AlternativePlan,
};

/* {
  "責務": "[RecoveryRoute: 事故後の1本の復旧経路（分類と成功確率）を表す]",
  "フィールド": "[category: 復旧手段の分類] [success_probability: 復旧の成功確率（[0,1]）]",
  "副作用": "[なし]"
} */
struct RecoveryRoute {
    // 復旧手段の分類
    RecoveryCategory category = RecoveryCategory::EscapeRoute;
    // 復旧の成功確率（[0,1]）
    double success_probability = 0.0;
};

/* {
  "責務": "[AccidentCoverage: 1つの事故シナリオの発生重みと、事故後の復旧の結果（崩れた値・復旧後の値・復旧経路）を表す]",
  "フィールド": "[type: 事故の種類] [accident_weight: 事故の発生重み（[0,1]、全事故の合計は1以下）] [crash_value: 事故直後の評価] [recovered_value: 復旧探索後の最終評価] [policy_confidence: 復旧の見立ての確からしさ（[0,1]、低いと被覆を割り引く）] [routes: 復旧経路の列]",
  "副作用": "[なし]"
} */
struct AccidentCoverage {
    // 事故の種類
    AccidentType type = AccidentType::SearchUncertainty;
    // 事故の発生重み（[0,1]、全事故の合計は1以下）
    double accident_weight = 0.0;
    // 事故直後の評価
    double crash_value = 0.0;
    // 復旧探索後の最終評価
    double recovered_value = 0.0;
    // 復旧の見立ての確からしさ（[0,1]）
    double policy_confidence = 1.0;
    // 復旧経路の列
    std::vector<RecoveryRoute> routes;
};

/* {
  "責務": "[PremiumInputs: 保険料の4つの成分（即時の駒損・手番の損・受け身の駒のコスト・機会損失）を表す。すべて0以上の有限値]",
  "フィールド": "[immediate_sacrifice: 即時の価値の犠牲] [tempo_cost: 手番のコスト] [passive_piece_cost: 駒を遊ばせるコスト] [opportunity_cost: 機会損失]",
  "副作用": "[なし]"
} */
struct PremiumInputs {
    // 即時の価値の犠牲
    double immediate_sacrifice = 0.0;
    // 手番のコスト
    double tempo_cost = 0.0;
    // 駒を遊ばせるコスト
    double passive_piece_cost = 0.0;
    // 機会損失
    double opportunity_cost = 0.0;
};

/* {
  "責務": "[InsuranceParams: 保険評価の重みと閾値をまとめる。既定値はすべて仮値（#388）で、実測後に定義する]",
  "フィールド": "[lambda: 被覆の重み（0以上）] [premium_weight: 保険料の重み μ（0以上）] [uninsured_weight: 無保険の尾部の重み ν（0以上）] [cvar_alpha: 被覆の悪い側の割合（(0,1]）] [value_scale: 復旧後の値を[0,1]へ正規化する幅（0より大きい）] [survival_floor: 復旧後の値がこれ未満なら被覆0（有限）] [min_viable_probability: 復旧経路を有効とみなす成功確率の下限（[0,1]）] [max_routes: 分類多様性の正規化に使う経路数（1以上）]",
  "副作用": "[なし]"
} */
struct InsuranceParams {
    // 被覆の重み（仮値 1.0 #388）
    double lambda = 1.0;
    // 保険料の重み μ（仮値 1.0 #388）
    double premium_weight = 1.0;
    // 無保険の尾部の重み ν（仮値 1.0 #388）
    double uninsured_weight = 1.0;
    // 被覆の悪い側の割合（仮値 0.5 #388）
    double cvar_alpha = 0.5;
    // 復旧後の値の正規化の幅（仮値 1.0 #388）
    double value_scale = 1.0;
    // 復旧後の値がこれ未満なら被覆0（仮値 0.0 #388）
    double survival_floor = 0.0;
    // 復旧経路を有効とみなす成功確率の下限（仮値 0.05 #388）
    double min_viable_probability = 0.05;
    // 分類多様性の正規化に使う経路数（仮値 4 #388）
    std::size_t max_routes = 4;
};

/* {
  "責務": "[InsurancePolicy: 候補手1つの保険契約（主評価・保険料の成分・事故シナリオの列）を表す。telemetry の入力]",
  "フィールド": "[move: 候補手の表示名（telemetry 用）] [primary_value: 通常の主評価] [premium: 保険料の成分] [accidents: 事故シナリオの列]",
  "副作用": "[なし]"
} */
struct InsurancePolicy {
    // 候補手の表示名（telemetry 用）
    std::string_view move;
    // 通常の主評価
    double primary_value = 0.0;
    // 保険料の成分
    PremiumInputs premium;
    // 事故シナリオの列
    std::vector<AccidentCoverage> accidents;
};

/* {
  "責務": "[InsuranceEvaluation: 保険つき評価の結果（主評価・被覆・保険料・無保険の尾部・保険つき評価値）を表す]",
  "フィールド": "[primary_value: 主評価] [coverage: 被覆] [premium: 保険料] [uninsured_tail: 無保険の尾部] [insured_score: 保険つき評価値]",
  "副作用": "[なし]"
} */
struct InsuranceEvaluation {
    // 主評価
    double primary_value = 0.0;
    // 被覆
    double coverage = 0.0;
    // 保険料
    double premium = 0.0;
    // 無保険の尾部
    double uninsured_tail = 0.0;
    // 保険つき評価値
    double insured_score = 0.0;
};

/* {
  "責務": "[recovery_gain: 事故後の回復幅（復旧後の値−事故直後の値）を返す。報酬ハッキング防止のため被覆の計算には使わず、telemetry に残す]",
  "処理": "[1: 入力の有限性を検証する] [2: 差を返す]",
  "引数": "[accident: 事故シナリオ]",
  "戻り値": "[gain: 回復幅]",
  "エラー": "[非有限の値があれば invalid_argument]",
  "副作用": "[なし]"
} */
double recovery_gain(const AccidentCoverage& accident);

/* {
  "責務": "[has_viable_route: 成功確率が下限以上の復旧経路が1本でもあるかを返す]",
  "処理": "[1: 経路の成功確率が min_viable_probability 以上かを見る] [2: 1本でもあれば true]",
  "引数": "[accident: 事故シナリオ] [params: 閾値]",
  "戻り値": "[viable: 有効な復旧経路があるか]",
  "エラー": "[入力が不正なら invalid_argument]",
  "副作用": "[なし]"
} */
bool has_viable_route(const AccidentCoverage& accident, const InsuranceParams& params);

/* {
  "責務": "[recovery_probability: 有効な復旧経路の成功確率の最大値を返す（経路の独立を前提にせず、同じ救済を二重に数えないため最大を使う）]",
  "処理": "[1: 有効な経路の成功確率の最大を求める] [2: 有効な経路が無ければ 0 を返す]",
  "引数": "[accident: 事故シナリオ] [params: 閾値]",
  "戻り値": "[probability: 復旧確率（[0,1]）]",
  "エラー": "[入力が不正なら invalid_argument]",
  "副作用": "[なし]"
} */
double recovery_probability(const AccidentCoverage& accident, const InsuranceParams& params);

/* {
  "責務": "[recovery_diversity: 有効な復旧経路の分類の異なり数を max_routes で割った値を返す（同じ分類の経路は1つと数える）]",
  "処理": "[1: 有効な経路の分類を重複なしで数える] [2: max_routes で割り [0,1] に収める]",
  "引数": "[accident: 事故シナリオ] [params: 閾値と正規化の経路数]",
  "戻り値": "[diversity: 復旧の多様性（[0,1]）]",
  "エラー": "[入力が不正なら invalid_argument]",
  "副作用": "[なし]"
} */
double recovery_diversity(const AccidentCoverage& accident, const InsuranceParams& params);

/* {
  "責務": "[accident_coverage: 1つの事故シナリオの被覆を返す。被覆 = 復旧確率 × 正規化した復旧後の値 × 多様性 × 見立ての確からしさ]",
  "処理": "[1: 復旧後の値が survival_floor 未満なら 0] [2: 復旧確率・正規化値・多様性・確からしさを掛ける]",
  "引数": "[accident: 事故シナリオ] [params: 重みと閾値]",
  "戻り値": "[coverage: 被覆（[0,1]）]",
  "エラー": "[入力が不正なら invalid_argument]",
  "副作用": "[なし]"
} */
double accident_coverage(const AccidentCoverage& accident, const InsuranceParams& params);

/* {
  "責務": "[insurance_coverage: 全事故の被覆を、被覆の悪い側 cvar_alpha の割合の重み付き平均（CVaR 型）で集約する。尾の事故を無視しない]",
  "処理": "[1: 重みの合計 W を求める] [2: W が 0 なら 0 を返す] [3: 被覆の低い順に alpha×W の重みを取り平均する]",
  "引数": "[accidents: 事故シナリオの列] [params: 重みと閾値]",
  "戻り値": "[coverage: 集約した被覆（[0,1]）]",
  "エラー": "[入力が不正なら invalid_argument]",
  "副作用": "[なし]"
} */
double insurance_coverage(std::span<const AccidentCoverage> accidents, const InsuranceParams& params);

/* {
  "責務": "[uninsured_tail: 有効な復旧経路が1本も無い事故の重みの合計（無保険の危険質量）を返す]",
  "処理": "[1: 有効な経路が無い事故の重みを足す]",
  "引数": "[accidents: 事故シナリオの列] [params: 閾値]",
  "戻り値": "[tail: 無保険の尾部（[0,1]）]",
  "エラー": "[入力が不正なら invalid_argument]",
  "副作用": "[なし]"
} */
double uninsured_tail(std::span<const AccidentCoverage> accidents, const InsuranceParams& params);

/* {
  "責務": "[insurance_premium: 保険料の4つの成分の合計を返す]",
  "処理": "[1: 成分が0以上の有限値かを検証する] [2: 合計を返す]",
  "引数": "[premium: 保険料の成分]",
  "戻り値": "[premium: 保険料（0以上）]",
  "エラー": "[成分が負または非有限なら invalid_argument]",
  "副作用": "[なし]"
} */
double insurance_premium(const PremiumInputs& premium);

/* {
  "責務": "[evaluate_insurance: 候補手1つの保険つき評価を求める。insured = 主評価 + λ被覆 − μ保険料 − ν無保険の尾部]",
  "処理": "[1: 入力と重みを検証する] [2: 被覆・保険料・無保険の尾部を求める] [3: 保険つき評価値を計算する]",
  "引数": "[primary_value: 主評価（有限）] [premium: 保険料の成分] [accidents: 事故シナリオの列] [params: 重みと閾値]",
  "戻り値": "[evaluation: 保険つき評価の内訳]",
  "エラー": "[入力や重みが不正なら invalid_argument]",
  "副作用": "[なし]"
} */
InsuranceEvaluation evaluate_insurance(double primary_value, const PremiumInputs& premium,
                                       std::span<const AccidentCoverage> accidents, const InsuranceParams& params);

/* {
  "責務": "[select_insured: 保険つき評価値が最大の候補の添字を返す。同点は先頭を選ぶ（決定的）]",
  "処理": "[1: 空なら nullopt] [2: 最大の insured_score を持つ最小の添字を返す]",
  "引数": "[evaluations: 候補ごとの保険つき評価]",
  "戻り値": "[index: 選ばれた添字。候補が無ければ nullopt]",
  "エラー": "[非有限の insured_score があれば invalid_argument]",
  "副作用": "[なし]"
} */
std::optional<std::size_t> select_insured(std::span<const InsuranceEvaluation> evaluations);

} // namespace kadoka::insurance
