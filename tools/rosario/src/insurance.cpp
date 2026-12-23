#include "kadoka/rosario/insurance.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <numeric>
#include <stdexcept>
#include <string>

namespace kadoka::rosario {
namespace {

// 重みの合計の許容誤差（浮動小数の丸めを許す）
constexpr double kWeightSumTolerance = 1e-9;

/*
{
  "責務": {
    "require_in_range": "値が [low, high] の有限値であることを否定形で確かめる"
  },
  "処理": [
    "1: 値が範囲内かを否定形で確かめる（NaN は範囲外になる）",
    "2: 範囲外なら例外を送出する"
  ],
  "引数": {
    "value": "検査する値",
    "low": "下限",
    "high": "上限",
    "message": "例外メッセージ"
  },
  "戻り値": {},
  "副作用": [],
  "エラー": {
    "invalid_argument": "値が範囲外または非有限"
  }
}
*/
void require_in_range(const double value, const double low, const double high, const char* message) {
    // 否定形で書き、NaN も範囲外として扱う
    if (!(value >= low && value <= high))
        throw std::invalid_argument(message);
}

/*
{
  "責務": {
    "kind_index": "復旧手段の種類を配列の添字に変換する"
  },
  "処理": [
    "1: 種類を整数にする",
    "2: 範囲外なら例外を送出する",
    "3: 添字を返す"
  ],
  "引数": {
    "kind": "復旧手段の種類"
  },
  "戻り値": {
    "index": "0 以上 kRecoveryKindCount 未満の添字"
  },
  "副作用": [],
  "エラー": {
    "invalid_argument": "種類が列挙の範囲外"
  }
}
*/
std::size_t kind_index(const RecoveryKind kind) {
    const auto index = static_cast<std::size_t>(kind);
    if (index >= kRecoveryKindCount)
        throw std::invalid_argument("RecoveryKind is out of range");
    return index;
}

/*
{
  "責務": {
    "validate_config": "保険評価の設定を検査する"
  },
  "処理": [
    "1: 重みが 0 以上の有限値かを確かめる",
    "2: cvar_alpha が (0,1] にあるかを確かめる",
    "3: viable_probability が (0,1] にあるかを確かめる",
    "4: survival_floor が [-1,1] にあるかを確かめる"
  ],
  "引数": {
    "config": "検査する設定"
  },
  "戻り値": {},
  "副作用": [],
  "エラー": {
    "invalid_argument": "設定のいずれかが範囲外"
  }
}
*/
void validate_config(const InsuranceConfig& config) {
    for (const double weight : {config.lambda, config.premium_weight, config.uninsured_weight}) {
        if (!(weight >= 0.0) || !std::isfinite(weight))
            throw std::invalid_argument("InsuranceConfig weights must be finite and non-negative");
    }
    require_in_range(config.cvar_alpha, 0.0, 1.0, "cvar_alpha must be in (0, 1]");
    if (config.cvar_alpha <= 0.0)
        throw std::invalid_argument("cvar_alpha must be in (0, 1]");
    require_in_range(config.viable_probability, 0.0, 1.0, "viable_probability must be in (0, 1]");
    if (config.viable_probability <= 0.0)
        throw std::invalid_argument("viable_probability must be in (0, 1]");
    require_in_range(config.survival_floor, -1.0, 1.0, "survival_floor must be in [-1, 1]");
}

/*
{
  "責務": {
    "validate_route": "復旧経路の値を検査する"
  },
  "処理": [
    "1: 確率と信頼度が [0,1] にあるかを確かめる",
    "2: 復旧後の値が [-1,1] にあるかを確かめる"
  ],
  "引数": {
    "route": "検査する経路"
  },
  "戻り値": {},
  "副作用": [],
  "エラー": {
    "invalid_argument": "経路の値が範囲外または非有限"
  }
}
*/
void validate_route(const RecoveryRoute& route) {
    require_in_range(route.probability, 0.0, 1.0, "route probability must be in [0, 1]");
    require_in_range(route.confidence, 0.0, 1.0, "route confidence must be in [0, 1]");
    require_in_range(route.recovered_value, -1.0, 1.0, "route recovered_value must be in [-1, 1]");
}

} // namespace

/*
{
  "責務": {"recovery_gain": "事故後の復旧幅（RecoveryGain）を、復旧後の値から事故直後の値を引いて求める"},
  "処理": ["1: 両方の値が [-1,1] の有限値かを確かめる", "2: 復旧後の値から事故直後の値を引く"],
  "引数": {"crash_value": "事故直後の値", "recovered_value": "復旧後の値"},
  "戻り値": {"gain": "復旧幅（[-2,2]）"},
  "副作用": [],
  "エラー": {"invalid_argument": "値が範囲外または非有限"},
  "補足": ["復旧幅だけでは大事故ほど得になる報酬の悪用が起きるため、補償の計算にはこの値を使わない"]
}
*/
double recovery_gain(const double crash_value, const double recovered_value) {
    require_in_range(crash_value, -1.0, 1.0, "crash_value must be in [-1, 1]");
    require_in_range(recovered_value, -1.0, 1.0, "recovered_value must be in [-1, 1]");
    return recovered_value - crash_value;
}

/*
{
  "責務": {"recovery_probability": "復旧手段の種類ごとの成功確率から、少なくとも1つ成功する確率を独立性の仮定（#388）で求める"},
  "処理": ["1: 各確率が [0,1] の有限値かを確かめる", "2: 1 から各確率の補数の積を引く"],
  "引数": {"kind_probabilities": "復旧手段の種類ごとの成功確率（同じ種類は代表1つだけを渡す）"},
  "戻り値": {"probability": "少なくとも1つ成功する確率（[0,1]）。空なら 0"},
  "副作用": [],
  "エラー": {"invalid_argument": "確率が範囲外または非有限"}
}
*/
double recovery_probability(std::span<const double> kind_probabilities) {
    // 成功しない確率の積を取り、最後に補数にする
    double all_fail = 1.0;
    for (const double probability : kind_probabilities) {
        require_in_range(probability, 0.0, 1.0, "kind probability must be in [0, 1]");
        all_fail *= 1.0 - probability;
    }
    return std::clamp(1.0 - all_fail, 0.0, 1.0);
}

/*
{
  "責務": {"recovery_diversity": "復旧手段の種類の分散を Gini-Simpson 指数（1 - Σs²）で求める"},
  "処理": ["1: 各確率が [0,1] の有限値かを確かめる", "2: 合計が 0 なら 0 を返す", "3: 合計で割った各種類の割合 s を求める", "4: 1 から Σs² を引く"],
  "引数": {"kind_probabilities": "復旧手段の種類ごとの成功確率"},
  "戻り値": {"diversity": "多様性（[0,1)）。経路が1種類だけなら 0"},
  "副作用": [],
  "エラー": {"invalid_argument": "確率が範囲外または非有限"}
}
*/
double recovery_diversity(std::span<const double> kind_probabilities) {
    double total = 0.0;
    for (const double probability : kind_probabilities) {
        require_in_range(probability, 0.0, 1.0, "kind probability must be in [0, 1]");
        total += probability;
    }
    if (total <= 0.0)
        return 0.0;

    // 合計で割った割合の二乗和を 1 から引く
    double square_sum = 0.0;
    for (const double probability : kind_probabilities) {
        const double share = probability / total;
        square_sum += share * share;
    }
    return std::clamp(1.0 - square_sum, 0.0, 1.0);
}

/*
{
  "責務": {"tail_weighted_mean": "値の列を重み付きで並べ、悪い側の質量 alpha の平均（CVaR 型の下側平均）を求める"},
  "処理": ["1: 値と重みの件数が同じか、値が有限か、重みが非負の有限値かを確かめる", "2: 重みの合計 W が 0 なら 0 を返す", "3: 値の小さい順（同値は添字の順）に並べる", "4: 質量 alpha * W を小さい値から順に埋める", "5: 埋めた値の重み付き和を質量で割って返す"],
  "引数": {"values": "事故ごとの値", "weights": "事故ごとの重み", "alpha": "悪い側の質量の割合（(0,1]）。1 なら重み付き平均"},
  "戻り値": {"mean": "悪い側の平均"},
  "副作用": [],
  "エラー": {"invalid_argument": "件数の不一致・非有限・負の重み・alpha が (0,1] の外"}
}
*/
double tail_weighted_mean(std::span<const double> values, std::span<const double> weights, const double alpha) {
    if (values.size() != weights.size())
        throw std::invalid_argument("tail_weighted_mean: values and weights must have the same size");
    require_in_range(alpha, 0.0, 1.0, "tail_weighted_mean: alpha must be in (0, 1]");
    if (alpha <= 0.0)
        throw std::invalid_argument("tail_weighted_mean: alpha must be in (0, 1]");

    double total = 0.0;
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (!std::isfinite(values[i]))
            throw std::invalid_argument("tail_weighted_mean: values must be finite");
        if (!(weights[i] >= 0.0) || !std::isfinite(weights[i]))
            throw std::invalid_argument("tail_weighted_mean: weights must be finite and non-negative");
        total += weights[i];
    }
    if (total <= 0.0)
        return 0.0;

    // 値の小さい順に並べる（同値は添字の順で、結果を決定的にする）
    std::vector<std::size_t> order(values.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(),
                     [&values](const std::size_t lhs, const std::size_t rhs) { return values[lhs] < values[rhs]; });

    // 悪い側から質量 alpha * W を埋める
    const double mass = alpha * total;
    double remaining = mass;
    double weighted_sum = 0.0;
    for (const std::size_t index : order) {
        if (remaining <= 0.0)
            break;
        const double take = std::min(weights[index], remaining);
        weighted_sum += take * values[index];
        remaining -= take;
    }
    return weighted_sum / mass;
}

/*
{
  "責務": {"insurance_premium": "保険料の4項目を合計する"},
  "処理": ["1: 各項目が 0 以上の有限値かを確かめる", "2: 4項目を合計する"],
  "引数": {"premium": "保険料の内訳"},
  "戻り値": {"total": "保険料の合計（0以上）"},
  "副作用": [],
  "エラー": {"invalid_argument": "負の値または非有限の値がある"}
}
*/
double insurance_premium(const Premium& premium) {
    for (const double item :
         {premium.immediate_sacrifice, premium.tempo_cost, premium.passive_piece_cost, premium.opportunity_cost}) {
        if (!(item >= 0.0) || !std::isfinite(item))
            throw std::invalid_argument("premium items must be finite and non-negative");
    }
    return premium.immediate_sacrifice + premium.tempo_cost + premium.passive_piece_cost + premium.opportunity_cost;
}

/*
{
  "責務": {"evaluate_accident": "1つの事故シナリオの復旧確率・多様性・補償・補償外判定を求める"},
  "処理": ["1: 設定と事故の値を検査する", "2: 生存の下限を下回る経路を除き、除いた数を数える", "3: 復旧手段の種類ごとに成功確率が最大の経路を代表にする（同じ資源を二重に数えない）", "4: 代表の確率から復旧確率と多様性を求める", "5: 成功確率で重み付けして復旧後の値と信頼度を求める（代表が無ければ事故直後の値と 0）", "6: 補償を 確率 * 正規化した復旧後の値 * 多様性 * 信頼度 とし [0,1] に収める", "7: 復旧確率が viable_probability 未満なら補償外とする"],
  "引数": {"accident": "事故シナリオ", "config": "保険評価の設定"},
  "戻り値": {"evaluation": "事故ごとの評価"},
  "副作用": [],
  "エラー": {"invalid_argument": "設定・事故の値のいずれかが範囲外または非有限"},
  "補足": ["補償は復旧後の値で測り、事故直後の値や復旧幅を使わない", "経路が1本だけなら多様性が 0 になり補償も 0 になる。補償外にはならない"]
}
*/
AccidentEvaluation evaluate_accident(const AccidentCase& accident, const InsuranceConfig& config) {
    validate_config(config);
    require_in_range(accident.weight, 0.0, 1.0, "accident weight must be in [0, 1]");
    require_in_range(accident.crash_value, -1.0, 1.0, "crash_value must be in [-1, 1]");

    // 種類ごとに、生存の下限を満たす経路のうち成功確率が最大の経路を代表にする
    std::array<double, kRecoveryKindCount> kind_probability{};
    std::array<const RecoveryRoute*, kRecoveryKindCount> representative{};
    std::size_t dropped = 0;
    for (const RecoveryRoute& route : accident.routes) {
        validate_route(route);
        // 生存の下限を下回る経路は、逃げ道に見えても復旧できないものとして除く
        if (route.recovered_value < config.survival_floor) {
            ++dropped;
            continue;
        }
        const std::size_t index = kind_index(route.kind);
        // 同値のときは先に出た経路を代表にする（決定的にする）
        if (route.probability > kind_probability[index]) {
            kind_probability[index] = route.probability;
            representative[index] = &route;
        }
    }

    // 復旧確率と多様性は代表の確率から求める
    const double probability = recovery_probability(kind_probability);
    const double diversity = recovery_diversity(kind_probability);

    // 復旧後の値と信頼度は、代表の成功確率で重み付けして平均する
    double mass = 0.0;
    double recovered_sum = 0.0;
    double confidence_sum = 0.0;
    for (std::size_t index = 0; index < kRecoveryKindCount; ++index) {
        if (representative[index] == nullptr)
            continue;
        const double weight = kind_probability[index];
        mass += weight;
        recovered_sum += weight * representative[index]->recovered_value;
        confidence_sum += weight * representative[index]->confidence;
    }
    const double recovered = mass > 0.0 ? recovered_sum / mass : accident.crash_value;
    const double confidence = mass > 0.0 ? confidence_sum / mass : 0.0;

    // 補償は 復旧確率 * 正規化した復旧後の値 * 多様性 * 信頼度 とし、[0,1] に収める
    const double normalized = (recovered + 1.0) / 2.0;
    const double coverage = std::clamp(probability * normalized * diversity * confidence, 0.0, 1.0);

    AccidentEvaluation evaluation;
    evaluation.type = accident.type;
    evaluation.weight = accident.weight;
    evaluation.crash_value = accident.crash_value;
    evaluation.recovered_value = recovered;
    evaluation.recovery_probability = probability;
    evaluation.diversity = diversity;
    evaluation.confidence = confidence;
    evaluation.coverage = coverage;
    evaluation.uninsured = probability < config.viable_probability;
    evaluation.dropped_routes = dropped;
    return evaluation;
}

/*
{
  "責務": {"insured_score": "通常評価に補償を加え、保険料と補償外の尾部を引いて InsuredScore を求める"},
  "処理": ["1: 入力が有限かを確かめる", "2: primary + lambda * coverage - premium_weight * premium - uninsured_weight * uninsured_tail を求める"],
  "引数": {"primary_value": "通常評価", "coverage": "補償（InsuranceCoverage）", "premium": "保険料（InsurancePremium）", "uninsured_tail": "補償外の尾部（UninsuredTail）", "config": "保険評価の設定"},
  "戻り値": {"score": "InsuredScore（範囲は正規化しない）"},
  "副作用": [],
  "エラー": {"invalid_argument": "重みが負または非有限、または入力が非有限"}
}
*/
double insured_score(const double primary_value, const double coverage, const double premium,
                     const double uninsured_tail, const InsuranceConfig& config) {
    validate_config(config);
    if (!std::isfinite(primary_value) || !std::isfinite(coverage) || !std::isfinite(premium) ||
        !std::isfinite(uninsured_tail))
        throw std::invalid_argument("insured_score inputs must be finite");
    return primary_value + config.lambda * coverage - config.premium_weight * premium -
           config.uninsured_weight * uninsured_tail;
}

/*
{
  "責務": {"build_insurance_policy": "候補手1つの保険契約を、事故集合・保険料・通常評価から組み立てる"},
  "処理": ["1: 設定を検査し、事故の重みの合計が 1 以下かを確かめる", "2: 各事故を evaluate_accident で評価する", "3: 補償を、事故の補償の重み付き尾部平均（tail_weighted_mean）として求める", "4: 補償外の尾部を、補償外の事故の重みの合計として求める", "5: 保険料を合計する", "6: insured_score で保険を含めた評価を求める"],
  "引数": {"primary_value": "通常評価（有限）", "premium": "保険料の内訳", "accidents": "事故シナリオの列", "config": "保険評価の設定"},
  "戻り値": {"policy": "候補手1つの保険契約（telemetry 用の内訳を含む）"},
  "副作用": [],
  "エラー": {"invalid_argument": "設定・通常評価・保険料・事故のいずれかが範囲外または非有限、または事故の重みの合計が 1 を超える"}
}
*/
InsurancePolicy build_insurance_policy(const double primary_value, const Premium& premium,
                                       std::span<const AccidentCase> accidents, const InsuranceConfig& config) {
    validate_config(config);
    if (!std::isfinite(primary_value))
        throw std::invalid_argument("primary_value must be finite");

    // 事故の重みの合計は確率の総和なので 1 を超えてはならない
    double total_weight = 0.0;
    for (const AccidentCase& accident : accidents)
        total_weight += accident.weight;
    if (!(total_weight <= 1.0 + kWeightSumTolerance))
        throw std::invalid_argument("accident weights must sum to at most 1");

    InsurancePolicy policy;
    policy.primary_value = primary_value;
    policy.accidents.reserve(accidents.size());

    std::vector<double> coverages;
    std::vector<double> weights;
    coverages.reserve(accidents.size());
    weights.reserve(accidents.size());
    for (const AccidentCase& accident : accidents) {
        AccidentEvaluation evaluation = evaluate_accident(accident, config);
        // 補償外の事故の重みを尾部として合計する
        if (evaluation.uninsured)
            policy.uninsured_tail += evaluation.weight;
        coverages.push_back(evaluation.coverage);
        weights.push_back(evaluation.weight);
        policy.accidents.push_back(evaluation);
    }

    // 補償は悪い側の尾部の平均にする（平均だけで見ると危険な事故が隠れるため）
    policy.coverage = tail_weighted_mean(coverages, weights, config.cvar_alpha);
    policy.premium = insurance_premium(premium);
    policy.insured_score =
        insured_score(policy.primary_value, policy.coverage, policy.premium, policy.uninsured_tail, config);
    return policy;
}

} // namespace kadoka::rosario
