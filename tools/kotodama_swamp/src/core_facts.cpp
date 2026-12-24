#include "kadoka/kotodama_swamp/core_facts.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/kotodama_swamp/types.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <cstdint>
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

/*
{
  "責務": "core_type_env: Core 事実と既定規則の型宣言・型領域を作る",
  "処理": "領域 move は渡された合法手のUSI、piece は駒種名、square は 1a..9i、count は 0..593(合法手数の理論上限)とする。Core 述語の全引数と既定規則の導出述語(hangs_piece / supports / opposes)に型を宣言する",
  "引数": { "move_keys": "この局面の合法手のUSI文字列(空も可)" },
  "戻り値": "検証済みの型環境",
  "エラー": "型宣言の整合が崩れれば std::invalid_argument"
}
*/
TypeEnv core_type_env(const std::vector<std::string>& move_keys) {
    // 合法手数の理論上限。局面に依らない既知の値を領域の上限に使う。
    constexpr int kMaxLegalMoves = 593;
    std::vector<TypeDomain> domains;
    TypeDomain moves{"move", {}};
    moves.constants.insert(move_keys.begin(), move_keys.end());
    domains.push_back(std::move(moves));

    TypeDomain pieces{"piece", {}};
    for (PieceType type : {PieceType::Pawn, PieceType::Lance, PieceType::Knight, PieceType::Silver, PieceType::Gold,
                           PieceType::Bishop, PieceType::Rook, PieceType::King, PieceType::ProPawn, PieceType::ProLance,
                           PieceType::ProKnight, PieceType::ProSilver, PieceType::Horse, PieceType::Dragon}) {
        pieces.constants.insert(piece_name(type));
    }
    domains.push_back(std::move(pieces));

    TypeDomain squares{"square", {}};
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            squares.constants.insert(square_text(Square{file, rank}));
        }
    }
    domains.push_back(std::move(squares));

    TypeDomain counts{"count", {}};
    for (int n = 0; n <= kMaxLegalMoves; ++n) {
        counts.constants.insert(std::to_string(n));
    }
    domains.push_back(std::move(counts));

    // 全 Core 述語は第1引数に手(move)を取り、その後ろに駒・升・個数を続ける。
    const std::vector<PredicateSignature> signatures = {
        {"legal_move", {"move"}},
        {"piece_moved", {"move", "piece"}},
        {"is_drop", {"move"}},
        {"is_capture", {"move"}},
        {"captured_piece", {"move", "piece"}},
        {"is_promotion", {"move"}},
        {"king_move", {"move"}},
        {"gives_check", {"move"}},
        {"mate_in_one", {"move"}},
        {"opp_reply_count", {"move", "count"}},
        {"dest_attacked", {"move"}},
        {"dest_defended", {"move"}},
        {"recapture_possible", {"move"}},
        {"captured_ge_mover", {"move"}},
        {"repeats_draw", {"move"}},
        {"perpetual_check_loss", {"move"}},
        {"repetition_win", {"move"}},
        {"in_check_now", {"move"}},
        {"dest_square", {"move", "square"}},
        // 既定規則の導出述語。
        {"hangs_piece", {"move"}},
        {"supports", {"move"}},
        {"opposes", {"move"}},
    };
    return make_type_env(signatures, domains);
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
    result.moves = generate_legal_moves(position);
    const Color mover = position.side_to_move();
    const Color opponent = opposite(mover);
    const auto started = std::chrono::steady_clock::now();
    const bool in_check = is_in_check(position, mover);
    for (const Move& move : result.moves) {
        result.usi.push_back(move_to_usi(move));
    }
    // 手の列挙の後で型環境を作り、抽出する全事実を型宣言に照合する。
    const TypeEnv types = core_type_env(result.usi);
    result.examined.assign(result.moves.size(), false);
    for (std::size_t index = 0; index < result.moves.size(); ++index) {
        const std::string& key = result.usi[index];
        const Atom legal{"legal_move", {key}};
        check_atom_types(legal, types);
        fact_add(result.base, legal, "core:generate_legal_moves", Truth::Exact);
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
            const Atom atom{predicate, std::move(args)};
            check_atom_types(atom, types);
            fact_add(result.base, atom, source, Truth::Exact);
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
