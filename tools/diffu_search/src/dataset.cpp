#include "kadoka/diffu_search/dataset.hpp"

#include "kadoka/engine.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <istream>
#include <ostream>
#include <sstream>
#include <stdexcept>

namespace kadoka::diffu_search {

using shogi::Move;
using shogi::Position;

void write_record(std::ostream& output, const GameRecord& record) {
    for (const std::string* field : {&record.id, &record.teacher, &record.sfen}) {
        if (field->empty() || field->find_first_of("\t\r\n") != std::string::npos) {
            throw std::invalid_argument("diffu_search: 棋譜の欄が空か、区切り文字を含みます");
        }
    }
    output << record.id << '\t' << static_cast<int>(record.source) << '\t' << static_cast<int>(record.line) << '\t'
           << record.teacher << '\t' << record.budget << '\t' << record.result << '\t' << record.sfen << '\t';
    for (std::size_t index = 0; index < record.moves.size(); ++index) {
        output << (index ? " " : "") << record.moves[index];
    }
    output << '\n';
}

std::vector<GameRecord> read_records(std::istream& input) {
    std::vector<GameRecord> records;
    std::string line;
    while (std::getline(input, line)) {
        if (line.empty())
            continue;
        std::vector<std::string> fields;
        std::size_t begin = 0;
        for (std::size_t tab = line.find('\t'); tab != std::string::npos; tab = line.find('\t', begin)) {
            fields.push_back(line.substr(begin, tab - begin));
            begin = tab + 1;
        }
        fields.push_back(line.substr(begin));
        if (fields.size() != 8)
            throw std::invalid_argument("diffu_search: 棋譜の欄数が不正です");
        const int source = std::stoi(fields[1]);
        const int kind = std::stoi(fields[2]);
        const int result = std::stoi(fields[5]);
        if (source < 0 || source > 4 || kind < 0 || kind > 1 || result < -1 || result > 1) {
            throw std::invalid_argument("diffu_search: 棋譜の値が範囲外です");
        }
        GameRecord record;
        record.id = fields[0];
        record.source = static_cast<SourceKind>(source);
        record.line = static_cast<LineKind>(kind);
        record.teacher = fields[3];
        record.budget = std::stoull(fields[4]);
        record.result = result;
        record.sfen = fields[6];
        std::istringstream moves(fields[7]);
        for (std::string move; moves >> move;)
            record.moves.push_back(move);
        records.push_back(std::move(record));
    }
    return records;
}

Split split_of(const std::string& game_id) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (const char c : game_id) {
        hash ^= static_cast<unsigned char>(c);
        hash *= 1099511628211ULL;
    }
    const auto bucket = (hash >> 17) % 10;
    return bucket < 8 ? Split::train : bucket == 8 ? Split::validation : Split::holdout;
}

bool is_terminal(std::span<const Position> history) {
    return shogi::adjudicate_terminal_position(history.back()).status != shogi::TerminalPositionStatus::Ongoing ||
           shogi::adjudicate_repetition(history).status != shogi::RepetitionStatus::None;
}

ReplayResult replay_future(const SequenceSpec& spec, std::span<const Position> history,
                           const std::vector<int>& future) {
    const std::vector<Slot> slots = sequence_slots(spec);
    const std::size_t offset = condition_slots(spec).size();
    if (history.empty() || future.size() != slots.size() - offset) {
        throw std::invalid_argument("diffu_search: 再生の入力が不正です");
    }
    std::vector<Position> line(history.begin(), history.end());
    ReplayResult result;
    std::size_t cursor = 0;
    for (int ply = 0; ply < spec.horizon; ++ply) {
        if (ply > 0 && spec.layout != Layout::action_only) {
            const std::vector<int> expected = encode_state(line.back());
            for (std::size_t i = 0; i < kStateTokens; ++i) {
                result.state_mismatches += future[cursor + i] != expected[i] ? 1U : 0U;
            }
            result.state_tokens_checked += kStateTokens;
            cursor += kStateTokens;
        }
        if (is_terminal(line)) {
            result.terminal = true;
            return result;
        }
        const auto move = decode_action(future[cursor], future[cursor + 1], future[cursor + 2]);
        cursor += kActionTokens + (spec.layout == Layout::state_action_value ? 1U : 0U);
        const auto legal = shogi::generate_legal_moves(line.back());
        const bool ok = move && std::any_of(legal.begin(), legal.end(), [&](const Move& candidate) {
                            return encode_action(candidate) == encode_action(*move);
                        });
        if (!ok) {
            result.first_illegal = ply;
            return result;
        }
        line.push_back(line.back().after_move(*move));
        ++result.legal_prefix;
    }
    result.terminal = is_terminal(line);
    return result;
}

std::vector<int> build_condition(const SequenceSpec& spec, std::span<const Position> history) {
    validate_spec(spec);
    if (history.empty())
        throw std::invalid_argument("diffu_search: 履歴が空です");
    std::vector<int> tokens = encode_state(history.back());
    const auto repeats = std::count_if(history.begin(), history.end(), [&](const Position& position) {
        return shogi::detail::same_position(position, history.back());
    });
    tokens.push_back(kRepetitionBase + static_cast<int>(std::min<std::ptrdiff_t>(repeats, 4)) - 1);
    for (int back = 0; back < spec.history; ++back) {
        std::array<int, 3> action{kPad, kPad, kPad};
        const auto index = static_cast<std::ptrdiff_t>(history.size()) - 2 - back;
        if (index >= 0) {
            const Position& before = history[static_cast<std::size_t>(index)];
            const Position& after = history[static_cast<std::size_t>(index) + 1];
            for (const Move& move : shogi::generate_legal_moves(before)) {
                if (shogi::detail::same_position(before.after_move(move), after)) {
                    action = encode_action(move);
                    break;
                }
            }
        }
        tokens.insert(tokens.end(), action.begin(), action.end());
    }
    return tokens;
}

std::vector<Example> make_examples(const SequenceSpec& spec, const GameRecord& record) {
    std::vector<Position> line{Position::from_sfen(record.sfen)};
    std::vector<Move> moves;
    for (const std::string& text : record.moves) {
        const auto move = shogi::move_from_usi(line.back(), text);
        if (!move)
            throw std::invalid_argument("diffu_search: 合法でない手です: " + text);
        moves.push_back(*move);
        line.push_back(line.back().after_move(*move));
    }
    const std::size_t future_size = sequence_slots(spec).size() - condition_slots(spec).size();
    std::vector<Example> examples;
    for (std::size_t start = 0; start < moves.size(); ++start) {
        Example example;
        example.record_id = record.id;
        example.condition = build_condition(spec, std::span<const Position>(line.data(), start + 1));
        for (std::size_t ply = start; ply < start + static_cast<std::size_t>(spec.horizon); ++ply) {
            if (ply >= moves.size())
                break;
            if (ply > start && spec.layout != Layout::action_only) {
                const auto state = encode_state(line[ply]);
                example.future.insert(example.future.end(), state.begin(), state.end());
            }
            const auto action = encode_action(moves[ply]);
            example.future.insert(example.future.end(), action.begin(), action.end());
            if (spec.layout == Layout::state_action_value) {
                const int sign = line[ply].side_to_move() == shogi::Color::Black ? 1 : -1;
                example.future.push_back(kValueBase + 1 + sign * record.result);
            }
        }
        example.future.resize(future_size, kEnd);
        examples.push_back(std::move(example));
    }
    return examples;
}

} // namespace kadoka::diffu_search
