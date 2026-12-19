#include "kadoka/population/analysis_records.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/population/capture_analysis.hpp"

#include <cstdio>
#include <stdexcept>

namespace kadoka::population {

/* {
  "責務": "lifecycle_events: 合法手1手による個体の出入りを列挙する",
  "処理": ["1: 行き先に相手の駒があれば Captured を作る", "2: 打ちなら Deployed を作る", "3: それ以外は作らない"],
  "引数": {"position": "着手前の局面（変更しない）", "move": "合法手"},
  "戻り値": "出入りの列（高々1件）",
  "副作用": "なし",
  "エラー": "着手が合法でなければ std::invalid_argument（analyze_move と同じ）"
} */
std::vector<PopulationEvent> lifecycle_events(const shogi::Position& position, const shogi::Move& move) {
    const CaptureAnalysis analysis = analyze_move(position, move);
    std::vector<PopulationEvent> events;
    if (analysis.is_capture) {
        events.push_back(PopulationEvent{position.ply(), PieceEventKind::Captured, *analysis.captured_type});
    } else if (move.is_drop()) {
        events.push_back(PopulationEvent{position.ply(), PieceEventKind::Deployed, move.drop_piece});
    }
    return events;
}

/* {
  "責務": "training_record_json_line: 学習記録を1行の JSON（JSON Lines）にする",
  "処理": ["1: 項目を固定順に並べる", "2: 数値と文字列を JSON の書式で出す"],
  "引数": {"record": "学習記録"},
  "戻り値": "1行の JSON 文字列（改行を含まない）",
  "副作用": "なし",
  "エラー": "なし"
} */
std::string training_record_json_line(const PopulationTrainingRecord& record) {
    std::string label;
    for (const char c : record.population_label) {
        if (c == '"' || c == '\\')
            label += '\\';
        label += c;
    }
    return "{\"ply\": " + std::to_string(record.ply) +
           ", \"own_population_before\": " + std::to_string(record.own_population_before) +
           ", \"candidate_population_delta\": " + std::to_string(record.candidate_population_delta) +
           ", \"capture_chain_prediction\": " + std::to_string(record.capture_chain_prediction) +
           ", \"retained_population_after_n\": " + std::to_string(record.retained_population_after_n) +
           ", \"objective_score\": " + std::to_string(record.objective_score) + ", \"population_label\": \"" + label +
           "\"}";
}

/* {
  "責務": "subject_turn_count: 手数 plies の対局で、対象の陣営が指した手数（手番数）を返す",
  "処理": ["1: 先手は奇数手目を指すので (plies + 1) / 2 を返す", "2: 後手は偶数手目を指すので plies / 2 を返す"],
  "引数": {"plies": "指した手数（0以上）", "subject_is_black": "対象が先手か"},
  "戻り値": "対象の手番数（平均の割る数に使う）",
  "副作用": "なし",
  "エラー": "なし"
} */
int subject_turn_count(int plies, bool subject_is_black) {
    return subject_is_black ? (plies + 1) / 2 : plies / 2;
}

/* {
  "責務": "compute_league_metrics: 対局群から指標を求める",
  "処理": ["1: 勝ち・引き分け・負けを数える", "2: 勝率と平均の差を求める", "3: 先行した対局の勝ち転換と先行しての敗北を数える"],
  "引数": {"games": "対局記録の列"},
  "戻り値": "指標（対局が無ければ数値は0で、勝ち転換は空）",
  "副作用": "なし",
  "エラー": "なし"
} */
LeagueMetrics compute_league_metrics(const std::vector<GameRecord>& games) {
    LeagueMetrics metrics;
    metrics.games = static_cast<int>(games.size());
    if (games.empty())
        return metrics;
    double advantage_sum = 0.0;
    int ahead_wins = 0;
    for (const auto& game : games) {
        if (game.outcome > 0)
            ++metrics.wins;
        else if (game.outcome == 0)
            ++metrics.draws;
        else
            ++metrics.losses;
        advantage_sum += game.average_advantage;
        if (game.ever_ahead) {
            ++metrics.ahead_games;
            if (game.outcome > 0)
                ++ahead_wins;
            if (game.outcome < 0)
                ++metrics.lost_while_ahead;
        }
    }
    const double n = static_cast<double>(games.size());
    metrics.win_rate = (metrics.wins + 0.5 * metrics.draws) / n;
    metrics.average_advantage = advantage_sum / n;
    if (metrics.ahead_games > 0)
        metrics.lead_conversion = static_cast<double>(ahead_wins) / metrics.ahead_games;
    return metrics;
}

/* {
  "責務": "matchup_matrix: 参加者の組（対象と相手）ごとに指標を求める",
  "処理": ["1: 対局を (参加者, 相手) の組で分ける", "2: 組ごとに compute_league_metrics を使う"],
  "引数": {"games": "対局記録の列"},
  "戻り値": "(参加者, 相手) から指標への対応",
  "副作用": "なし",
  "エラー": "なし"
} */
std::map<std::pair<std::string, std::string>, LeagueMetrics> matchup_matrix(const std::vector<GameRecord>& games) {
    std::map<std::pair<std::string, std::string>, std::vector<GameRecord>> groups;
    for (const auto& game : games)
        groups[{game.participant, game.opponent}].push_back(game);
    std::map<std::pair<std::string, std::string>, LeagueMetrics> result;
    for (const auto& [key, group] : groups)
        result[key] = compute_league_metrics(group);
    return result;
}

/* {
  "責務": "sacrifice_roi_by_piece: 失った駒の種類ごとに、個体数の変化の平均（捨て駒の利得）を求める",
  "処理": ["1: 種類ごとに（後 − 前）を集計する", "2: 件数で割って平均にする"],
  "引数": {"samples": "損失の記録の列"},
  "戻り値": "種類から平均の変化への対応（記録が無い種類は含まない）",
  "副作用": "なし",
  "エラー": "なし"
} */
std::map<shogi::PieceType, double> sacrifice_roi_by_piece(const std::vector<SacrificeSample>& samples) {
    std::map<shogi::PieceType, std::pair<double, int>> sums;
    for (const auto& sample : samples) {
        auto& [total, count] = sums[sample.lost_piece];
        total += sample.population_after - sample.population_before;
        ++count;
    }
    std::map<shogi::PieceType, double> result;
    for (const auto& [piece, sum] : sums)
        result[piece] = sum.first / sum.second;
    return result;
}

} // namespace kadoka::population
