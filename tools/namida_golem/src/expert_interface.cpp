#include "kadoka/namida_golem/expert_interface.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <stdexcept>

namespace kadoka::namida_golem {
namespace {

constexpr const char* kReportHeader = "kadoka.regret_expert_report.v1";

// {
//   責務: [fmt: 浮動小数点を往復できる文字列にする],
//   引数: [v: 値]
//   戻り値: [%.17g の文字列]
// }
std::string fmt(double v) {
    char buffer[40];
    std::snprintf(buffer, sizeof(buffer), "%.17g", v);
    return buffer;
}

// {
//   責務: [split_tabs: 行をタブで分ける],
//   引数: [line: 1行]
//   戻り値: [欄の一覧（空欄も保つ）]
// }
std::vector<std::string> split_tabs(const std::string& line) {
    std::vector<std::string> fields;
    std::size_t start = 0;
    while (true) {
        const std::size_t tab = line.find('\t', start);
        fields.push_back(line.substr(start, tab == std::string::npos ? std::string::npos : tab - start));
        if (tab == std::string::npos) {
            break;
        }
        start = tab + 1;
    }
    return fields;
}

// {
//   責務: [parse_number: 文字列を有限の double にする],
//   引数: [text: 文字列] [out: 結果の出力先]
//   戻り値: [全体が数値で有限なら true]
// }
bool parse_number(const std::string& text, double& out) {
    char* end = nullptr;
    out = std::strtod(text.c_str(), &end);
    return !text.empty() && end == text.c_str() + text.size() && std::isfinite(out);
}

} // namespace

RegretExpert::RegretExpert(std::shared_ptr<const GenericCfrSolver> solver, double hard_threshold)
    : solver_(std::move(solver)), hard_threshold_(hard_threshold) {
    const ExplicitGame& game = solver_->game();
    for (std::size_t i = 0; i < game.infosets.size(); ++i) {
        index_[game.infosets[i].key] = i;
    }
}

std::string RegretExpert::expert_id() const {
    return "regret-counterfactual";
}

// {
//   責務: [RegretExpert::query: 情報集合キーの局面に対する Regret Expert 報告を返す],
//   引数: [state_ref: 情報集合キー]
//   戻り値: [報告。キーが無ければ nullopt]
// }
std::optional<RegretExpertReport> RegretExpert::query(const std::string& state_ref) const {
    const auto it = index_.find(state_ref);
    if (it == index_.end()) {
        return std::nullopt;
    }
    return make_regret_expert_report(*solver_, it->second, hard_threshold_);
}

// {
//   責務: [serialize_expert_report: 報告を直列化する],
//   引数: [report: 報告]
//   戻り値: [行形式の文字列],
//   エラー: [検査に失敗したら std::invalid_argument]
// }
std::string serialize_expert_report(const RegretExpertReport& report) {
    const std::string problem = validate_expert_report(report);
    if (!problem.empty()) {
        throw std::invalid_argument("報告の検査に失敗: " + problem);
    }
    std::ostringstream out;
    out << kReportHeader << '\n';
    out << "state_ref\t" << report.state_ref << '\n';
    out << "model_version\t" << report.model_version << '\n';
    out << "regret_confidence\t" << fmt(report.regret_confidence) << '\n';
    out << "hard_position\t" << (report.hard_position ? 1 : 0) << '\n';
    for (std::size_t i = 0; i < report.candidates.size(); ++i) {
        out << "candidate\t" << report.candidates[i] << '\t' << fmt(report.candidate_regret[i]) << '\t'
            << fmt(report.action_probability[i]) << '\n';
    }
    return out.str();
}

// {
//   責務: [parse_expert_report: 直列化された報告を読み戻して検査する],
//   引数: [text: 直列化した文字列] [error: 失敗理由の出力先]
//   戻り値: [報告。不正なら nullopt]
// }
std::optional<RegretExpertReport> parse_expert_report(const std::string& text, std::string* error) {
    auto fail = [&](const std::string& why) -> std::optional<RegretExpertReport> {
        if (error != nullptr) {
            *error = why;
        }
        return std::nullopt;
    };
    std::istringstream in(text);
    std::string line;
    if (!std::getline(in, line) || line != kReportHeader) {
        return fail("版の行が違います");
    }
    RegretExpertReport report;
    bool has_ref = false;
    bool has_version = false;
    bool has_conf = false;
    bool has_hard = false;
    while (std::getline(in, line)) {
        const auto f = split_tabs(line);
        if (f[0] == "state_ref" && f.size() == 2) {
            report.state_ref = f[1];
            has_ref = true;
        } else if (f[0] == "model_version" && f.size() == 2) {
            report.model_version = f[1];
            has_version = true;
        } else if (f[0] == "regret_confidence" && f.size() == 2) {
            has_conf = parse_number(f[1], report.regret_confidence);
            if (!has_conf) {
                return fail("信頼度が数値ではありません");
            }
        } else if (f[0] == "hard_position" && f.size() == 2 && (f[1] == "0" || f[1] == "1")) {
            report.hard_position = f[1] == "1";
            has_hard = true;
        } else if (f[0] == "candidate" && f.size() == 4) {
            double regret = 0.0;
            double probability = 0.0;
            if (!parse_number(f[2], regret) || !parse_number(f[3], probability)) {
                return fail("候補の数値が不正です");
            }
            report.candidates.push_back(f[1]);
            report.candidate_regret.push_back(regret);
            report.action_probability.push_back(probability);
        } else {
            return fail("未知または不正な行: " + line);
        }
    }
    if (!has_ref || !has_version || !has_conf || !has_hard) {
        return fail("必須の行が足りません");
    }
    const std::string problem = validate_expert_report(report);
    if (!problem.empty()) {
        return fail(problem);
    }
    return report;
}

} // namespace kadoka::namida_golem
