#include "kadoka/trap_nezumi/board_adapter.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/types.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <string>

namespace kadoka::trap {

namespace {

// 相手が詰ませる（強制的に負ける）とみなす評価の境界。詰みの評価は kMateScore 付近になる。
constexpr int kForcedLossBoundary = alpha_beta::kMateScore / 2;

// 局面の終局を、手番側の視点の評価値にする。終局でなければ空を返す。
std::optional<double> terminal_value(const shogi::Position& position) {
    const shogi::TerminalPositionResult result = shogi::adjudicate_terminal_position(position);
    if (result.status == shogi::TerminalPositionStatus::Ongoing) {
        return std::nullopt;
    }
    if (result.loser.has_value()) {
        // 手番側が負けの終局
        return *result.loser == position.side_to_move() ? -static_cast<double>(alpha_beta::kMateScore)
                                                        : static_cast<double>(alpha_beta::kMateScore);
    }
    if (result.winner.has_value()) {
        return *result.winner == position.side_to_move() ? static_cast<double>(alpha_beta::kMateScore)
                                                         : -static_cast<double>(alpha_beta::kMateScore);
    }
    return std::nullopt;
}

// 探索の深さを検査する。1 未満なら例外にする。
void validate_config(const BoardAdapterConfig& config) {
    if (config.search_depth < 1) {
        throw std::invalid_argument("search_depth は1以上である必要があります");
    }
}

// 棋譜の1手を局面に適用し、合法手として検証する。不正なら例外にする。
shogi::Move parse_legal(const shogi::Position& position, const std::string& text) {
    const std::optional<shogi::Move> move = shogi::move_from_usi(position, text);
    if (!move.has_value()) {
        throw std::invalid_argument("合法でない指し手です: " + text);
    }
    return *move;
}

} // namespace

std::string reply_key_of(const shogi::Position& before, const shogi::Move& move) {
    // 指し手の後の局面（王手の判定に使う）
    const shogi::Position after = before.after_move(move);
    std::string key;
    const auto append = [&key](const std::string& part) {
        if (!key.empty()) {
            key += '+';
        }
        key += part;
    };
    if (move.is_drop()) {
        append("drop");
    } else if (!before.at(move.to).empty()) {
        append("capture");
    }
    if (move.promote) {
        append("promote");
    }
    if (shogi::is_in_check(after, after.side_to_move())) {
        append("check");
    }
    if (key.empty()) {
        key = "quiet";
    }
    return key;
}

double value_after(const shogi::Position& position, const alpha_beta::Evaluator& evaluator) {
    const std::optional<double> terminal = terminal_value(position);
    if (terminal.has_value()) {
        return *terminal;
    }
    return static_cast<double>(evaluator.evaluate(position));
}

MoveCandidate build_move_candidate(const shogi::Position& position, const shogi::Move& move,
                                   const alpha_beta::Evaluator& evaluator, const BoardAdapterConfig& config) {
    validate_config(config);

    MoveCandidate candidate;
    candidate.move_id = shogi::move_to_usi(move);

    // 指した後の局面は相手の手番
    const shogi::Position child = position.after_move(move);
    const std::optional<double> terminal = terminal_value(child);
    if (terminal.has_value()) {
        // 相手に手が無い（詰み・手が無い）なら、その終局の評価を基準評価にする。応手は無い
        candidate.base_value_cp = -*terminal;
        candidate.forced_loss = candidate.base_value_cp <= -static_cast<double>(kForcedLossBoundary);
        return candidate;
    }

    // 相手側の最善手を αβ 探索で求め、符号を反転して自分側の基準評価にする
    const alpha_beta::AlphaBetaSearch search(evaluator);
    alpha_beta::SearchOptions options;
    options.max_depth = config.search_depth;
    const alpha_beta::SearchResult result = search.search(child, options);
    if (result.best_move.has_value()) {
        candidate.base_value_cp = -static_cast<double>(result.score);
        candidate.forced_loss = result.score >= kForcedLossBoundary;
    } else {
        // 探索が手を返さない時は、相手の視点の評価を符号反転する
        candidate.base_value_cp = -static_cast<double>(evaluator.evaluate(child));
        candidate.forced_loss = false;
    }

    // 相手の各応手について、その後の自分側の評価を求める
    for (const shogi::Move& reply : shogi::generate_legal_moves(child)) {
        ReplyCandidate entry;
        entry.reply_id = shogi::move_to_usi(reply);
        entry.reply_key = reply_key_of(child, reply);
        entry.value_cp = value_after(child.after_move(reply), evaluator);
        candidate.replies.push_back(entry);
    }
    return candidate;
}

DecisionInput build_decision_input(const shogi::Position& position, const alpha_beta::Evaluator& evaluator,
                                   const BoardAdapterConfig& config, const std::string& context,
                                   const std::optional<double>& think_ms) {
    validate_config(config);
    const std::vector<shogi::Move> legal = shogi::generate_legal_moves(position);
    if (legal.empty()) {
        throw std::invalid_argument("合法手が無い局面です");
    }

    DecisionInput input;
    input.context = context;
    input.think_ms = think_ms;
    input.moves.reserve(legal.size());
    for (const shogi::Move& move : legal) {
        input.moves.push_back(build_move_candidate(position, move, evaluator, config));
    }
    return input;
}

std::string phase_context(std::uint32_t ply) {
    // 区切りの手数は仮値（#307）
    if (ply <= 40) {
        return "opening";
    }
    if (ply <= 100) {
        return "middle";
    }
    return "endgame";
}

ObservationBatch extract_observations(const KifuRecord& record, const TrapNezumi& trap,
                                      const alpha_beta::Evaluator& evaluator, const BoardAdapterConfig& config,
                                      OpponentProfile& profile) {
    validate_config(config);
    shogi::Position position =
        record.start_sfen == "startpos" ? shogi::Position::startpos() : shogi::Position::from_sfen(record.start_sfen);
    ObservationBatch batch;
    const std::size_t count = record.moves.size();
    std::size_t index = 0;
    while (index < count) {
        const shogi::Move move = parse_legal(position, record.moves[index]);
        const bool trap_to_move = position.side_to_move() == record.trap_color;
        const std::string context = phase_context(position.ply());

        // トラップネズミの手と、直後の相手の応手が揃う時だけ観測にする
        if (!trap_to_move || index + 1 >= count) {
            ++batch.skipped_plies;
            position = position.after_move(move);
            ++index;
            continue;
        }

        const MoveCandidate candidate = build_move_candidate(position, move, evaluator, config);
        const shogi::Position after = position.after_move(move);
        if (candidate.replies.empty()) {
            // 相手に応手が無い（終局）なら観測は作らない
            ++batch.skipped_plies;
            position = after;
            ++index;
            continue;
        }

        const shogi::Move reply = parse_legal(after, record.moves[index + 1]);
        const std::string reply_id = shogi::move_to_usi(reply);
        std::size_t observed_index = candidate.replies.size();
        double worst_for_us = candidate.replies.front().value_cp;
        for (std::size_t slot = 0; slot < candidate.replies.size(); ++slot) {
            worst_for_us = std::min(worst_for_us, candidate.replies[slot].value_cp);
            if (candidate.replies[slot].reply_id == reply_id) {
                observed_index = slot;
            }
        }
        if (observed_index == candidate.replies.size()) {
            throw std::invalid_argument("観測した応手が候補に無い: " + reply_id);
        }

        // 予測は観測の前の相手プロファイルで求める（学習データの漏れを防ぐ）
        const std::string key = trap.context_key(context, std::nullopt);
        const std::vector<double> predicted = trap.predict(candidate, profile, key);

        Observation observation;
        observation.opponent_id = profile.opponent_id();
        observation.context = context;
        observation.think_ms = std::nullopt;
        observation.observed_key = reply_key_of(after, reply);
        // 最善応手は相手にとって自分側の評価が最も低い応手
        observation.gap_cp = std::max(0.0, candidate.replies[observed_index].value_cp - worst_for_us);
        observation.outcomes.reserve(candidate.replies.size());
        for (std::size_t slot = 0; slot < candidate.replies.size(); ++slot) {
            Observation::Outcome outcome;
            outcome.predicted = predicted[slot];
            outcome.observed = slot == observed_index;
            observation.outcomes.push_back(outcome);
        }

        if (observation.gap_cp >= trap.model().mistake_gap_cp) {
            ++batch.mistakes;
        }
        profile.observe(observation, trap.model());
        batch.observations.push_back(observation);

        // 相手の応手まで進める
        position = after.after_move(reply);
        index += 2;
    }
    return batch;
}

} // namespace kadoka::trap
