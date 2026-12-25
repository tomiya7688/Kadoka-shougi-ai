#include "kadoka/eggra_bank/debt_model.hpp"

#include <cmath>
#include <stdexcept>

namespace kadoka::eggra_bank {

namespace {

// 値が有限かつ0以上かを判定する。
bool is_finite_non_negative(double value) {
    return std::isfinite(value) && value >= 0.0;
}

// 値が有限かつ0以上1以下（確率・確信度）かを判定する。
bool is_unit_interval(double value) {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

} // namespace

double default_interest_rate(DebtType type) {
    switch (type) {
    case DebtType::Material:
        return 0.08; // Issue #389 の帳簿例
    case DebtType::Tempo:
        return 0.12; // Issue #389 の帳簿例
    case DebtType::KingSafety:
        return 0.25; // Issue #389 の帳簿例（高金利）
    case DebtType::Space:
        return 0.05; // Issue #389 の「低」の既定値
    case DebtType::Mobility:
    case DebtType::Structure:
    case DebtType::Initiative:
        return 0.10; // Issue #389 の未確定値の中間値
    }
    throw std::invalid_argument("未知の DebtType です");
}

bool is_repayment_source_for(DebtType type, RepaymentSource source) {
    // 返済源は列挙の範囲内かを確かめる（範囲外の値は未知として拒否する）
    if (static_cast<int>(source) < static_cast<int>(RepaymentSource::MaterialRecovery) ||
        static_cast<int>(source) > static_cast<int>(RepaymentSource::ForcedSequenceGain)) {
        throw std::invalid_argument("未知の RepaymentSource です");
    }
    switch (type) {
    case DebtType::Material:
        return source == RepaymentSource::MaterialRecovery;
    case DebtType::Tempo:
        return source == RepaymentSource::InitiativeConversion || source == RepaymentSource::ForcedSequenceGain;
    case DebtType::KingSafety:
        return source == RepaymentSource::KingAttackGain;
    case DebtType::Space:
        // 空間の損は突破で取り戻す（仮、#389）
        return source == RepaymentSource::BreakthroughGain;
    case DebtType::Mobility:
        // 機動力の損は成りで取り戻す（仮、#389）
        return source == RepaymentSource::PromotionGain;
    case DebtType::Structure:
        // 構造の損は強制手順で整える（仮、#389）
        return source == RepaymentSource::ForcedSequenceGain;
    case DebtType::Initiative:
        // 主導権の損は主導権の転換で取り戻す（仮、#389）
        return source == RepaymentSource::InitiativeConversion;
    }
    throw std::invalid_argument("未知の DebtType です");
}

std::string_view to_string(DebtType type) {
    switch (type) {
    case DebtType::Material:
        return "Material";
    case DebtType::Tempo:
        return "Tempo";
    case DebtType::KingSafety:
        return "KingSafety";
    case DebtType::Space:
        return "Space";
    case DebtType::Mobility:
        return "Mobility";
    case DebtType::Structure:
        return "Structure";
    case DebtType::Initiative:
        return "Initiative";
    }
    throw std::invalid_argument("未知の DebtType です");
}

std::string_view to_string(DebtStatus status) {
    switch (status) {
    case DebtStatus::Open:
        return "Open";
    case DebtStatus::Delinquent:
        return "Delinquent";
    case DebtStatus::Closed:
        return "Closed";
    case DebtStatus::Default:
        return "Default";
    }
    throw std::invalid_argument("未知の DebtStatus です");
}

double required_repayment(double principal, double interest_rate, int issued_ply, int ply) {
    // 元本は正の有限値でなければ利息の意味がない
    if (!std::isfinite(principal) || principal <= 0.0) {
        throw std::invalid_argument("principal は正の有限値である必要があります");
    }
    if (!is_finite_non_negative(interest_rate)) {
        throw std::invalid_argument("interest_rate は0以上の有限値である必要があります");
    }
    if (issued_ply < 0 || ply < 0) {
        throw std::invalid_argument("手数は0以上である必要があります");
    }
    // 発行前の手数では利息を発生させない
    const int elapsed = ply > issued_ply ? ply - issued_ply : 0;
    return principal * (1.0 + interest_rate * static_cast<double>(elapsed));
}

void validate_plan(const RepaymentPlan& plan, int issued_ply) {
    if (!is_finite_non_negative(plan.expected_repayment)) {
        throw std::invalid_argument("expected_repayment は0以上の有限値である必要があります");
    }
    if (!is_unit_interval(plan.confidence)) {
        throw std::invalid_argument("confidence は0以上1以下である必要があります");
    }
    if (issued_ply < 0 || plan.expected_maturity <= issued_ply) {
        throw std::invalid_argument("expected_maturity は発行手数より後である必要があります");
    }
}

double default_risk_from_confidence(double confidence) {
    if (!is_unit_interval(confidence)) {
        throw std::invalid_argument("confidence は0以上1以下である必要があります");
    }
    return 1.0 - confidence;
}

double credit_score(const RepaymentPlan& plan, double required) {
    if (!std::isfinite(required) || required <= 0.0) {
        throw std::invalid_argument("required は正の有限値である必要があります");
    }
    if (!is_finite_non_negative(plan.expected_repayment) || !is_unit_interval(plan.confidence)) {
        throw std::invalid_argument("返済計画の expected_repayment または confidence が範囲外です");
    }
    return plan.confidence * plan.expected_repayment / required;
}

} // namespace kadoka::eggra_bank
