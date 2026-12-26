#include "kadoka/datagen/league_quality_report.hpp"

#include <cmath>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace kadoka::datagen {
namespace {

/* {
  "責務": "ratio: 件数と分母から率を計算し、分母が0なら0を返す",
  "引数": "count: 件数 / denominator: 分母",
  "戻り値": "count / denominator。分母が0なら0.0",
  "処理": "分母の有無を確かめてから割り算をする"
} */
double ratio(std::size_t count, std::size_t denominator) {
    if (denominator == 0)
        return 0.0;
    return static_cast<double>(count) / static_cast<double>(denominator);
}

} // namespace

/* {
  "責務": "summarize_league_quality: 生成局の集合から品質レポート（停止理由・結果・安全・開始由来・重複）を作る",
  "引数": "records: 生成局の記録の列（順序は問わない）",
  "戻り値": "LeagueQualityReport。空の入力では全件数と率が0",
  "処理": "各記録を validate_game_record で検査してから、停止理由・結果・手ごとの安全状態・開始由来を数える。job_key の既出を重複として数える。計測済みの局の CPU 時間と手数を合計する",
  "補足": "不正な記録は std::invalid_argument を送出し、集計しない。率は分母が0なら0を返す（#500）"
} */
LeagueQualityReport summarize_league_quality(const std::vector<GameRecord>& records) {
    for (const auto& record : records)
        validate_game_record(record);

    LeagueQualityReport report;
    std::set<std::string> seen_jobs;
    for (const auto& record : records) {
        ++report.game_count;
        if (!seen_jobs.insert(record.job_key).second)
            ++report.duplicate_job_count;

        switch (record.termination) {
        case Termination::normal_end:
            ++report.normal_end_count;
            break;
        case Termination::budget_cutoff:
            ++report.budget_cutoff_count;
            break;
        case Termination::abnormal:
            ++report.abnormal_count;
            break;
        }
        switch (record.result) {
        case GameResult::draw:
            ++report.draw_count;
            break;
        case GameResult::unobserved:
            ++report.unobserved_count;
            break;
        case GameResult::black_win:
        case GameResult::white_win:
            break;
        }
        switch (record.start_kind) {
        case StartKind::initial_position:
            ++report.initial_start_count;
            break;
        case StartKind::opening_prefix:
            ++report.opening_start_count;
            break;
        case StartKind::archive_branch:
            ++report.archive_start_count;
            break;
        }

        for (const auto& move : record.moves) {
            ++report.move_count;
            if (move.chosen_risk == RiskStatus::dangerous || move.chosen_risk == RiskStatus::proven_loss)
                ++report.unsafe_move_count;
            if (move.chosen_risk == RiskStatus::unchecked)
                ++report.unchecked_move_count;
        }

        // 未計測の局は速度の分母にも分子にも入れない（#500）
        if (record.cpu_seconds) {
            ++report.cpu_measured_game_count;
            report.cpu_measured_move_count += record.moves.size();
            report.total_cpu_seconds += *record.cpu_seconds;
        }
    }

    report.normal_end_rate = ratio(report.normal_end_count, report.game_count);
    report.duplicate_rate = ratio(report.duplicate_job_count, report.game_count);
    report.unsafe_move_rate = ratio(report.unsafe_move_count, report.move_count);
    report.cpu_seconds_per_move = report.cpu_measured_move_count == 0
                                      ? 0.0
                                      : report.total_cpu_seconds / static_cast<double>(report.cpu_measured_move_count);
    return report;
}

/* {
  "責務": "cell_entropy_bits: 局面cellの出現列からShannonエントロピー（bit）を計算し、多様性の指標にする",
  "引数": "cells: 各局面が属する cell のキーの列（空文字も1つの cell として数える）",
  "戻り値": "エントロピー（0以上、log2の単位）。空の列や単一cellのみなら0",
  "処理": "キーごとの件数を数え、p = 件数 / 総数 として -Σ p log2 p を計算する",
  "補足": "cell の定義（進行度・駒差などの離散化）は呼び出し側の責務。rare cell の増分は同一 snapshot の比較で行う（#500）"
} */
double cell_entropy_bits(const std::vector<std::string>& cells) {
    if (cells.empty())
        return 0.0;
    std::map<std::string, std::size_t> counts;
    for (const auto& cell : cells)
        ++counts[cell];

    const double total = static_cast<double>(cells.size());
    double entropy = 0.0;
    for (const auto& entry : counts) {
        const double p = static_cast<double>(entry.second) / total;
        entropy -= p * std::log2(p);
    }
    // 単一cellのとき -1 * log2(1) = -0 になるため、符号を正規化する
    return entropy == 0.0 ? 0.0 : entropy;
}

} // namespace kadoka::datagen
