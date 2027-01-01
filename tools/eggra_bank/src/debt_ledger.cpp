#include "kadoka/eggra_bank/debt_ledger.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace kadoka::eggra_bank {

namespace {

// 残高をゼロとみなす許容誤差（浮動小数点の丸め誤差を吸収する）。
constexpr double kBalanceEpsilon = 1e-9;

// 未返済（Open または Delinquent）かを判定する。
bool is_in_progress(DebtStatus status) {
    return status == DebtStatus::Open || status == DebtStatus::Delinquent;
}

// 残高 = 必要返済額 - 返済累計 を0以上で返す。
double balance_of(const DebtEntry& entry, int ply) {
    const double required = required_repayment(entry.principal, entry.interest_rate, entry.issued_ply, ply);
    return std::max(0.0, required - entry.repaid);
}

// 手数時点の状態を、帳簿の猶予設定を使って判定する。
DebtStatus status_of(const DebtEntry& entry, int ply, const LedgerConfig& config) {
    // 残高が無ければ完済（破綻の明示より優先する）
    if (balance_of(entry, ply) <= kBalanceEpsilon) {
        return DebtStatus::Closed;
    }
    if (entry.declared_default) {
        return DebtStatus::Default;
    }
    const int maturity = entry.plan.expected_maturity;
    if (ply < maturity) {
        return DebtStatus::Open;
    }
    // 満期から猶予内は期限超過、猶予を超えたら債務不履行
    if (ply <= maturity + config.default_grace_plies) {
        return DebtStatus::Delinquent;
    }
    return DebtStatus::Default;
}

// 識別子の債務を帳簿から探す（無ければ null）。
const DebtEntry* find_entry(const std::vector<DebtEntry>& entries, DebtId id) {
    for (const DebtEntry& entry : entries) {
        if (entry.id == id) {
            return &entry;
        }
    }
    return nullptr;
}

} // namespace

DebtLedger::DebtLedger(LedgerConfig config) : config_(config) {
    if (config_.max_open_debts < 1) {
        throw std::invalid_argument("max_open_debts は1以上である必要があります");
    }
    if (config_.default_grace_plies < 0) {
        throw std::invalid_argument("default_grace_plies は0以上である必要があります");
    }
    if (config_.debt_spiral_depth < 1) {
        throw std::invalid_argument("debt_spiral_depth は1以上である必要があります");
    }
}

DebtId DebtLedger::issue(DebtType type, double principal, int issued_ply, const RepaymentPlan& plan) {
    const double rate = default_interest_rate(type);
    // 元本・利率・手数の検査は required_repayment が行う
    required_repayment(principal, rate, issued_ply, issued_ply);
    validate_plan(plan, issued_ply);
    // 未返済の件数が上限に達していれば発行しない
    if (open_count(issued_ply) >= static_cast<std::size_t>(config_.max_open_debts)) {
        throw std::invalid_argument("未返済の債務の数が max_open_debts に達しています");
    }
    DebtEntry entry;
    entry.id = next_id_;
    entry.type = type;
    entry.principal = principal;
    entry.interest_rate = rate;
    entry.issued_ply = issued_ply;
    entry.repaid = 0.0;
    entry.declared_default = false;
    entry.plan = plan;
    entries_.push_back(entry);
    return next_id_++;
}

std::vector<RepaymentAllocation> DebtLedger::repay(double amount, int ply) {
    return allocate(amount, ply, std::nullopt);
}

std::vector<RepaymentAllocation> DebtLedger::repay_from(RepaymentSource source, double amount, int ply) {
    // 未知の返済源は、帳簿が空でも拒否する（対応表の検査を先に行う）
    (void)is_repayment_source_for(DebtType::Material, source);
    return allocate(amount, ply, source);
}

std::vector<RepaymentAllocation> DebtLedger::allocate(double amount, int ply, std::optional<RepaymentSource> source) {
    if (!std::isfinite(amount) || amount < 0.0) {
        throw std::invalid_argument("返済額は0以上の有限値である必要があります");
    }
    // 残高が正の債務の添字を集める（返済源の指定があれば対応する種類だけ）
    std::vector<std::size_t> order;
    for (std::size_t i = 0; i < entries_.size(); ++i) {
        if (source && !is_repayment_source_for(entries_[i].type, *source)) {
            continue;
        }
        if (balance_of(entries_[i], ply) > kBalanceEpsilon) {
            order.push_back(i);
        }
    }
    // 利率の高い順、同じなら発行の古い順、同じなら識別子の小さい順（決定的な規則）
    std::sort(order.begin(), order.end(), [this](std::size_t a, std::size_t b) {
        const DebtEntry& x = entries_[a];
        const DebtEntry& y = entries_[b];
        if (x.interest_rate != y.interest_rate) {
            return x.interest_rate > y.interest_rate;
        }
        if (x.issued_ply != y.issued_ply) {
            return x.issued_ply < y.issued_ply;
        }
        return x.id < y.id;
    });

    std::vector<RepaymentAllocation> allocations;
    double remaining = amount;
    for (const std::size_t index : order) {
        if (remaining <= kBalanceEpsilon) {
            break;
        }
        DebtEntry& entry = entries_[index];
        // この債務へ配分できる額は残高と残りの返済額の小さい方
        const double pay = std::min(balance_of(entry, ply), remaining);
        entry.repaid += pay;
        remaining -= pay;
        allocations.push_back(RepaymentAllocation{entry.id, pay});
    }
    return allocations;
}

void DebtLedger::mark_default(DebtId id) {
    for (DebtEntry& entry : entries_) {
        if (entry.id == id) {
            entry.declared_default = true;
            return;
        }
    }
    throw std::invalid_argument("未知の債務の識別子です");
}

DebtStatus DebtLedger::status(DebtId id, int ply) const {
    for (const DebtEntry& entry : entries_) {
        if (entry.id == id) {
            return status_of(entry, ply, config_);
        }
    }
    throw std::invalid_argument("未知の債務の識別子です");
}

double DebtLedger::outstanding(DebtId id, int ply) const {
    for (const DebtEntry& entry : entries_) {
        if (entry.id == id) {
            return balance_of(entry, ply);
        }
    }
    throw std::invalid_argument("未知の債務の識別子です");
}

double DebtLedger::total_outstanding(int ply) const {
    double total = 0.0;
    for (const DebtEntry& entry : entries_) {
        total += balance_of(entry, ply);
    }
    return total;
}

std::size_t DebtLedger::open_count(int ply) const {
    std::size_t count = 0;
    for (const DebtEntry& entry : entries_) {
        if (is_in_progress(status_of(entry, ply, config_))) {
            ++count;
        }
    }
    return count;
}

LedgerSummary DebtLedger::summarize(int ply) const {
    LedgerSummary summary;
    double rate_sum = 0.0;
    for (const DebtEntry& entry : entries_) {
        summary.total_outstanding += balance_of(entry, ply);
        const DebtStatus status = status_of(entry, ply, config_);
        switch (status) {
        case DebtStatus::Open:
            ++summary.open_count;
            rate_sum += entry.interest_rate;
            break;
        case DebtStatus::Delinquent:
            ++summary.open_count;
            ++summary.delinquent_count;
            rate_sum += entry.interest_rate;
            break;
        case DebtStatus::Closed:
            ++summary.closed_count;
            break;
        case DebtStatus::Default:
            ++summary.default_count;
            break;
        }
    }
    if (summary.open_count > 0) {
        summary.average_interest = rate_sum / static_cast<double>(summary.open_count);
    }
    return summary;
}

const std::vector<DebtEntry>& DebtLedger::entries() const noexcept {
    return entries_;
}

const LedgerConfig& DebtLedger::config() const noexcept {
    return config_;
}

void DebtLedger::record_refinance(DebtId new_id, DebtId old_id) {
    if (find_entry(entries_, new_id) == nullptr || find_entry(entries_, old_id) == nullptr) {
        throw std::invalid_argument("未知の債務の識別子です");
    }
    // 旧債務は新規より先に発行されているはず（由来は旧から新への一方向で、循環しない）
    if (old_id >= new_id) {
        throw std::invalid_argument("由来の旧債務は新規債務より先に発行されている必要があります");
    }
    std::vector<DebtId>& olds = origins_[new_id];
    if (std::find(olds.begin(), olds.end(), old_id) != olds.end()) {
        throw std::invalid_argument("同じ由来が既に記録されています");
    }
    olds.push_back(old_id);
}

std::vector<DebtId> DebtLedger::refinanced_from(DebtId id) const {
    if (find_entry(entries_, id) == nullptr) {
        throw std::invalid_argument("未知の債務の識別子です");
    }
    const auto it = origins_.find(id);
    if (it == origins_.end()) {
        return {};
    }
    return it->second;
}

int DebtLedger::refinance_depth(DebtId id) const {
    // 未知の識別子は refinanced_from が拒否する
    const std::vector<DebtId> olds = refinanced_from(id);
    if (olds.empty()) {
        return 0;
    }
    int deepest = 0;
    for (const DebtId old_id : olds) {
        deepest = std::max(deepest, refinance_depth(old_id));
    }
    return deepest + 1;
}

bool DebtLedger::is_debt_spiral(DebtId id) const {
    return refinance_depth(id) >= config_.debt_spiral_depth;
}

} // namespace kadoka::eggra_bank
