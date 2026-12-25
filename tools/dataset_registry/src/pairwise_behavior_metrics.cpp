#include "kadoka/dataset/pairwise_behavior_metrics.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::dataset {
namespace {

/*
{
  "責務": {
    "json_quoted": "文字列をJSONの文字列リテラルへエスケープして両端を二重引用符で囲む"
  },
  "引数": {
    "text": "エスケープする文字列"
  },
  "戻り値": "二重引用符で囲んだJSON文字列",
  "処理": [
    "二重引用符・反斜線・制御文字をJSONの規則で置き換える",
    "その他の文字（UTF-8の多バイト文字を含む）はそのまま残す"
  ]
}
*/
std::string json_quoted(std::string_view text) {
    std::string out = "\"";
    for (const char c : text) {
        const auto u = static_cast<unsigned char>(c);
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        case '\b':
            out += "\\b";
            break;
        case '\f':
            out += "\\f";
            break;
        default:
            if (u < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof buf, "\\u%04x", static_cast<unsigned int>(u));
                out += buf;
            } else {
                out += c;
            }
            break;
        }
    }
    out += '"';
    return out;
}

/*
{
  "責務": {
    "format_fixed6": "有限な実数を小数点以下6桁の文字列へ変換する。-0は0として表す"
  },
  "引数": {
    "value": "変換する値"
  },
  "戻り値": "小数点以下6桁の文字列",
  "処理": [
    "printf の %.6f で丸める",
    "結果が -0.000000 の時は 0.000000 にそろえる"
  ],
  "エラー": {
    "invalid_argument": "valueが有限でないとき"
  }
}
*/
std::string format_fixed6(double value) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument("pairwise behavior metrics: 非有限の数値は直列化できません");
    }
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.6f", value);
    std::string text(buf);
    if (text == "-0.000000") {
        return "0.000000";
    }
    return text;
}

/*
{
  "責務": {
    "pearson_correlation": "同じ長さの2系列のPearson相関を計算する。定義できない時は空を返す"
  },
  "引数": {
    "xs": "1つ目の系列（局面順）",
    "ys": "2つ目の系列（xsと同じ局面順）"
  },
  "戻り値": "相関係数（-1以上1以下）。局面数が2未満、または片方が全局面で同一なら空",
  "処理": [
    "局面数が2未満なら空を返す",
    "片方の系列の値が全て最初の値と等しい時は分散が0なので空を返す（浮動小数の誤差を避けるため厳密比較）",
    "平均からの偏差で共分散と分散を求め、積の平方根で割る",
    "丸め誤差で1をわずかに超えた値は -1 から 1 の範囲に収める"
  ],
  "エラー": {
    "invalid_argument": "計算が溢れて非有限になったとき"
  }
}
*/
std::optional<double> pearson_correlation(std::span<const double> xs, std::span<const double> ys) {
    const std::size_t n = xs.size();
    if (n < 2) {
        return std::nullopt;
    }
    const bool x_constant = std::all_of(xs.begin(), xs.end(), [&](double v) { return v == xs[0]; });
    const bool y_constant = std::all_of(ys.begin(), ys.end(), [&](double v) { return v == ys[0]; });
    if (x_constant || y_constant) {
        return std::nullopt;
    }

    double mean_x = 0.0;
    double mean_y = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        mean_x += xs[i];
        mean_y += ys[i];
    }
    mean_x /= static_cast<double>(n);
    mean_y /= static_cast<double>(n);

    double sxy = 0.0;
    double sxx = 0.0;
    double syy = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        const double dx = xs[i] - mean_x;
        const double dy = ys[i] - mean_y;
        sxy += dx * dy;
        sxx += dx * dx;
        syy += dy * dy;
    }
    const double denominator = std::sqrt(sxx * syy);
    const double r = sxy / denominator;
    if (!std::isfinite(r)) {
        throw std::invalid_argument("pairwise behavior metrics: 評価値の範囲が大きく相関の計算が溢れました");
    }
    return std::clamp(r, -1.0, 1.0);
}

/*
{
  "責務": {
    "validate_and_sort_positions": "1参加者の局面を検査し、局面IDの昇順に並べた複製を返す"
  },
  "引数": {
    "behavior": "検査する1参加者分の挙動",
    "top_k": "全局面で必要な上位手の個数"
  },
  "戻り値": "局面IDの昇順に並んだ局面の複製",
  "処理": [
    "参加者IDが空、または局面が0件なら拒否する",
    "局面IDの空・重複、指し手の空、評価値の非有限、上位手の個数の不一致・空要素・重複を拒否する"
  ],
  "エラー": {
    "invalid_argument": "上記の検査に違反するとき"
  }
}
*/
std::vector<BehaviorPosition> validate_and_sort_positions(const ParticipantBehavior& behavior, std::size_t top_k) {
    if (behavior.participant.value.empty()) {
        throw std::invalid_argument("pairwise behavior metrics: 参加者IDは空にできません");
    }
    if (behavior.positions.empty()) {
        throw std::invalid_argument("pairwise behavior metrics: 局面が0件の参加者があります");
    }

    std::vector<BehaviorPosition> positions = behavior.positions;
    std::sort(positions.begin(), positions.end(),
              [](const BehaviorPosition& a, const BehaviorPosition& b) { return a.position_id < b.position_id; });

    for (std::size_t i = 0; i < positions.size(); ++i) {
        const BehaviorPosition& position = positions[i];
        if (position.position_id.empty()) {
            throw std::invalid_argument("pairwise behavior metrics: 局面IDは空にできません");
        }
        if (i > 0 && positions[i - 1].position_id == position.position_id) {
            throw std::invalid_argument("pairwise behavior metrics: 同じ参加者内で局面IDが重複しています");
        }
        if (position.chosen_move.empty()) {
            throw std::invalid_argument("pairwise behavior metrics: 指し手は空にできません");
        }
        if (!std::isfinite(position.evaluation)) {
            throw std::invalid_argument("pairwise behavior metrics: 評価値は有限な値でなければなりません");
        }
        if (position.top_k_moves.size() != top_k) {
            throw std::invalid_argument("pairwise behavior metrics: 上位手の個数が全局面で一致しません");
        }
        std::set<std::string_view> unique_moves;
        for (const std::string& move : position.top_k_moves) {
            if (move.empty()) {
                throw std::invalid_argument("pairwise behavior metrics: 上位手は空にできません");
            }
            if (!unique_moves.insert(move).second) {
                throw std::invalid_argument("pairwise behavior metrics: 上位手に重複があります");
            }
        }
    }
    return positions;
}

} // namespace

PairwiseBehaviorReport compute_pairwise_behavior_report(std::span<const ParticipantBehavior> participants) {
    if (participants.size() < 2) {
        throw std::invalid_argument("pairwise behavior metrics: 比較には参加者が2名以上必要です");
    }

    // 参加者ID順に並べ、ID の重複を隣接比較で拒否する。
    std::vector<const ParticipantBehavior*> sorted;
    sorted.reserve(participants.size());
    for (const ParticipantBehavior& behavior : participants) {
        sorted.push_back(&behavior);
    }
    std::sort(sorted.begin(), sorted.end(), [](const ParticipantBehavior* a, const ParticipantBehavior* b) {
        return a->participant.value < b->participant.value;
    });
    for (std::size_t i = 1; i < sorted.size(); ++i) {
        if (sorted[i - 1]->participant.value == sorted[i]->participant.value) {
            throw std::invalid_argument("pairwise behavior metrics: 参加者IDが重複しています");
        }
    }

    // 上位手の個数は最初の局面から決め、全局面でこの個数を要求する。
    const std::size_t top_k =
        sorted.front()->positions.empty() ? 0 : sorted.front()->positions.front().top_k_moves.size();
    if (top_k == 0) {
        throw std::invalid_argument("pairwise behavior metrics: 上位手の個数kは1以上が必要です");
    }

    std::vector<std::vector<BehaviorPosition>> rows;
    rows.reserve(sorted.size());
    for (const ParticipantBehavior* behavior : sorted) {
        rows.push_back(validate_and_sort_positions(*behavior, top_k));
    }

    // 全参加者の局面IDの集合が一致することを、基準の参加者と照合して確かめる。
    const std::vector<BehaviorPosition>& reference = rows.front();
    for (const std::vector<BehaviorPosition>& row : rows) {
        if (row.size() != reference.size()) {
            throw std::invalid_argument("pairwise behavior metrics: 参加者ごとに局面数が一致しません");
        }
        for (std::size_t p = 0; p < row.size(); ++p) {
            if (row[p].position_id != reference[p].position_id) {
                throw std::invalid_argument("pairwise behavior metrics: 参加者ごとに局面IDの集合が一致しません");
            }
        }
    }

    PairwiseBehaviorReport report;
    report.top_k = top_k;
    report.position_count = reference.size();

    const std::size_t position_count = reference.size();
    for (std::size_t i = 0; i < rows.size(); ++i) {
        for (std::size_t j = i + 1; j < rows.size(); ++j) {
            const std::vector<BehaviorPosition>& a = rows[i];
            const std::vector<BehaviorPosition>& b = rows[j];

            std::size_t same_move_count = 0;
            std::uint64_t overlap_total = 0;
            std::vector<double> evals_a;
            std::vector<double> evals_b;
            evals_a.reserve(position_count);
            evals_b.reserve(position_count);

            for (std::size_t p = 0; p < position_count; ++p) {
                if (a[p].chosen_move == b[p].chosen_move) {
                    ++same_move_count;
                }
                for (const std::string& move : a[p].top_k_moves) {
                    if (std::find(b[p].top_k_moves.begin(), b[p].top_k_moves.end(), move) != b[p].top_k_moves.end()) {
                        ++overlap_total;
                    }
                }
                evals_a.push_back(a[p].evaluation);
                evals_b.push_back(b[p].evaluation);
            }

            PairwiseBehaviorMetrics pair;
            pair.first_participant_id = sorted[i]->participant.value;
            pair.second_participant_id = sorted[j]->participant.value;
            pair.move_agreement = static_cast<double>(same_move_count) / static_cast<double>(position_count);
            pair.top_k_overlap =
                static_cast<double>(overlap_total) / (static_cast<double>(top_k) * static_cast<double>(position_count));
            pair.eval_correlation = pearson_correlation(evals_a, evals_b);
            report.pairs.push_back(std::move(pair));
        }
    }
    return report;
}

std::string serialize_pairwise_behavior_report(const PairwiseBehaviorReport& report) {
    std::string out = "{\"schema\":";
    out += json_quoted(kPairwiseBehaviorSchemaName);
    out += ",\"version\":" + std::to_string(kPairwiseBehaviorSchemaVersion);
    out += ",\"top_k\":" + std::to_string(report.top_k);
    out += ",\"position_count\":" + std::to_string(report.position_count);
    out += ",\"pairs\":[";
    for (std::size_t i = 0; i < report.pairs.size(); ++i) {
        const PairwiseBehaviorMetrics& pair = report.pairs[i];
        if (i > 0) {
            out += ',';
        }
        out += "{\"first\":" + json_quoted(pair.first_participant_id);
        out += ",\"second\":" + json_quoted(pair.second_participant_id);
        out += ",\"move_agreement\":" + format_fixed6(pair.move_agreement);
        out += ",\"top_k_overlap\":" + format_fixed6(pair.top_k_overlap);
        out += ",\"eval_correlation\":";
        out += pair.eval_correlation ? format_fixed6(*pair.eval_correlation) : std::string("null");
        out += '}';
    }
    out += "]}";
    return out;
}

} // namespace kadoka::dataset
