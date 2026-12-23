#include "kadoka/specialty/debt_ledger.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::specialty {
namespace {

// 比較に使う許容誤差（歩単位）
constexpr double kEpsilon = 1e-9;

/*
{
  "責務": "is_non_negative: 値が有限かつ0以上か確かめる",
  "処理": [
    "1: 有限かを確かめる",
    "2: 0以上かを確かめる"
  ],
  "引数": {
    "value": "確かめる値"
  },
  "戻り値": {
    "ok": "有限かつ0以上なら true"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
bool is_non_negative(const double value) {
    return std::isfinite(value) && value >= 0.0;
}

/*
{
  "責務": "is_unit_interval: 値が有限かつ [0,1] に入るか確かめる",
  "処理": [
    "1: 有限かを確かめる",
    "2: [0,1] に入るかを確かめる"
  ],
  "引数": {
    "value": "確かめる値"
  },
  "戻り値": {
    "ok": "範囲内なら true"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
bool is_unit_interval(const double value) {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

/*
{
  "責務": "captured_pawns: 取った駒の価値を歩単位で返す（持ち駒になるため成駒は基の駒種の価値）",
  "処理": [
    "1: 成駒は基の駒種に戻す",
    "2: 駒種ごとの価値（歩=1）を返す",
    "3: 玉と空は0を返す"
  ],
  "引数": {
    "piece": "取られた駒"
  },
  "戻り値": {
    "value": "歩単位の価値（非負）"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
double captured_pawns(const shogi::Piece& piece) {
    switch (piece.type) {
    case shogi::PieceType::Pawn:
    case shogi::PieceType::ProPawn:
        return 1.0;
    case shogi::PieceType::Lance:
    case shogi::PieceType::ProLance:
        return 3.0;
    case shogi::PieceType::Knight:
    case shogi::PieceType::ProKnight:
        return 4.0;
    case shogi::PieceType::Silver:
    case shogi::PieceType::ProSilver:
        return 5.0;
    case shogi::PieceType::Gold:
        return 6.0;
    case shogi::PieceType::Bishop:
    case shogi::PieceType::Horse:
        return 8.0;
    case shogi::PieceType::Rook:
    case shogi::PieceType::Dragon:
        return 10.0;
    case shogi::PieceType::None:
    case shogi::PieceType::King:
        return 0.0;
    }
    return 0.0;
}

/*
{
  "責務": "is_open: 借金が未返済（Open または Delinquent）か判定する",
  "処理": [
    "1: 状態が Open か Delinquent なら true を返す"
  ],
  "引数": {
    "status": "借金の状態"
  },
  "戻り値": {
    "open": "未返済なら true"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
bool is_open(const DebtStatus status) {
    return status == DebtStatus::Open || status == DebtStatus::Delinquent;
}

} // namespace

/*
{
  "責務": "interest_rate: 借金の種類ごとの1手あたりの単利を返す",
  "処理": [
    "1: 種類に対応する利率を返す"
  ],
  "引数": {
    "type": "借金の種類"
  },
  "戻り値": {
    "rate": "単利"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
double DebtBankConfig::interest_rate(const DebtType type) const {
    switch (type) {
    case DebtType::Material:
        return rate_material;
    case DebtType::Tempo:
        return rate_tempo;
    case DebtType::KingSafety:
        return rate_king_safety;
    }
    return 0.0;
}

/*
{
  "責務": "required_at: 指定の手数までに返すべき額を返す",
  "処理": [
    "1: 発生から指定の手数までの経過手数を求める（発生前は0）",
    "2: 元本×(1+利率×経過手数) を返す"
  ],
  "引数": {
    "ply": "判定する手数"
  },
  "戻り値": {
    "required": "必要返済額"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
double DebtEntry::required_at(const std::uint32_t ply) const {
    const std::uint32_t elapsed = ply > issued_ply ? ply - issued_ply : 0;
    return principal * (1.0 + interest_rate * static_cast<double>(elapsed));
}

/*
{
  "責務": "outstanding_at: 指定の手数時点の未返済残高を返す",
  "処理": [
    "1: required_at(ply) から返済済みの額を引く",
    "2: 負になる場合は0にする"
  ],
  "引数": {
    "ply": "判定する手数"
  },
  "戻り値": {
    "outstanding": "残高（0以上）"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
double DebtEntry::outstanding_at(const std::uint32_t ply) const {
    return std::max(0.0, required_at(ply) - repaid);
}

/*
{
  "責務": "detect_debts: 候補手の損失を借金の候補に分け、期待返済額を元本の比で按分する（DebtDetector）",
  "処理": [
    "1: 損失と返済計画の範囲を検査する",
    "2: 損失が正の種類だけを借金の候補にする",
    "3: 期待返済額を元本の比で按分し、同じ返済を二重計上しない",
    "4: 種類順に返す"
  ],
  "引数": {
    "proposal": "候補手の損失と返済計画",
    "ply": "発生する手数",
    "config": "銀行の設定"
  },
  "戻り値": {
    "requests": "借金の候補（id は 0・状態は Open）"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "損失が負・非有限、信頼度やリスクが [0,1] 外、期限が ply 以下なら invalid_argument"
  ]
}
*/
std::vector<DebtEntry> detect_debts(const DebtProposal& proposal, const std::uint32_t ply,
                                    const DebtBankConfig& config) {
    if (!is_non_negative(proposal.material_cost) || !is_non_negative(proposal.tempo_cost) ||
        !is_non_negative(proposal.king_safety_cost) || !is_non_negative(proposal.plan.expected_repayment))
        throw std::invalid_argument("debt costs and expected repayment must be finite and non-negative");
    if (!is_unit_interval(proposal.plan.confidence) || !is_unit_interval(proposal.default_risk))
        throw std::invalid_argument("confidence and default_risk must be in [0,1]");
    if (proposal.plan.expected_maturity_ply <= ply)
        throw std::invalid_argument("expected maturity must be after the issue ply");

    const double total = proposal.material_cost + proposal.tempo_cost + proposal.king_safety_cost;
    std::vector<DebtEntry> requests;
    if (total <= kEpsilon)
        return requests;

    const std::pair<DebtType, double> costs[] = {
        {DebtType::Material, proposal.material_cost},
        {DebtType::Tempo, proposal.tempo_cost},
        {DebtType::KingSafety, proposal.king_safety_cost},
    };
    for (const auto& [type, cost] : costs) {
        if (cost <= kEpsilon)
            continue;
        DebtEntry entry;
        entry.type = type;
        entry.principal = cost;
        entry.interest_rate = config.interest_rate(type);
        entry.issued_ply = ply;
        entry.maturity_ply = proposal.plan.expected_maturity_ply;
        entry.repayment_confidence = proposal.plan.confidence;
        entry.default_risk = proposal.default_risk;
        entry.plan = proposal.plan;
        // 同じ期待返済を元本の比で分け、借金ごとに二重計上しない
        entry.plan.expected_repayment = proposal.plan.expected_repayment * cost / total;
        entry.status = DebtStatus::Open;
        requests.push_back(entry);
    }
    return requests;
}

/*
{
  "責務": "evaluate_loan: 1件の借金の候補を、現在の露出と件数のもとで採算と承認を判定する",
  "処理": [
    "1: 満期の必要返済額と利息を求める",
    "2: 信用度（返済見込み×信頼度÷必要返済額）と採算を求める",
    "3: 件数・露出・信用度・債務不履行リスクの順に不承認の理由を調べる"
  ],
  "引数": {
    "request": "借金の候補",
    "config": "設定",
    "exposure": "現在の未返済の合計",
    "open_count": "現在の未返済件数"
  },
  "戻り値": {
    "decision": "判定結果"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
LoanDecision evaluate_loan(const DebtEntry& request, const DebtBankConfig& config, const double exposure,
                           const std::size_t open_count) {
    LoanDecision decision;
    decision.required_at_maturity = request.required_at(request.maturity_ply);
    decision.interest = decision.required_at_maturity - request.principal;
    const double expected = request.plan.expected_repayment;
    decision.credit_score = decision.required_at_maturity > kEpsilon
                                ? request.repayment_confidence * expected / decision.required_at_maturity
                                : 0.0;
    decision.loan_value =
        expected - request.principal - decision.interest - request.default_risk * config.default_penalty;

    if (open_count >= config.max_open_debts)
        decision.reject = LoanReject::OpenDebts;
    else if (exposure + decision.required_at_maturity > config.max_total_exposure + kEpsilon)
        decision.reject = LoanReject::Exposure;
    else if (decision.credit_score < config.min_credit)
        decision.reject = LoanReject::Credit;
    else if (request.default_risk > config.max_default_risk)
        decision.reject = LoanReject::DefaultRisk;
    decision.approved = decision.reject == LoanReject::None;
    return decision;
}

/*
{
  "責務": "on_game_start: 対局の開始時に帳簿を空にする",
  "引数": {
    "start": "対局の開始局面（内容は使わない）"
  },
  "戻り値": [
    "なし"
  ],
  "副作用": [
    "ply・entries・next_id を初期化する"
  ],
  "エラー": [
    "なし"
  ]
}
*/
void DebtLedgerState::on_game_start(const shogi::Position&) {
    ply = 0;
    entries.clear();
    next_id = 1;
}

/*
{
  "責務": "on_transition: 採用された着手を帳簿へ反映する",
  "処理": [
    "1: 移動先に駒があれば、取った駒の価値を Material 借金の返済として充当する",
    "2: ply を1つ進める",
    "3: 期限と状態を更新する"
  ],
  "引数": {
    "before": "指す前の局面（移動先の駒の判定に使う）",
    "move": "採用された指し手",
    "after": "指した後の局面（使わない）"
  },
  "戻り値": [
    "なし"
  ],
  "副作用": [
    "ply・entries（repaid・status）を書き換える"
  ],
  "エラー": [
    "移動先のマスが不正な場合は Position::at の例外に従う"
  ]
}
*/
void DebtLedgerState::on_transition(const shogi::Position& before, const shogi::Move move, const shogi::Position&) {
    const shogi::Piece& target = before.at(move.to);
    if (!target.empty()) {
        // 取った駒（持ち駒になる基の駒種の価値）で駒損の借金を返す
        const double recovered = captured_pawns(target);
        if (recovered > kEpsilon)
            apply_repayment(DebtType::Material, recovered);
    }
    ++ply;
    update_status();
}

/*
{
  "責務": "total_outstanding: 未返済（Open と Delinquent）の残高の合計を返す",
  "処理": [
    "1: 未返済の借金ごとに現在の手数時点の残高を合計する"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": {
    "total": "残高の合計"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
double DebtLedgerState::total_outstanding() const {
    double total = 0.0;
    for (const DebtEntry& entry : entries)
        if (is_open(entry.status))
            total += entry.outstanding_at(ply);
    return total;
}

/*
{
  "責務": "open_debt_count: 未返済の借金の数を返す",
  "処理": [
    "1: Open と Delinquent の件数を数える"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": {
    "count": "件数"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
std::size_t DebtLedgerState::open_debt_count() const {
    return static_cast<std::size_t>(
        std::count_if(entries.begin(), entries.end(), [](const DebtEntry& entry) { return is_open(entry.status); }));
}

/*
{
  "責務": "preview_loans: 借金の候補の採算と承認を、帳簿を変えずに判定する",
  "処理": [
    "1: 候補を順に、先行して承認された候補の露出と件数を加えて判定する",
    "2: 帳簿は変更しない"
  ],
  "引数": {
    "requests": "借金の候補（detect_debts の結果）"
  },
  "戻り値": {
    "decisions": "候補と同じ順の判定結果"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
std::vector<LoanDecision> DebtLedgerState::preview_loans(const std::vector<DebtEntry>& requests) const {
    std::vector<LoanDecision> decisions;
    decisions.reserve(requests.size());
    double exposure = total_outstanding();
    std::size_t open = open_debt_count();
    for (const DebtEntry& request : requests) {
        const LoanDecision decision = evaluate_loan(request, config, exposure, open);
        decisions.push_back(decision);
        if (decision.approved) {
            exposure += decision.required_at_maturity;
            ++open;
        }
    }
    return decisions;
}

/*
{
  "責務": "issue_loans: 採用された着手の借金の候補のうち承認されたものを帳簿へ発行する",
  "処理": [
    "1: 候補の発生手数が現在の手数と一致するか確かめる",
    "2: preview_loans と同じ規則で判定する",
    "3: 承認された候補へ id と Open 状態を付けて追加する"
  ],
  "引数": {
    "requests": "借金の候補（detect_debts の結果。発生手数は現在の手数であること）"
  },
  "戻り値": {
    "ids": "発行した借金の id の列（候補の順）"
  },
  "副作用": [
    "entries と next_id を書き換える"
  ],
  "エラー": [
    "発生手数が現在の手数と違う、または期限が現在の手数以下なら invalid_argument"
  ]
}
*/
std::vector<std::uint32_t> DebtLedgerState::issue_loans(const std::vector<DebtEntry>& requests) {
    for (const DebtEntry& request : requests)
        if (request.issued_ply != ply || request.maturity_ply <= ply)
            throw std::invalid_argument("loan request must be issued at the current ply with a later maturity");

    const std::vector<LoanDecision> decisions = preview_loans(requests);
    std::vector<std::uint32_t> ids;
    for (std::size_t i = 0; i < requests.size(); ++i) {
        if (!decisions[i].approved)
            continue;
        DebtEntry entry = requests[i];
        entry.id = next_id++;
        entry.repaid = 0.0;
        entry.status = DebtStatus::Open;
        entries.push_back(entry);
        ids.push_back(entry.id);
    }
    return ids;
}

/*
{
  "責務": "apply_repayment: 指定の種類の未返済借金へ返済額を発生の古い順に充当する",
  "処理": [
    "1: entries を発行順（古い順）に見る",
    "2: 未返済で残高のあるものへ残りの額の範囲で充当する",
    "3: 残高が0になったら Closed にする"
  ],
  "引数": {
    "type": "返済の対象となる種類",
    "amount": "返済額（歩）"
  },
  "戻り値": {
    "applied": "実際に充当した額"
  },
  "副作用": [
    "entries の repaid と status を書き換える"
  ],
  "エラー": [
    "amount が負・非有限なら invalid_argument"
  ]
}
*/
double DebtLedgerState::apply_repayment(const DebtType type, const double amount) {
    if (!is_non_negative(amount))
        throw std::invalid_argument("repayment amount must be finite and non-negative");

    double left = amount;
    double applied = 0.0;
    for (DebtEntry& entry : entries) {
        if (left <= kEpsilon)
            break;
        if (entry.type != type || !is_open(entry.status))
            continue;
        const double outstanding = entry.outstanding_at(ply);
        if (outstanding <= kEpsilon)
            continue;
        const double take = std::min(left, outstanding);
        entry.repaid += take;
        left -= take;
        applied += take;
        if (entry.outstanding_at(ply) <= kEpsilon)
            entry.status = DebtStatus::Closed;
    }
    return applied;
}

/*
{
  "責務": "update_status: 残高と期限から各借金の状態を更新する",
  "処理": [
    "1: 残高が0なら Closed にする",
    "2: 期限到来で Open は一部返済なら Delinquent、無返済なら Defaulted にする",
    "3: Delinquent は猶予手数を過ぎたら Defaulted にする"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [
    "なし"
  ],
  "副作用": [
    "entries の status を書き換える"
  ],
  "エラー": [
    "なし"
  ]
}
*/
void DebtLedgerState::update_status() {
    for (DebtEntry& entry : entries) {
        if (!is_open(entry.status))
            continue;
        if (entry.outstanding_at(ply) <= kEpsilon) {
            entry.status = DebtStatus::Closed;
            continue;
        }
        if (ply < entry.maturity_ply)
            continue;
        if (entry.status == DebtStatus::Open) {
            entry.status = entry.repaid > kEpsilon ? DebtStatus::Delinquent : DebtStatus::Defaulted;
        } else if (ply >= entry.maturity_ply + config.grace_plies) {
            entry.status = DebtStatus::Defaulted;
        }
    }
}

} // namespace kadoka::specialty
