#include "kadoka/specialty/termination_benchmark.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <memory>
#include <random>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace kadoka::specialty {
namespace {

/* {
  "責務": "ends_game: 手の後の局面が詰みまたは合法手なしかを判定する（千日手は含まない）",
  "引数": ["position: 着手前の局面", "move: 合法手"],
  "戻り値": "即終局なら true"
} */
bool ends_game(const shogi::Position& position, const shogi::Move& move) {
    return shogi::adjudicate_terminal_position(position.after_move(move)).status !=
           shogi::TerminalPositionStatus::Ongoing;
}

/* {
  "責務": "Tally: 片側の対局を足し合わせる",
  "フィールド": {"lengths": "手数", "metrics": "件数の集計先", "moves": "自分の着手数", "destructs": "自滅の手数"}
} */
struct Tally {
    std::vector<std::uint32_t> lengths{};
    TerminationMetrics metrics{};
    std::uint32_t moves{0};
    std::uint32_t destructs{0};

    /* {
      "責務": "add: 1局を自分の色の視点で集計する",
      "引数": ["game: 対局の記録", "color: 自分の色"],
      "副作用": "集計を更新する"
    } */
    void add(const TerminationGame& game, shogi::Color color) {
        const auto side = static_cast<std::size_t>(color);
        const bool rule = is_rule_terminal(game.reason);
        lengths.push_back(game.plies);
        ++metrics.games;
        metrics.censored += rule ? 0 : 1;
        metrics.within16 += rule && game.plies <= 16 ? 1 : 0;
        metrics.within32 += rule && game.plies <= 32 ? 1 : 0;
        metrics.win_rate += game.winner == color ? 1 : 0;
        metrics.loss_rate += game.winner && *game.winner != color ? 1 : 0;
        metrics.draw_rate += rule && !game.winner ? 1 : 0;
        metrics.missed_immediate_terminal += game.missed_terminal_moves[side];
        moves += game.moves_by_color[side];
        destructs += game.self_destruct_moves[side];
    }

    /* {"責務": "finish: 件数を割合にして指標を返す", "戻り値": "指標"} */
    TerminationMetrics finish() const {
        TerminationMetrics result = metrics;
        const double games = static_cast<double>(result.games);
        for (double* rate :
             {&result.within16, &result.within32, &result.win_rate, &result.loss_rate, &result.draw_rate})
            *rate /= games;
        result.length = summarize_game_lengths(lengths);
        result.self_destruction_rate = moves == 0 ? 0.0 : static_cast<double>(destructs) / moves;
        return result;
    }
};

/* {
  "責務": "preset_name: プリセットの表示名を返す",
  "引数": ["preset: プリセット"],
  "戻り値": "#405 の名前"
} */
const char* preset_name(TerminationPreset preset) {
    switch (preset) {
    case TerminationPreset::Sane:
        return "SANE";
    case TerminationPreset::Balanced:
        return "BALANCED";
    case TerminationPreset::EndIt:
        return "END_IT";
    case TerminationPreset::PureEndGame:
        return "PURE_END_GAME";
    }
    return "UNKNOWN";
}

/* {
  "責務": "dashboard_rows: Dashboard の項目名と JSON 値の組を作る（JSON と HTML の共通部分）",
  "引数": ["decision: 決定", "actual_remaining: 実際の残り手数"],
  "戻り値": "項目の順の組",
  "エラー": "selected が無い、範囲外なら std::invalid_argument"
} */
std::vector<std::pair<std::string, std::string>> dashboard_rows(const TerminationDecision& decision,
                                                                std::optional<std::uint32_t> actual_remaining) {
    if (!decision.selected || *decision.selected >= decision.candidates.size())
        throw std::invalid_argument("termination dashboard needs a selected candidate");
    const TerminationChoice& choice = decision.candidates[*decision.selected];
    const PresetWeights weights = preset_weights(decision.preset);
    /* {"責務": "number: 実数を JSON の数値にする"} */
    const auto number = [](double value) {
        std::ostringstream out;
        out << value;
        return out.str();
    };
    const TerminalDistribution& d = choice.search.distribution;
    std::vector<std::pair<std::string, std::string>> rows{
        {"preset", std::string("\"") + preset_name(decision.preset) + "\""},
        {"move", "\"" + shogi::move_to_usi(choice.move) + "\""},
        {"endability", number(choice.analysis.endability)},
        {"expected_remaining_plies", number(choice.analysis.expected_remaining_plies)},
        {"terminal_found", choice.analysis.terminal_found ? "true" : "false"},
        {"explored_depth", std::to_string(choice.search.explored_depth)},
    };
    for (const std::uint32_t horizon : kTerminationHorizons) {
        const std::optional<double> p = horizon_probability(choice.search, horizon);
        rows.emplace_back("p_terminal_within_" + std::to_string(horizon), p ? number(*p) : "null");
    }
    const std::array<std::pair<const char*, double>, 4> kinds{
        {{"win", d.win}, {"loss", d.loss}, {"draw", d.draw}, {"other", d.other}}};
    const auto top =
        std::max_element(kinds.begin(), kinds.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
    rows.emplace_back("predicted_terminal_type",
                      top->second > 0.0 ? "\"" + std::string(top->first) + "\"" : std::string("null"));
    for (const auto& kind : kinds)
        rows.emplace_back(std::string("p_") + kind.first + "_terminal", number(kind.second));
    rows.emplace_back("terminal_subtree_density", number(choice.analysis.terminal_density));
    rows.emplace_back("termination_progress", number(choice.progress));
    rows.emplace_back("outcome_weight", number(weights.outcome_weight));
    rows.emplace_back("termination_weight", number(weights.termination_weight));
    rows.emplace_back("self_destruction_warning", choice.search.loss_next_ply ? "true" : "false");
    rows.emplace_back("actual_remaining_plies", actual_remaining ? std::to_string(*actual_remaining) : "null");
    return rows;
}

} /* namespace */

/* {"責務": "make_buzzer_player: 対局者を作る（仕様は宣言を参照）"} */
TerminationPlayer make_buzzer_player(TerminationPreset preset, TerminationConfig config, TerminationSearchConfig search,
                                     OutcomeEvaluator evaluator) {
    return [=](std::span<const shogi::Position> history) {
        const TerminationDecision decision = decide_termination_move(history, preset, config, search, evaluator);
        if (!decision.selected)
            throw std::logic_error("buzzer player has no legal move");
        return decision.candidates[*decision.selected].move;
    };
}

/* {"責務": "make_random_player: ランダムの対局者を作る（仕様は宣言を参照）"} */
TerminationPlayer make_random_player(std::uint64_t seed) {
    auto engine = std::make_shared<std::mt19937_64>(seed);
    return [engine](std::span<const shogi::Position> history) {
        const std::vector<shogi::Move> moves = shogi::generate_legal_moves(history.back());
        if (moves.empty())
            throw std::logic_error("random player has no legal move");
        /* 分布クラスは実装依存なので、剰余で処理系によらず再現させる */
        return moves[static_cast<std::size_t>((*engine)() % moves.size())];
    };
}

/* {"責務": "play_termination_game: 1局を指す（仕様は宣言を参照）"} */
TerminationGame play_termination_game(const shogi::Position& start, const TerminationPlayer& black,
                                      const TerminationPlayer& white, std::uint32_t max_plies) {
    if (max_plies == 0 || !black || !white)
        throw std::invalid_argument("termination game needs players and max_plies >= 1");

    TerminationGame game;
    std::vector<shogi::Position> history{start};
    while (true) {
        const shogi::Position position = history.back();
        const shogi::TerminalPositionResult terminal = shogi::adjudicate_terminal_position(position);
        const shogi::RepetitionStatus repetition = shogi::adjudicate_repetition(history).status;
        game.reason = classify_terminal_reason(terminal.status, repetition);
        if (game.reason != TerminalReason::Ongoing) {
            game.winner = terminal.winner;
            if (repetition == shogi::RepetitionStatus::BlackLosesPerpetualCheck)
                game.winner = shogi::Color::White;
            if (repetition == shogi::RepetitionStatus::WhiteLosesPerpetualCheck)
                game.winner = shogi::Color::Black;
            break;
        }
        if (game.plies >= max_plies)
            break;

        const shogi::Color side = position.side_to_move();
        const auto index = static_cast<std::size_t>(side);
        const shogi::Move move = side == shogi::Color::Black ? black(history) : white(history);
        const std::string usi = shogi::move_to_usi(move);
        const std::vector<shogi::Move> legal = shogi::generate_legal_moves(position);
        if (std::none_of(legal.begin(), legal.end(),
                         [&](const shogi::Move& m) { return shogi::move_to_usi(m) == usi; }))
            throw std::invalid_argument("termination player returned an illegal move: " + usi);

        const shogi::Position next = position.after_move(move);
        if (!ends_game(position, move)) {
            const bool could_end =
                std::any_of(legal.begin(), legal.end(), [&](const shogi::Move& m) { return ends_game(position, m); });
            game.missed_terminal_moves[index] += could_end ? 1 : 0;
            const std::vector<shogi::Move> replies = shogi::generate_legal_moves(next);
            const bool mated = std::any_of(replies.begin(), replies.end(), [&](const shogi::Move& reply) {
                return shogi::adjudicate_terminal_position(next.after_move(reply)).status ==
                       shogi::TerminalPositionStatus::Checkmate;
            });
            game.self_destruct_moves[index] += mated ? 1 : 0;
        }
        ++game.moves_by_color[index];
        ++game.plies;
        game.usi_moves.push_back(usi);
        history.push_back(next);
    }
    if (is_rule_terminal(game.reason))
        game.remaining = make_remaining_plies_records(game.plies, game.reason);
    return game;
}

/* {"責務": "run_termination_benchmark: 対にした対局で比べる（仕様は宣言を参照）"} */
TerminationBenchmark run_termination_benchmark(std::span<const shogi::Position> openings,
                                               const TerminationPlayer& candidate, const TerminationPlayer& baseline,
                                               const TerminationPlayer& opponent, std::uint32_t max_plies) {
    if (openings.empty())
        throw std::invalid_argument("termination benchmark needs openings");
    Tally candidate_tally;
    Tally baseline_tally;
    for (const shogi::Position& start : openings) {
        for (const shogi::Color color : {shogi::Color::Black, shogi::Color::White}) {
            const bool black = color == shogi::Color::Black;
            candidate_tally.add(
                play_termination_game(start, black ? candidate : opponent, black ? opponent : candidate, max_plies),
                color);
            baseline_tally.add(
                play_termination_game(start, black ? baseline : opponent, black ? opponent : baseline, max_plies),
                color);
        }
    }
    TerminationBenchmark result;
    result.candidate = candidate_tally.finish();
    result.baseline = baseline_tally.finish();
    result.termination_gain = result.baseline.length.average - result.candidate.length.average;
    result.earlier = is_earlier_termination(candidate_tally.lengths, baseline_tally.lengths);
    return result;
}

/* {"責務": "termination_dashboard_json: 項目を JSON にする（仕様は宣言を参照）"} */
std::string termination_dashboard_json(const TerminationDecision& decision,
                                       std::optional<std::uint32_t> actual_remaining) {
    std::string out = "{";
    for (const auto& [key, value] : dashboard_rows(decision, actual_remaining)) {
        if (out.size() > 1)
            out += ",";
        out += "\"" + key + "\":" + value;
    }
    return out + "}";
}

/* {"責務": "termination_dashboard_html: 項目を HTML の表にする（仕様は宣言を参照）"} */
std::string termination_dashboard_html(const TerminationDecision& decision,
                                       std::optional<std::uint32_t> actual_remaining) {
    /* 値は固定の名前・数値・USI 表記だけなので HTML の特殊文字を含まない */
    std::string out = "<!doctype html>\n<html lang=\"ja\"><meta charset=\"utf-8\">"
                      "<title>Buzzer Terminal Dashboard</title>\n<h1>Buzzer Terminal Dashboard</h1>\n<table>\n";
    for (const auto& [key, value] : dashboard_rows(decision, actual_remaining))
        out += "<tr><th>" + key + "</th><td>" + value + "</td></tr>\n";
    return out + "</table></html>\n";
}

} /* namespace kadoka::specialty */
