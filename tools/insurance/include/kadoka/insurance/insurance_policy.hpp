#pragma once

/* {
  "責務": "[十字架のロザリオ（#388）の保険評価: 候補手ごとの事故シナリオと復旧経路から、保険の補償・保険料・補償外の尾部・保険つき評価を求める純粋な計算部品を提供する]",
  "依存": "[標準ライブラリのみ（探索・Core・対局評価には依存しない）]",
  "補足": "[探索由来の事故集合・復旧探索の結果は呼び出し側が測って渡す。本部品は測定値を受け取って計算するだけである]"
} */

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace kadoka::insurance {

/* {
  "責務": "[kBaseScaleCp: 基準評価（センチポーン）の尺度。復旧価値を [0,1] へ正規化する分母にする]",
  "値": "[1000.0]",
  "補足": "[#388 既存の specialty::kBaseScaleCp（1000cp = 1.0）と同じ桁。依存を増やさないため値だけ写す]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
inline constexpr double kBaseScaleCp = 1000.0;

/* {
  "責務": "[kSurvivalFloorCp: 生還とみなす復旧後の評価の下限（センチポーン）。これを下回る復旧は生還と見なさない]",
  "値": "[-1000.0]",
  "補足": "[#388 初期値。1単位（kBaseScaleCp）分の損失までを生還の範囲とする。復旧幅（RecoveryGain）だけで大事故を奨励しないための床]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
inline constexpr double kSurvivalFloorCp = -1000.0;

/* {
  "責務": "[kDefaultMaxRecoveryRoutes: 1事故あたりに数える復旧経路の上限。多様性の正規化の分母にもなる]",
  "値": "[4]",
  "補足": "[#388 Issue 本文の max_recovery_routes = 4 に従う]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
inline constexpr std::size_t kDefaultMaxRecoveryRoutes = 4;

/* {
  "責務": "[kDefaultCvarAlpha: CVaR 型の尾部集約の既定の alpha（最悪側の事故の割合）を表す。集約そのものは未実装のため値だけを置く]",
  "値": "[0.1]",
  "補足": "[#388 仮の既定値。最悪の10%の事故の質量を尾部として扱う想定。対局での比較で決めるまでの初期値]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
inline constexpr double kDefaultCvarAlpha = 0.1; // #388 仮の既定値（CVaR 型の集約は未実装）

/* {
  "責務": "[AccidentType: 事故の種類（#388 v0 の8種）を表す]",
  "値": "[TacticalRefutation: 戦術的反駁] [MajorPieceLoss: 大駒損] [KingAttack: 王への攻撃] [FailedAttack: 攻めの失敗] [FailedSacrifice: 駒損の犠牲の失敗] [PromotionFailure: 成りの失敗] [StructureCollapse: 陣形の崩壊] [SearchUncertainty: 探索の不確かさ]",
  "副作用": "[なし]",
  "エラー": "[なし]"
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
  "責務": "[RecoveryCategory: 事故後に残る復旧手段の種類（#388 RecoveryResources）を表す。多様性は種類の違いで数える]",
  "値": "[EscapeRoutes: 王の逃げ道] [Counterplay: 反撃] [Compensation: 駒損の補填] [Simplification: 単純化・交換] [MaterialRecovery: 駒の取り返し] [KingShelter: 王の避難] [PieceRetreat: 大駒の退避] [AlternativePlan: 別の方針]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
enum class RecoveryCategory : std::uint8_t {
    EscapeRoutes,
    Counterplay,
    Compensation,
    Simplification,
    MaterialRecovery,
    KingShelter,
    PieceRetreat,
    AlternativePlan,
};

/* {
  "責務": "[RecoveryRoute: 事故後の1本の復旧経路（種類と成功の確率）を表す]",
  "フィールド": "[category: 復旧手段の種類] [success_probability: この経路が成功する確率（[0,1]）。0 は使えない経路]",
  "副作用": "[なし]",
  "エラー": "[値の検査は評価の関数で行う]"
} */
struct RecoveryRoute {
    // 復旧手段の種類
    RecoveryCategory category = RecoveryCategory::EscapeRoutes;
    // この経路が成功する確率（[0,1]）。0 は使えない経路
    double success_probability = 0.0;
};

/* {
  "責務": "[AccidentScenario: 候補手の後に起きうる1つの事故と、その後の復旧の測定値を表す（探索由来の入力）]",
  "フィールド": "[type: 事故の種類] [accident_weight: 事故の確率の質量（[0,1]。候補手の全事故で合計1以下）] [crash_value: 事故直後の評価（cp）] [recovered_value: 浅い復旧探索の後の最終評価（cp）] [recovery_probability: 復旧できる確率（[0,1]）] [confidence: 復旧測定の確からしさ（[0,1]。低いと保険を割り引く）] [routes: 事故後の復旧経路の列]",
  "副作用": "[なし]",
  "エラー": "[値の検査は評価の関数で行う]"
} */
struct AccidentScenario {
    // 事故の種類
    AccidentType type = AccidentType::TacticalRefutation;
    // 事故の確率の質量（[0,1]）
    double accident_weight = 0.0;
    // 事故直後の評価（cp）
    double crash_value = 0.0;
    // 浅い復旧探索の後の最終評価（cp）
    double recovered_value = 0.0;
    // 復旧できる確率（[0,1]）
    double recovery_probability = 0.0;
    // 復旧測定の確からしさ（[0,1]）
    double confidence = 1.0;
    // 事故後の復旧経路の列
    std::vector<RecoveryRoute> routes;
};

/* {
  "責務": "[PremiumTerms: 保険料の内訳（即時の駒損・手番の損・受け身の駒の損・機会損失）を表す。すべて0以上の cp]",
  "フィールド": "[immediate_value_sacrifice] [tempo_cost] [passive_piece_cost] [opportunity_cost]",
  "副作用": "[なし]",
  "エラー": "[値の検査は評価の関数で行う]"
} */
struct PremiumTerms {
    // 即時の駒損（cp、0以上）
    double immediate_value_sacrifice = 0.0;
    // 手番の損（cp、0以上）
    double tempo_cost = 0.0;
    // 受け身の駒の損（cp、0以上）
    double passive_piece_cost = 0.0;
    // 機会損失（cp、0以上）
    double opportunity_cost = 0.0;
};

/* {
  "責務": "[CandidateInput: 候補手1手の保険評価の入力（基準評価・保険料の内訳・事故の列）を表す]",
  "フィールド": "[move_index: 候補手の添字] [primary_value: 基準評価（cp）] [premium: 保険料の内訳] [accidents: 事故シナリオの列] [dropped_weight: 予算で切り捨てた事故の質量（補償外として数える）]",
  "副作用": "[なし]",
  "エラー": "[値の検査は評価の関数で行う]"
} */
struct CandidateInput {
    // 候補手の添字
    std::size_t move_index = 0;
    // 基準評価（cp）
    double primary_value = 0.0;
    // 保険料の内訳
    PremiumTerms premium;
    // 事故シナリオの列
    std::vector<AccidentScenario> accidents;
    // 予算で切り捨てた事故の質量（補償外として数える。安全側）
    double dropped_weight = 0.0;
};

/* {
  "責務": "[InsuranceWeights: 保険つき評価の重み（補償の加点・保険料・補償外の尾部の減点）を表す。単位はすべて cp]",
  "フィールド": "[coverage_bonus_cp: 補償1（最大）あたりの加点] [premium_weight: 保険料の係数] [uninsured_tail_penalty_cp: 補償外の質量1（全部）あたりの減点]",
  "補足": "[#388 初期値。仕様が固まっていないため、補償の加点は kBaseScaleCp の 0.2 倍、尾部の減点は kBaseScaleCp と同じ桁に置く。設定で変えられる]",
  "副作用": "[なし]",
  "エラー": "[値の検査は評価の関数で行う]"
} */
struct InsuranceWeights {
    // 補償1（最大）あたりの加点（cp）。#388 初期値 200
    double coverage_bonus_cp = 200.0;
    // 保険料の係数。#388 初期値 1.0
    double premium_weight = 1.0;
    // 補償外の質量1（全部）あたりの減点（cp）。#388 初期値 1000
    double uninsured_tail_penalty_cp = 1000.0;
};

/* {
  "責務": "[InsuranceBudget: 保険評価の予算（候補の上位N件・事故の上位K件・復旧経路の上限）を表す]",
  "フィールド": "[root_top_n: 候補手の上位件数（1以上）] [accident_top_k: 1候補あたりの事故の上位件数（1以上）] [max_recovery_routes: 1事故あたりの復旧経路の上限（1以上）]",
  "補足": "[#388 初期値 root_top_n=8、accident_top_k=4、max_recovery_routes=4。切り捨てた事故の質量は補償外として数える]",
  "副作用": "[なし]",
  "エラー": "[値の検査は予算を使う関数で行う]"
} */
struct InsuranceBudget {
    // 候補手の上位件数（1以上）。#388 初期値 8
    std::size_t root_top_n = 8;
    // 1候補あたりの事故の上位件数（1以上）。#388 初期値 4
    std::size_t accident_top_k = 4;
    // 1事故あたりの復旧経路の上限（1以上）。#388 初期値 4
    std::size_t max_recovery_routes = kDefaultMaxRecoveryRoutes;
};

/* {
  "責務": "[AccidentCoverage: 1事故の補償の結果（復旧の測定値・補償の有無・偽の保険の検出）を表す]",
  "フィールド": "[type] [accident_weight] [recovery_gain: 復旧幅（recovered - crash、cp。報告用で、評価には直接使わない）] [recovered_value] [recovery_probability] [diversity: 復旧経路の多様性（[0,1]）] [insured: 生還の下限を満たす復旧経路があるか] [false_insurance: 経路はあるが生還の下限を満たさない（偽の保険）] [coverage: 1事故の補償（[0,1]）]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
struct AccidentCoverage {
    // 事故の種類
    AccidentType type = AccidentType::TacticalRefutation;
    // 事故の確率の質量（[0,1]）
    double accident_weight = 0.0;
    // 復旧幅（recovered - crash、cp）。報告用
    double recovery_gain = 0.0;
    // 浅い復旧探索の後の最終評価（cp）
    double recovered_value = 0.0;
    // 復旧できる確率（[0,1]）
    double recovery_probability = 0.0;
    // 復旧経路の多様性（[0,1]）
    double diversity = 0.0;
    // 生還の下限を満たす復旧経路があるか
    bool insured = false;
    // 経路はあるが生還の下限を満たさない（偽の保険）
    bool false_insurance = false;
    // 1事故の補償（[0,1]）
    double coverage = 0.0;
};

/* {
  "責務": "[InsurancePolicy: 候補手1手の保険つき評価の結果（テレメトリ）を表す]",
  "フィールド": "[move_index] [primary_value] [premium: 保険料（cp）] [coverage: 事故の質量で重み付けした補償（[0,1]）] [uninsured_tail: 補償外の事故の質量（[0,1]）] [insured_score: 保険つき評価（cp）] [accidents: 事故ごとの結果]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
struct InsurancePolicy {
    // 候補手の添字
    std::size_t move_index = 0;
    // 基準評価（cp）
    double primary_value = 0.0;
    // 保険料（cp）
    double premium = 0.0;
    // 事故の質量で重み付けした補償（[0,1]）
    double coverage = 0.0;
    // 補償外の事故の質量（[0,1]）
    double uninsured_tail = 0.0;
    // 保険つき評価（cp）
    double insured_score = 0.0;
    // 事故ごとの結果
    std::vector<AccidentCoverage> accidents;
};

/* {
  "責務": "[accident_type_name: 事故の種類の表示用の識別子を返す]",
  "処理": "[1: 種類を名前へ写す]",
  "引数": "[type: 事故の種類]",
  "戻り値": "[name: 英語の識別子（例 TacticalRefutation）]",
  "副作用": "[なし]",
  "エラー": "[範囲外の値なら invalid_argument]"
} */
std::string_view accident_type_name(AccidentType type);

/* {
  "責務": "[recovery_category_name: 復旧手段の種類の表示用の識別子を返す]",
  "処理": "[1: 種類を名前へ写す]",
  "引数": "[category: 復旧手段の種類]",
  "戻り値": "[name: 英語の識別子（例 EscapeRoutes）]",
  "副作用": "[なし]",
  "エラー": "[範囲外の値なら invalid_argument]"
} */
std::string_view recovery_category_name(RecoveryCategory category);

/* {
  "責務": "[recovery_gain: 事故直後から復旧後までの評価の増分（復旧幅）を求める]",
  "処理": "[1: 両方が有限かを確かめる] [2: recovered - crash を返す]",
  "引数": "[crash_value: 事故直後の評価（cp）] [recovered_value: 復旧後の評価（cp）]",
  "戻り値": "[gain: 復旧幅（cp）]",
  "副作用": "[なし]",
  "エラー": "[非有限の値なら invalid_argument]",
  "補足": "[復旧幅だけで評価すると大事故ほど得になる（reward hacking）。生還の下限と組にして使う]"
} */
double recovery_gain(double crash_value, double recovered_value);

/* {
  "責務": "[recovery_diversity: 使える復旧経路の種類の数を、上限で割って [0,1] の多様性にする]",
  "処理": "[1: 先頭 max_routes 件の経路の確率を検査する] [2: 確率が正の経路の種類を重複なく数える] [3: 上限で割る]",
  "引数": "[routes: 事故後の復旧経路の列（先頭 max_routes 件だけを数える）] [max_routes: 経路の上限かつ正規化の分母（1以上）]",
  "戻り値": "[diversity: 多様性（[0,1]）。使える経路が無ければ 0]",
  "副作用": "[なし]",
  "エラー": "[確率が範囲外または非有限、または max_routes が 0 なら invalid_argument]",
  "補足": "[同じ種類の経路が複数あっても1種類と数える。単なる合法手の数は数えない]"
} */
double recovery_diversity(std::span<const RecoveryRoute> routes, std::size_t max_routes = kDefaultMaxRecoveryRoutes);

/* {
  "責務": "[evaluate_accident: 1事故の補償を、復旧の確率・生還の下限・多様性・確からしさから求める]",
  "処理": "[1: 事故の値を検査する] [2: 多様性を求める] [3: 生還の下限を満たすかを判定し、偽の保険を検出する] [4: 生還なら確率・正規化した復旧後の評価・多様性・確からしさの積を補償にする]",
  "引数": "[scenario: 事故シナリオ] [max_routes: 復旧経路の上限（1以上）]",
  "戻り値": "[coverage: 1事故の補償の結果]",
  "副作用": "[なし]",
  "エラー": "[値が範囲外または非有限なら invalid_argument]",
  "補足": "[生還の下限（kSurvivalFloorCp）未満の復旧は補償0。経路はあるが下限未満なら false_insurance として記録する]"
} */
AccidentCoverage evaluate_accident(const AccidentScenario& scenario,
                                   std::size_t max_routes = kDefaultMaxRecoveryRoutes);

/* {
  "責務": "[premium_total: 保険料の内訳を合計する]",
  "処理": "[1: 各項が0以上かつ有限かを確かめる] [2: 合計を返す]",
  "引数": "[terms: 保険料の内訳]",
  "戻り値": "[premium: 保険料（cp）]",
  "副作用": "[なし]",
  "エラー": "[負の値または非有限の値があれば invalid_argument]"
} */
double premium_total(const PremiumTerms& terms);

/* {
  "責務": "[build_policy: 候補手1手の保険つき評価を、事故ごとの補償と保険料から組み立てる]",
  "処理": "[1: 入力と重みを検査する] [2: 事故ごとの補償を求める] [3: 事故の質量で重み付けした補償と補償外の質量（切り捨て分を含む）を合計する] [4: 基準評価＋補償の加点－保険料－補償外の減点を求める]",
  "引数": "[candidate: 候補手の入力] [weights: 保険つき評価の重み] [max_routes: 復旧経路の上限（1以上）]",
  "戻り値": "[policy: 保険つき評価の結果]",
  "副作用": "[なし]",
  "エラー": "[事故の質量の合計が1を超える、値が範囲外または非有限、重みが負などなら invalid_argument]",
  "補足": "[insured_score = primary + coverage_bonus * coverage - premium_weight * premium - uninsured_tail_penalty * uninsured_tail]"
} */
InsurancePolicy build_policy(const CandidateInput& candidate, const InsuranceWeights& weights = {},
                             std::size_t max_routes = kDefaultMaxRecoveryRoutes);

/* {
  "責務": "[apply_budget: 候補手の列を予算（上位N件・事故の上位K件・経路の上限）へ切り詰める]",
  "処理": "[1: 予算と入力の値を検査する] [2: 基準評価の高い順に安定して並べ、上位N件を残す] [3: 各候補の事故を質量の大きい順に上位K件へ切り、切り捨て分を dropped_weight へ足す]",
  "引数": "[candidates: 候補手の入力の列] [budget: 予算]",
  "戻り値": "[bounded: 切り詰めた候補手の入力の列]",
  "副作用": "[なし]",
  "エラー": "[予算の値が0なら invalid_argument]",
  "補足": "[同点は元の順序を保つ。切り捨てた事故の質量は補償外として数える（安全側）。復旧経路の上限は evaluate_accident が max_recovery_routes で数えるため、ここでは切らない]"
} */
std::vector<CandidateInput> apply_budget(std::span<const CandidateInput> candidates, const InsuranceBudget& budget);

/* {
  "責務": "[evaluate_candidates: 予算で切り詰めた候補手ごとに保険つき評価を求める]",
  "処理": "[1: apply_budget で切り詰める] [2: 候補ごとに build_policy を呼ぶ]",
  "引数": "[candidates: 候補手の入力の列] [weights: 保険つき評価の重み] [budget: 予算]",
  "戻り値": "[policies: 切り詰めた候補の保険つき評価の列]",
  "副作用": "[なし]",
  "エラー": "[入力・重み・予算が不正なら invalid_argument]"
} */
std::vector<InsurancePolicy> evaluate_candidates(std::span<const CandidateInput> candidates,
                                                 const InsuranceWeights& weights = {},
                                                 const InsuranceBudget& budget = {});

/* {
  "責務": "[select_insured: 保険つき評価が最大の候補手の添字を返す]",
  "処理": "[1: 空なら nullopt を返す] [2: insured_score が最大のものを選ぶ] [3: 同点は先の候補を選ぶ]",
  "引数": "[policies: 保険つき評価の列]",
  "戻り値": "[index: 選んだ候補の添字（policies 内の位置）。候補が無ければ nullopt]",
  "副作用": "[なし]",
  "エラー": "[非有限の insured_score があれば invalid_argument]"
} */
std::optional<std::size_t> select_insured(std::span<const InsurancePolicy> policies);

/* {
  "責務": "[insurance_effective: この手で保険が効いているかを判定する。RecoveryValue が無保険の値より高いときだけ真（GUI の「この手は保険が効いている」）]",
  "処理": "[1: 各事故の質量と復旧幅が有限かを確かめる] [2: 生還した事故（insured）の質量と正の復旧幅の積を合計する] [3: 合計が 0 より大きければ真]",
  "引数": "[policy: 候補手の保険つき評価]",
  "戻り値": "[effective: 保険が効いていれば true]",
  "副作用": "[なし]",
  "エラー": "[事故の質量または復旧幅が非有限なら invalid_argument]",
  "補足": "[#388 既定値。RecoveryValue は生還した事故では max(crash, recovered)、それ以外では crash とし、無保険の値（全事故の crash）との差で判定する。切り捨て分（dropped_weight）は crash が無いため含めない]"
} */
bool insurance_effective(const InsurancePolicy& policy);

/* {
  "責務": "[is_uninsured_accident: 1事故が UninsuredTail に該当するか（この事故だけ無保険）を判定する]",
  "処理": "[1: 事故の質量と復旧幅が有限かを確かめる] [2: 質量が正で、生還の補償が無い（insured が偽）なら真]",
  "引数": "[accident: 1事故の補償の結果]",
  "戻り値": "[uninsured: UninsuredTail に該当すれば true]",
  "副作用": "[なし]",
  "エラー": "[事故の質量または復旧幅が非有限なら invalid_argument]",
  "補足": "[#388 既定値。偽の保険（false_insurance）も補償外として該当する。質量が 0 の事故は尾部の質量が無いため該当しない]"
} */
bool is_uninsured_accident(const AccidentCoverage& accident);

/* {
  "責務": "[is_unused_insurance: 保険を買ったが、その保険の事故が実際に発生しなかった局面かを判定する（dataset の unused insurance ラベル）]",
  "処理": "[1: 実際に起きた事故の種類が有効かを確かめる] [2: 保険の事故（insured で質量が正）が1件以上あれば購入とみなす] [3: 購入があり、起きた事故が保険の事故の種類と一致しない（または起きなかった）なら真]",
  "引数": "[policy: 候補手の保険つき評価] [occurred: 実際の局面で起きた事故の種類（起きなければ nullopt）]",
  "戻り値": "[unused: 保険を買ったが使われなかった局面なら true]",
  "副作用": "[なし]",
  "エラー": "[事故の種類が範囲外、または事故の質量・復旧幅が非有限なら invalid_argument]",
  "補足": "[#388 既定値。購入は『保険の事故が1件以上ある』で定める。起きた事故が保険の事故の種類と一致すれば保険は使われたので偽]"
} */
bool is_unused_insurance(const InsurancePolicy& policy, std::optional<AccidentType> occurred);

} // namespace kadoka::insurance
