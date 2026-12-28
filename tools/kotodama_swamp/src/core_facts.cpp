#include "kadoka/kotodama_swamp/core_facts.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <stdexcept>

namespace kadoka::shogi::kotodama {

namespace {

/*
{ "責務": "piece_value: 交換の比較に使う固定の駒価値(整数)", "引数": { "type": "駒種" }, "戻り値": "駒価値。玉は100" }
*/
int piece_value(PieceType type) {
    switch (type) {
    case PieceType::Pawn:
        return 1;
    case PieceType::Lance:
    case PieceType::Knight:
        return 3;
    case PieceType::Silver:
        return 5;
    case PieceType::Gold:
    case PieceType::ProPawn:
    case PieceType::ProLance:
    case PieceType::ProKnight:
    case PieceType::ProSilver:
        return 6;
    case PieceType::Bishop:
        return 8;
    case PieceType::Rook:
        return 10;
    case PieceType::Horse:
        return 10;
    case PieceType::Dragon:
        return 12;
    case PieceType::King:
        return 100;
    case PieceType::None:
        return 0;
    }
    return 0;
}

/*
{ "責務": "square_text: 升を '7f' 形式にする", "引数": { "square": "升" }, "戻り値": "筋と段の文字列" }
*/
std::string square_text(Square square) {
    return std::to_string(square.file) + std::string(1, static_cast<char>('a' + square.rank - 1));
}

} // namespace

const std::vector<std::string>& core_predicate_names() {
    static const std::vector<std::string> names = {
        "legal_move",         "piece_moved",       "is_drop",       "is_capture",
        "captured_piece",     "is_promotion",      "king_move",     "gives_check",
        "mate_in_one",        "opp_reply_count",   "dest_attacked", "dest_defended",
        "recapture_possible", "captured_ge_mover", "repeats_draw",  "perpetual_check_loss",
        "repetition_win",     "in_check_now",      "dest_square"};
    return names;
}

const std::vector<std::string>& reply_predicate_names() {
    static const std::vector<std::string> names = {"opp_reply", "reply_gives_check", "reply_captures",
                                                   "reply_recaptures"};
    return names;
}

bool uses_reply_predicates(const RuleBundle& bundle) {
    const std::vector<std::string>& names = reply_predicate_names();
    const auto refers = [&](const Literal& literal) {
        return std::find(names.begin(), names.end(), literal.predicate) != names.end();
    };
    return std::any_of(bundle.rules.begin(), bundle.rules.end(), [&](const Rule& rule) {
        return rule.state == RuleState::Active &&
               (std::any_of(rule.body.begin(), rule.body.end(), refers) ||
                std::any_of(rule.exceptions.begin(), rule.exceptions.end(), [&](const std::vector<Literal>& exception) {
                    return std::any_of(exception.begin(), exception.end(), refers);
                }));
    });
}

const char* piece_name(PieceType type) {
    switch (type) {
    case PieceType::Pawn:
        return "pawn";
    case PieceType::Lance:
        return "lance";
    case PieceType::Knight:
        return "knight";
    case PieceType::Silver:
        return "silver";
    case PieceType::Gold:
        return "gold";
    case PieceType::Bishop:
        return "bishop";
    case PieceType::Rook:
        return "rook";
    case PieceType::King:
        return "king";
    case PieceType::ProPawn:
        return "pro_pawn";
    case PieceType::ProLance:
        return "pro_lance";
    case PieceType::ProKnight:
        return "pro_knight";
    case PieceType::ProSilver:
        return "pro_silver";
    case PieceType::Horse:
        return "horse";
    case PieceType::Dragon:
        return "dragon";
    case PieceType::None:
        return "none";
    }
    return "none";
}

ExtractionResult extract_core_facts(const Position& position, std::span<const Position> history,
                                    const ExtractionLimits& limits, const std::atomic<bool>* cancel) {
    if (history.empty() || !detail::same_position(history.back(), position)) {
        throw std::invalid_argument("history must end at the extracted position");
    }
    ExtractionResult result;
    for (const std::string& name : core_predicate_names()) {
        result.base.closed_predicates.insert(name);
    }
    if (limits.reply_facts) {
        for (const std::string& name : reply_predicate_names()) {
            result.base.closed_predicates.insert(name);
        }
    }
    result.moves = generate_legal_moves(position);
    const Color mover = position.side_to_move();
    const Color opponent = opposite(mover);
    const auto started = std::chrono::steady_clock::now();
    const bool in_check = is_in_check(position, mover);
    for (const Move& move : result.moves) {
        result.usi.push_back(move_to_usi(move));
    }
    result.examined.assign(result.moves.size(), false);
    for (std::size_t index = 0; index < result.moves.size(); ++index) {
        const std::string& key = result.usi[index];
        fact_add(result.base, Atom{"legal_move", {key}}, "core:generate_legal_moves", Truth::Exact);
        if (!result.stop.empty()) {
            result.base.unexamined_keys.insert(key);
            continue;
        }
        if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
            result.stop = "cancel";
        } else if (limits.node_limit && result.nodes >= *limits.node_limit) {
            result.stop = "node_limit";
        } else if (limits.time_limit && std::chrono::steady_clock::now() - started >= *limits.time_limit) {
            result.stop = "time_limit";
        }
        if (!result.stop.empty()) {
            result.base.unexamined_keys.insert(key);
            continue;
        }
        result.examined[index] = true;
        const Move& move = result.moves[index];
        const auto add = [&](const char* predicate, std::vector<std::string> args, const char* source) {
            args.insert(args.begin(), key);
            fact_add(result.base, Atom{predicate, std::move(args)}, source, Truth::Exact);
        };
        const Piece moved = move.is_drop() ? Piece{move.drop_piece, mover} : position.at(*move.from);
        add("piece_moved", {piece_name(moved.type)}, "core:position");
        add("dest_square", {square_text(move.to)}, "core:position");
        if (in_check) {
            add("in_check_now", {}, "core:is_in_check");
        }
        if (move.is_drop()) {
            add("is_drop", {}, "core:position");
        }
        if (moved.type == PieceType::King) {
            add("king_move", {}, "core:position");
        }
        if (move.promote) {
            add("is_promotion", {}, "core:position");
        }
        const Piece target = position.at(move.to);
        if (!target.empty()) {
            add("is_capture", {}, "core:position");
            add("captured_piece", {piece_name(target.type)}, "core:position");
            if (piece_value(target.type) >= piece_value(moved.type)) {
                add("captured_ge_mover", {}, "core:piece_value_table");
            }
        }
        const Position after = position.after_move(move);
        if (is_in_check(after, opponent)) {
            add("gives_check", {}, "core:is_in_check");
        }
        if (is_square_attacked(after, move.to, opponent)) {
            add("dest_attacked", {}, "core:is_square_attacked");
        }
        if (is_square_attacked(after, move.to, mover)) {
            add("dest_defended", {}, "core:is_square_attacked");
        }
        const std::vector<Move> replies = generate_legal_moves(after);
        add("opp_reply_count", {std::to_string(replies.size())}, "core:generate_legal_moves");
        for (const Move& reply : replies) {
            if (reply.to == move.to) {
                add("recapture_possible", {}, "core:generate_legal_moves");
                break;
            }
        }
        if (limits.reply_facts) {
            for (const Move& reply : replies) {
                const std::string answer = move_to_usi(reply);
                add("opp_reply", {answer}, "core:generate_legal_moves");
                if (is_in_check(after.after_move(reply), mover)) {
                    add("reply_gives_check", {answer}, "core:is_in_check");
                }
                if (!after.at(reply.to).empty()) {
                    add("reply_captures", {answer}, "core:position");
                }
                if (reply.to == move.to) {
                    add("reply_recaptures", {answer}, "core:generate_legal_moves");
                }
            }
        }
        const TerminalPositionResult terminal = adjudicate_terminal_position(after);
        if (terminal.winner && *terminal.winner == mover) {
            add("mate_in_one", {}, "core:adjudicate_terminal_position");
        }
        std::vector<Position> extended(history.begin(), history.end());
        extended.push_back(after);
        const RepetitionResult repetition = adjudicate_repetition(extended);
        if (repetition.status == RepetitionStatus::Draw) {
            add("repeats_draw", {}, "core:adjudicate_repetition");
        } else if (repetition.status != RepetitionStatus::None) {
            const bool mover_loses =
                (repetition.status == RepetitionStatus::BlackLosesPerpetualCheck && mover == Color::Black) ||
                (repetition.status == RepetitionStatus::WhiteLosesPerpetualCheck && mover == Color::White);
            add(mover_loses ? "perpetual_check_loss" : "repetition_win", {}, "core:adjudicate_repetition");
        }
        result.nodes += 1 + replies.size();
    }
    return result;
}

} // namespace kadoka::shogi::kotodama
