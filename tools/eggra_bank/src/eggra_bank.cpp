#include "kadoka/bank/eggra_bank.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::bank {

namespace {

/*
{
  "責務": { "kEpsilon": "残高を0とみなす誤差の上限" }
}
*/
constexpr double kEpsilon = 1e-9;

/*
{
  "責務": { "require_non_negative": "値が有限かつ0以上であることを検査し、違反なら例外にする" },
  "引数": { "value": "検査する値", "name": "例外文に使う名前" },
  "エラー": { "std::invalid_argument": "値が負または有限でない" }
}
*/
void require_non_negative(double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0)
        throw std::invalid_argument(std::string(name) + " は有限かつ0以上である必要があります");
}

/*
{
  "責務": { "require_unit_interval": "値が有限かつ0から1の範囲にあることを検査し、違反なら例外にする" },
  "引数": { "value": "検査する値", "name": "例外文に使う名前" },
  "エラー": { "std::invalid_argument": "値が0から1の範囲外、または有限でない" }
}
*/
void require_unit_interval(double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument(std::string(name) + " は0から1の範囲である必要があります");
}

/*
{
  "責務": { "is_open_status": "借金が未完了（返済中または期限超過）かを判定する" },
  "引数": { "status": "判定する借金の状態" },
  "戻り値": "Open または Delinquent なら true",
  "エラー": "なし"
}
*/
bool is_open_status(DebtStatus status) noexcept {
    return status == DebtStatus::Open || status == DebtStatus::Delinquent;
}

} // namespace

/*
{
  "責務": { "type_weight": "借金の種類ごとの正規化係数を返す。異なる単位の損を同じ借金単位へ揃える" },
  "引数": { "type": "借金の種類" },
  "戻り値": "正規化係数（0より大きい）",
  "エラー": "なし"
}
*/
double type_weight(DebtType type) noexcept {
    switch (type) {
    case DebtType::Material:
        return 1.0; /* #389 調整前の既定値 */
    case DebtType::Tempo:
        return 1.0; /* #389 調整前の既定値 */
    case DebtType::KingSafety:
        return 1.0; /* #389 調整前の既定値 */
    }
    return 1.0;
}

/*
{
  "責務": { "interest_rate_for": "借金の種類ごとの1手あたりの利率を返す。玉形の借金は高利、駒損は中利とする" },
  "引数": { "type": "借金の種類" },
  "戻り値": "1手あたりの利率（0以上）",
  "エラー": "なし"
}
*/
double interest_rate_for(DebtType type) noexcept {
    switch (type) {
    case DebtType::Material:
        return 0.08; /* #389 調整前の既定値 */
    case DebtType::Tempo:
        return 0.12; /* #389 調整前の既定値 */
    case DebtType::KingSafety:
        return 0.25; /* #389 調整前の既定値 */
    }
    return 0.0;
}

/*
{
  "責務": { "normalize_principal": "即時の損を正規化した元本へ変換する" },
  "処理": ["raw_loss が有限かつ0以上か検査する", "種類ごとの係数を掛ける"],
  "引数": { "type": "借金の種類", "raw_loss": "即時の損（0以上）" },
  "戻り値": "正規化した元本",
  "エラー": { "std::invalid_argument": "raw_loss が負または有限でない" }
}
*/
double normalize_principal(DebtType type, double raw_loss) {
    require_non_negative(raw_loss, "raw_loss");
    return raw_loss * type_weight(type);
}

/*
{
  "責務": { "required_repayment": "元本と利率から、経過手数後に必要な返済額を計算する" },
  "処理": ["引数が範囲内か検査する", "principal * (1 + rate * elapsed_ply) を返す"],
  "引数": { "principal": "元本（0以上）", "rate": "利率（0以上）", "elapsed_ply": "発行からの経過手数（0以上）" },
  "戻り値": "必要な返済額",
  "エラー": { "std::invalid_argument": "引数が範囲外" }
}
*/
double required_repayment(double principal, double rate, int elapsed_ply) {
    require_non_negative(principal, "principal");
    require_non_negative(rate, "rate");
    if (elapsed_ply < 0)
        throw std::invalid_argument("elapsed_ply は0以上である必要があります");
    return principal * (1.0 + rate * static_cast<double>(elapsed_ply));
}

/*
{
  "責務": { "expected_repayment": "返済計画の予定返済額の合計を返す" },
  "引数": { "plan": "返済計画" },
  "戻り値": "予定返済額の合計",
  "エラー": { "std::invalid_argument": "予定返済額が負または有限でない" }
}
*/
double expected_repayment(const RepaymentPlan& plan) {
    double total = 0.0;
    for (const PlannedRepayment& event : plan.expected_events) {
        require_non_negative(event.amount, "expected amount");
        total += event.amount;
    }
    return total;
}

/*
{
  "責務": { "credit_score": "返済計画の信用度を、信頼度・予定返済・必要返済から計算する" },
  "処理": ["required が0より大きいか検査する", "confidence * expected / required を計算し0から1へ丸める"],
  "引数": { "plan": "返済計画", "required": "経過時点での必要返済額（0より大きい）" },
  "戻り値": "信用度（0から1）",
  "エラー": { "std::invalid_argument": "required が0以下、または信頼度が範囲外" }
}
*/
double credit_score(const RepaymentPlan& plan, double required) {
    require_unit_interval(plan.confidence, "confidence");
    if (!std::isfinite(required) || required <= 0.0)
        throw std::invalid_argument("required は有限かつ0より大きい必要があります");
    const double score = plan.confidence * expected_repayment(plan) / required;
    return std::clamp(score, 0.0, 1.0);
}

/*
{
  "責務": { "approve_loan": "候補の新規借金を承認するかを判定する" },
  "処理": ["credit が min_credit 以上かつ default_risk が max_default_risk 以下なら承認する"],
  "引数": { "credit": "信用度", "default_risk": "貸倒れ危険", "policy": "融資の閾値" },
  "戻り値": "承認するなら true",
  "エラー": "なし"
}
*/
bool approve_loan(double credit, double default_risk, const CreditPolicy& policy) noexcept {
    return credit >= policy.min_credit && default_risk <= policy.max_default_risk;
}

/*
{
  "責務": { "bank_score": "候補手の銀行評価を、基礎評価に有界な補正を加えて返す" },
  "処理": [
    "loan_profit を 0 から tolerance_bonus_cap の範囲へ丸めて加点する",
    "既存借金の減点と新規貸倒れ危険を引く",
    "返済予定額は基礎評価に二重計上しない"
  ],
  "引数": {
    "base_value": "基礎評価",
    "loan_profit": "融資の期待利益",
    "outstanding_penalty": "既存借金の減点（0以上）",
    "new_default_risk": "新規の貸倒れ危険（0以上）",
    "policy": "融資の閾値"
  },
  "戻り値": "銀行評価",
  "エラー": "なし"
}
*/
double bank_score(double base_value, double loan_profit, double outstanding_penalty, double new_default_risk,
                  const CreditPolicy& policy) noexcept {
    double bonus = 0.0;
    if (loan_profit > 0.0)
        bonus = std::min(loan_profit, policy.tolerance_bonus_cap);
    return base_value + bonus - outstanding_penalty - new_default_risk;
}

/*
{
  "責務": { "DebtLedger": "融資の閾値を指定して空の帳簿を作る" },
  "引数": { "policy": "融資の閾値と上限" },
  "エラー": { "std::invalid_argument": "credit_limit が負または有限でない" }
}
*/
DebtLedger::DebtLedger(CreditPolicy policy) : policy_(policy) {
    require_non_negative(policy_.credit_limit, "credit_limit");
}

/*
{
  "責務": { "issue": "借金を発行し帳簿へ記録する" },
  "処理": [
    "入力を検査する",
    "残高を発行時点まで更新する",
    "未完了数と未返済残高の合計が上限内なら記録する"
  ],
  "引数": {
    "type": "借金の種類",
    "raw_loss": "即時の損（0より大きい）",
    "issued_ply": "発行手数",
    "plan": "返済計画",
    "default_risk": "貸倒れ危険（0から1）"
  },
  "戻り値": "発行した借金の番号。上限を超える時は nullopt",
  "エラー": { "std::invalid_argument": "入力が範囲外、または発行手数が過去" }
}
*/
std::optional<DebtId> DebtLedger::issue(DebtType type, double raw_loss, int issued_ply, RepaymentPlan plan,
                                        double default_risk) {
    const double principal = normalize_principal(type, raw_loss);
    if (principal <= 0.0)
        throw std::invalid_argument("raw_loss は0より大きい必要があります");
    require_unit_interval(default_risk, "default_risk");
    require_unit_interval(plan.confidence, "confidence");
    expected_repayment(plan);
    if (plan.expected_maturity < issued_ply)
        throw std::invalid_argument("expected_maturity は発行手数以上である必要があります");

    accrue(issued_ply);
    if (open_count() >= policy_.max_open_debts)
        return std::nullopt;
    if (total_outstanding() + principal > policy_.credit_limit + kEpsilon)
        return std::nullopt;

    DebtEntry entry;
    entry.id = next_id_;
    entry.type = type;
    entry.principal = principal;
    entry.interest_rate = interest_rate_for(type);
    entry.issued_ply = issued_ply;
    entry.maturity_ply = plan.expected_maturity;
    entry.repaid = 0.0;
    entry.outstanding = principal;
    entry.default_risk = default_risk;
    entry.status = DebtStatus::Open;
    entry.plan = std::move(plan);
    entries_.push_back(entry);
    ++next_id_;
    return entry.id;
}

/*
{
  "責務": { "allocate_repayment": "返済の源泉から得た利得を、発行の古い借金から順に充当する" },
  "処理": ["残高を指定手数へ更新する", "未完了の借金へ残高を上限として充当する", "充当後の余りを返す"],
  "引数": { "ply": "現在の手数", "gain": "返済の利得（0以上）" },
  "戻り値": "充当されなかった余り",
  "エラー": { "std::invalid_argument": "gain が負または有限でない、または手数が過去" }
}
*/
double DebtLedger::allocate_repayment(int ply, double gain) {
    require_non_negative(gain, "gain");
    accrue(ply);
    double left = gain;
    for (DebtEntry& entry : entries_) {
        if (left <= 0.0)
            break;
        if (!is_open_status(entry.status) || entry.outstanding <= 0.0)
            continue;
        const double paid = std::min(left, entry.outstanding);
        entry.repaid += paid;
        entry.outstanding -= paid;
        left -= paid;
        if (entry.outstanding <= kEpsilon) {
            entry.outstanding = 0.0;
            entry.status = DebtStatus::Closed;
        }
    }
    return left;
}

/*
{
  "責務": { "advance_to": "指定手数まで残高と状態を更新する" },
  "処理": ["利息を加えて残高を再計算する", "残高0は Closed にする", "期限到来の未完済は Delinquent にする"],
  "引数": { "ply": "更新先の手数" },
  "エラー": { "std::invalid_argument": "手数が過去" }
}
*/
void DebtLedger::advance_to(int ply) {
    accrue(ply);
}

/*
{
  "責務": { "mark_default": "返済計画の崩壊が確認された借金を Default にする" },
  "引数": { "id": "借金の番号" },
  "エラー": { "std::invalid_argument": "番号が無い、または完済済み" }
}
*/
void DebtLedger::mark_default(DebtId id) {
    for (DebtEntry& entry : entries_) {
        if (entry.id != id)
            continue;
        if (entry.status == DebtStatus::Closed)
            throw std::invalid_argument("完済済みの借金は Default にできません");
        entry.status = DebtStatus::Default;
        return;
    }
    throw std::invalid_argument("借金の番号が見つかりません");
}

/*
{
  "責務": { "find": "借金番号から帳簿の項目を探す" },
  "引数": { "id": "借金の番号" },
  "戻り値": "見つかった項目。無ければ nullptr",
  "エラー": "なし"
}
*/
const DebtEntry* DebtLedger::find(DebtId id) const noexcept {
    for (const DebtEntry& entry : entries_) {
        if (entry.id == id)
            return &entry;
    }
    return nullptr;
}

/*
{
  "責務": { "entries": "発行順の借金一覧を参照する" },
  "戻り値": "借金の一覧",
  "エラー": "なし"
}
*/
const std::vector<DebtEntry>& DebtLedger::entries() const noexcept {
    return entries_;
}

/*
{
  "責務": { "total_outstanding": "Open と Delinquent の未返済残高の合計を返す" },
  "戻り値": "未返済残高の合計",
  "エラー": "なし"
}
*/
double DebtLedger::total_outstanding() const noexcept {
    double total = 0.0;
    for (const DebtEntry& entry : entries_) {
        if (is_open_status(entry.status))
            total += entry.outstanding;
    }
    return total;
}

/*
{
  "責務": { "open_count": "未完了（Open と Delinquent）の借金の数を返す" },
  "戻り値": "未完了の借金の数",
  "エラー": "なし"
}
*/
std::size_t DebtLedger::open_count() const noexcept {
    return static_cast<std::size_t>(std::count_if(entries_.begin(), entries_.end(),
                                                  [](const DebtEntry& entry) { return is_open_status(entry.status); }));
}

/*
{
  "責務": { "policy": "融資の閾値を参照する" },
  "戻り値": "融資の閾値と上限",
  "エラー": "なし"
}
*/
const CreditPolicy& DebtLedger::policy() const noexcept {
    return policy_;
}

/*
{
  "責務": { "accrue": "全借金の残高と状態を指定手数の時点へ更新する" },
  "処理": [
    "手数が過去なら拒否する",
    "必要返済額から返済済み額を引いて残高を再計算する",
    "残高0の未完了は Closed、期限到来の未完了は Delinquent にする"
  ],
  "引数": { "ply": "更新先の手数" },
  "副作用": "帳簿の残高と状態を書き換える",
  "エラー": { "std::invalid_argument": "手数が過去" }
}
*/
void DebtLedger::accrue(int ply) {
    if (ply < as_of_ply_)
        throw std::invalid_argument("手数は過去へ戻せません");
    for (DebtEntry& entry : entries_) {
        if (entry.status == DebtStatus::Closed)
            continue;
        const double required = required_repayment(entry.principal, entry.interest_rate, ply - entry.issued_ply);
        entry.outstanding = std::max(0.0, required - entry.repaid);
        if (entry.outstanding <= kEpsilon) {
            entry.outstanding = 0.0;
            if (is_open_status(entry.status))
                entry.status = DebtStatus::Closed;
            continue;
        }
        if (entry.status == DebtStatus::Open && ply >= entry.maturity_ply)
            entry.status = DebtStatus::Delinquent;
    }
    as_of_ply_ = ply;
}

} // namespace kadoka::bank
