#include "kadoka/diffu_search/tokens.hpp"

#include <stdexcept>

namespace kadoka::diffu_search {

using shogi::Color;
using shogi::Move;
using shogi::PieceType;
using shogi::Position;
using shogi::Square;

void validate_spec(const SequenceSpec& spec) {
    if (spec.horizon < 1 || spec.horizon > kMaxHorizon || spec.history < 0 || spec.history > kMaxHistory) {
        throw std::invalid_argument("diffu_search: horizon は1..16、history は0..8 です");
    }
}

std::vector<Slot> condition_slots(const SequenceSpec& spec) {
    std::vector<Slot> slots;
    for (int kind = 0; kind < static_cast<int>(kStateTokens); ++kind)
        slots.push_back({kind, 0});
    slots.push_back({kSlotRepetition, 0});
    for (int index = 0; index < spec.history; ++index) {
        for (int kind : {kSlotFrom, kSlotTo, kSlotPromote})
            slots.push_back({kind, kMaxHorizon + index});
    }
    return slots;
}

std::vector<Slot> sequence_slots(const SequenceSpec& spec) {
    validate_spec(spec);
    std::vector<Slot> slots = condition_slots(spec);
    for (int ply = 0; ply < spec.horizon; ++ply) {
        if (ply > 0 && spec.layout != Layout::action_only) {
            for (int kind = 0; kind < static_cast<int>(kStateTokens); ++kind)
                slots.push_back({kind, ply});
        }
        for (int kind : {kSlotFrom, kSlotTo, kSlotPromote})
            slots.push_back({kind, ply});
        if (spec.layout == Layout::state_action_value)
            slots.push_back({kSlotValue, ply});
    }
    return slots;
}

std::array<int, 2> slot_range(int kind) {
    if (kind < 81)
        return {kSquareBase, kSquareCount};
    if (kind < kSlotSide)
        return {kHandBase, kHandCount};
    if (kind == kSlotSide)
        return {kSideBase, 2};
    if (kind == kSlotFrom)
        return {kFromBase, kFromCount};
    if (kind == kSlotTo)
        return {kToBase, 81};
    if (kind == kSlotPromote)
        return {kPromoteBase, 2};
    if (kind == kSlotValue)
        return {kValueBase, 3};
    return {kRepetitionBase, 4};
}

std::vector<int> encode_state(const Position& position) {
    std::vector<int> tokens;
    tokens.reserve(kStateTokens);
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const auto& piece = position.at(Square{file, rank});
            const int code = piece.empty() ? 0 : static_cast<int>(piece.type) + (piece.color == Color::White ? 14 : 0);
            tokens.push_back(kSquareBase + code);
        }
    }
    for (const Color color : {Color::Black, Color::White}) {
        for (int type = 1; type <= 7; ++type) {
            tokens.push_back(kHandBase + position.hand_count(color, static_cast<PieceType>(type)));
        }
    }
    tokens.push_back(kSideBase + static_cast<int>(position.side_to_move()));
    return tokens;
}

std::optional<std::string> decode_state_sfen(const std::vector<int>& tokens) {
    if (tokens.size() != kStateTokens)
        return std::nullopt;
    for (std::size_t index = 0; index < tokens.size(); ++index) {
        const int kind = static_cast<int>(index);
        const auto range = slot_range(kind);
        if (tokens[index] < range[0] || tokens[index] >= range[0] + range[1])
            return std::nullopt;
    }
    static constexpr const char* kLetters[] = {"",  "P",  "L",  "N",  "S",  "G",  "B", "R",
                                               "K", "+P", "+L", "+N", "+S", "+B", "+R"};
    std::string sfen;
    for (int rank = 1; rank <= 9; ++rank) {
        int empty = 0;
        for (int file = 9; file >= 1; --file) {
            int code = tokens[static_cast<std::size_t>((file - 1) * 9 + rank - 1)] - kSquareBase;
            if (code == 0) {
                ++empty;
                continue;
            }
            if (empty > 0)
                sfen += std::to_string(empty);
            empty = 0;
            const bool white = code > 14;
            std::string letter = kLetters[white ? code - 14 : code];
            if (white)
                letter.back() = static_cast<char>(letter.back() - 'A' + 'a');
            sfen += letter;
        }
        if (empty > 0)
            sfen += std::to_string(empty);
        if (rank < 9)
            sfen += '/';
    }
    sfen += tokens[kSlotSide] == kSideBase ? " b " : " w ";
    std::string hands;
    for (int color = 0; color < 2; ++color) {
        for (int type = 7; type >= 1; --type) {
            const int count = tokens[static_cast<std::size_t>(81 + color * 7 + type - 1)] - kHandBase;
            if (count == 0)
                continue;
            if (count > 1)
                hands += std::to_string(count);
            const char letter = kLetters[type][0];
            hands += color == 0 ? letter : static_cast<char>(letter - 'A' + 'a');
        }
    }
    sfen += hands.empty() ? "-" : hands;
    return sfen + " 1";
}

std::array<int, 3> encode_action(const Move& move) {
    const auto square = [](Square s) { return (s.file - 1) * 9 + s.rank - 1; };
    const int from = move.is_drop() ? 80 + static_cast<int>(move.drop_piece) : square(*move.from);
    return {kFromBase + from, kToBase + square(move.to), kPromoteBase + (move.promote ? 1 : 0)};
}

std::optional<Move> decode_action(int from, int to, int promote) {
    const int f = from - kFromBase;
    const int t = to - kToBase;
    const int p = promote - kPromoteBase;
    if (f < 0 || f >= kFromCount || t < 0 || t >= 81 || p < 0 || p > 1)
        return std::nullopt;
    const auto square = [](int index) {
        return Square{static_cast<std::uint8_t>(index / 9 + 1), static_cast<std::uint8_t>(index % 9 + 1)};
    };
    Move move;
    move.to = square(t);
    move.promote = p == 1;
    if (f < 81) {
        move.from = square(f);
    } else {
        move.drop_piece = static_cast<PieceType>(f - 80);
    }
    return move;
}

} // namespace kadoka::diffu_search
