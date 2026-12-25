#include "kadoka/convergence/convergence_metrics.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <set>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_set>

namespace kadoka::convergence {

namespace {

/*
{
  "責務": {
    "validate_inputs": "AI記録と k の条件を検査し、違反があれば拒否する"
  },
  "処理": [
    "AIが2つ以上、kが1以上、局面が1つ以上であることを確かめる",
    "AIのIDが空でなく重複しないことを確かめる",
    "全AIの局面数が同じで、各候補手列が k 手以上、空の手と重複手を含まないことを確かめる"
  ],
  "引数": {
    "records": "AIごとの候補手記録",
    "top_k": "上位k手の重なりを見るk"
  },
  "エラー": {
    "invalid_argument": "条件に違反するとき"
  }
}
*/
void validate_inputs(std::span<const AiPolicyRecord> records, std::size_t top_k) {
    if (records.size() < 2)
        throw std::invalid_argument("convergence report needs at least two AIs");
    if (top_k == 0)
        throw std::invalid_argument("top_k must be at least 1");

    const std::size_t position_count = records.front().ranked_moves.size();
    if (position_count == 0)
        throw std::invalid_argument("convergence report needs at least one position");

    std::unordered_set<std::string> ids;
    for (const AiPolicyRecord& record : records) {
        if (record.ai_id.empty())
            throw std::invalid_argument("AI id must not be empty");
        if (!ids.insert(record.ai_id).second)
            throw std::invalid_argument("duplicate AI id: " + record.ai_id);
        if (record.ranked_moves.size() != position_count)
            throw std::invalid_argument("all AIs must have the same position count");

        for (const std::vector<std::string>& moves : record.ranked_moves) {
            if (moves.size() < top_k)
                throw std::invalid_argument("each candidate list must have at least top_k moves");
            std::unordered_set<std::string> seen;
            for (const std::string& move : moves) {
                if (move.empty())
                    throw std::invalid_argument("candidate move must not be empty");
                if (!seen.insert(move).second)
                    throw std::invalid_argument("candidate list must not repeat a move");
            }
        }
    }
}

/*
{
  "責務": {
    "measure_pair": "2つのAIの記録から、局面ごとの一致を集計して1ペアの指標を求める"
  },
  "処理": [
    "局面ごとに先頭手が一致するかを数える",
    "上位k手の集合の共通数を k で割り、局面ごとの値を求める",
    "一致数を局面数で割り、重なりの値を局面数で平均する"
  ],
  "引数": {
    "first": "先に現れたAIの記録",
    "second": "後に現れたAIの記録",
    "top_k": "上位k手の重なりを見るk"
  },
  "戻り値": "一致度を格納したPairwiseConvergence（AIのIDを除く）",
  "副作用": "なし"
}
*/
PairwiseConvergence measure_pair(const AiPolicyRecord& first, const AiPolicyRecord& second, std::size_t top_k) {
    const std::size_t position_count = first.ranked_moves.size();
    std::size_t agreed = 0;
    double overlap_sum = 0.0;

    for (std::size_t position = 0; position < position_count; ++position) {
        const std::vector<std::string>& first_moves = first.ranked_moves[position];
        const std::vector<std::string>& second_moves = second.ranked_moves[position];
        if (first_moves.front() == second_moves.front())
            ++agreed;

        // 先のAIの上位k手を集合にし、後のAIの上位k手との共通数を数える。
        const std::set<std::string> first_top(first_moves.begin(),
                                              first_moves.begin() + static_cast<std::ptrdiff_t>(top_k));
        std::size_t common = 0;
        for (std::size_t rank = 0; rank < top_k; ++rank) {
            if (first_top.count(second_moves[rank]) == 1)
                ++common;
        }
        overlap_sum += static_cast<double>(common) / static_cast<double>(top_k);
    }

    PairwiseConvergence pair;
    pair.move_agreement = static_cast<double>(agreed) / static_cast<double>(position_count);
    pair.top_k_overlap = overlap_sum / static_cast<double>(position_count);
    return pair;
}

/*
{
  "責務": {
    "append_json_string": "文字列をJSONの規則に従って引用符付きで出力へ追加する"
  },
  "処理": [
    "引用符と逆スラッシュを前置き付きで出力する",
    "制御文字を \\u00XX 形式で出力する"
  ],
  "引数": {
    "out": "追加先の出力",
    "text": "出力する文字列"
  },
  "副作用": "outへ文字列を追加する"
}
*/
void append_json_string(std::string& out, const std::string& text) {
    out += '"';
    for (const char c : text) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += c;
        } else if (static_cast<unsigned char>(c) < 0x20) {
            char buffer[8];
            std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned int>(static_cast<unsigned char>(c)));
            out += buffer;
        } else {
            out += c;
        }
    }
    out += '"';
}

} // namespace

ConvergenceReport compute_convergence_report(std::span<const AiPolicyRecord> records, const std::size_t top_k) {
    validate_inputs(records, top_k);

    ConvergenceReport report;
    report.top_k = top_k;
    report.position_count = records.front().ranked_moves.size();

    // 入力順に i<j の全ペアを並べる。
    for (std::size_t i = 0; i < records.size(); ++i) {
        for (std::size_t j = i + 1; j < records.size(); ++j) {
            PairwiseConvergence pair = measure_pair(records[i], records[j], top_k);
            pair.first_ai_id = records[i].ai_id;
            pair.second_ai_id = records[j].ai_id;
            report.pairs.push_back(std::move(pair));
        }
    }
    return report;
}

std::string format_convergence_report(const ConvergenceReport& report) {
    std::ostringstream fixed;
    fixed.setf(std::ios::fixed);
    fixed.precision(6);

    std::string out = "{\"top_k\":" + std::to_string(report.top_k) +
                      ",\"position_count\":" + std::to_string(report.position_count) + ",\"pairs\":[";
    for (std::size_t index = 0; index < report.pairs.size(); ++index) {
        const PairwiseConvergence& pair = report.pairs[index];
        if (index > 0)
            out += ',';
        out += "{\"first_ai_id\":";
        append_json_string(out, pair.first_ai_id);
        out += ",\"second_ai_id\":";
        append_json_string(out, pair.second_ai_id);
        fixed.str(std::string());
        fixed.clear();
        fixed << ",\"move_agreement\":" << pair.move_agreement << ",\"top_k_overlap\":" << pair.top_k_overlap << '}';
        out += fixed.str();
    }
    out += "]}";
    return out;
}

double pearson_correlation(std::span<const double> first, std::span<const double> second) {
    // 長さ・件数・有限性を先に確かめ、不正な値で計算を始めないようにする。
    if (first.size() != second.size())
        throw std::invalid_argument("pearson_correlation: 2つの列の長さが違います");
    if (first.size() < 2)
        throw std::invalid_argument("pearson_correlation: 相関には2つ以上の要素が必要です");
    for (std::size_t index = 0; index < first.size(); ++index) {
        if (!std::isfinite(first[index]) || !std::isfinite(second[index]))
            throw std::invalid_argument("pearson_correlation: 非有限値を含みます");
    }

    const auto count = static_cast<double>(first.size());
    double mean_first = 0.0;
    double mean_second = 0.0;
    for (std::size_t index = 0; index < first.size(); ++index) {
        mean_first += first[index];
        mean_second += second[index];
    }
    mean_first /= count;
    mean_second /= count;

    // 偏差の積和と、各列の平方和を同じ走査で求める。
    double covariance = 0.0;
    double variance_first = 0.0;
    double variance_second = 0.0;
    for (std::size_t index = 0; index < first.size(); ++index) {
        const double dx = first[index] - mean_first;
        const double dy = second[index] - mean_second;
        covariance += dx * dy;
        variance_first += dx * dx;
        variance_second += dy * dy;
    }
    // 仮の値（#68）: 分散が0の列は相関が定義できないため拒否する。
    if (variance_first <= 0.0 || variance_second <= 0.0)
        throw std::invalid_argument("pearson_correlation: 分散が0の列では相関を定義できません");

    const double correlation = covariance / std::sqrt(variance_first * variance_second);
    // 浮動小数点の誤差で [-1,1] をわずかに超えることがあるため収める。
    return std::clamp(correlation, -1.0, 1.0);
}

} // namespace kadoka::convergence
