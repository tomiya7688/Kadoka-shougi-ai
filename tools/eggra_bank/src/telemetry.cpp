#include "kadoka/eggra_bank/telemetry.hpp"

#include <cmath>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace kadoka::eggra_bank {

std::string_view to_string(BankEventKind kind) {
    switch (kind) {
    case BankEventKind::LoanIssued:
        return "LOAN_ISSUED";
    case BankEventKind::LoanRejected:
        return "LOAN_REJECTED";
    case BankEventKind::Payment:
        return "PAYMENT";
    case BankEventKind::FullyRepaid:
        return "FULLY_REPAID";
    case BankEventKind::Delinquent:
        return "DELINQUENT";
    case BankEventKind::Default:
        return "DEFAULT";
    }
    throw std::invalid_argument("未知の BankEventKind です");
}

std::string event_to_json_line(const BankEvent& event) {
    // JSON は NaN と無限大を表せないため拒否する
    for (const double value :
         {event.amount, event.outstanding, event.total_outstanding, event.expected_repayment, event.confidence}) {
        if (!std::isfinite(value)) {
            throw std::invalid_argument("telemetry の数値は有限である必要があります");
        }
    }
    std::ostringstream line;
    line << std::setprecision(10) << "{\"schema\":\"" << kTelemetrySchema << "\",\"event\":\"" << to_string(event.kind)
         << "\",\"ply\":" << event.ply << ",\"debt_id\":" << event.debt_id << ",\"type\":\"" << to_string(event.type)
         << "\",\"amount\":" << event.amount << ",\"outstanding\":" << event.outstanding
         << ",\"total_outstanding\":" << event.total_outstanding
         << ",\"expected_repayment\":" << event.expected_repayment
         << ",\"expected_maturity\":" << event.expected_maturity << ",\"confidence\":" << event.confidence << "}";
    return line.str();
}

void append_event_line(const std::string& path, const BankEvent& event) {
    const std::string line = event_to_json_line(event);
    std::ofstream out(path, std::ios::app);
    out << line << '\n';
    out.flush();
    if (!out) {
        throw std::runtime_error("telemetry を書けません: " + path);
    }
}

} // namespace kadoka::eggra_bank
