#include "kadoka/engine.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/music_ai/music_ai.hpp"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace {

using kadoka::music_ai::MoveEvent;
using kadoka::music_ai::MusicChoice;
using kadoka::music_ai::MusicComponent;
using kadoka::music_ai::MusicMachine;
using kadoka::music_ai::MusicMachineOptions;
using kadoka::music_ai::MusicScore;
using kadoka::music_ai::MusicState;
using kadoka::music_ai::MusicWeights;
using kadoka::music_ai::NoteEvent;
using kadoka::music_ai::SonifierPreset;
using kadoka::shogi::Color;
using kadoka::shogi::Move;
using kadoka::shogi::PieceType;
using kadoka::shogi::Position;
using kadoka::shogi::Square;

void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// 手を比べる（移動元・移動先・打つ駒・成り）。
bool same_move(const Move& lhs, const Move& rhs) {
    const bool from_equal = lhs.from.has_value() == rhs.from.has_value() && (!lhs.from || *lhs.from == *rhs.from);
    return from_equal && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

// 先後反転（180度回転と色の反転）した手を作る。
Move mirror_move(const Move& move) {
    Move mirrored = move;
    if (move.from) {
        mirrored.from =
            Square{static_cast<std::uint8_t>(10 - move.from->file), static_cast<std::uint8_t>(10 - move.from->rank)};
    }
    mirrored.to = Square{static_cast<std::uint8_t>(10 - move.to.file), static_cast<std::uint8_t>(10 - move.to.rank)};
    return mirrored;
}

void test_make_move_event_fields() {
    const Position start = Position::startpos();
    const Move push{Square{7, 7}, Square{7, 6}, PieceType::None, false};
    const MoveEvent event = kadoka::music_ai::make_move_event(start, push, 1);
    require(event.mover == Color::Black, "mover must be black");
    require(event.piece == PieceType::Pawn, "piece must be pawn");
    require(!event.is_drop && event.from && *event.from == Square{7, 7}, "source must be 7g");
    require(!event.capture && !event.check && !event.promote, "quiet pawn push has no tags");
    require(event.ply == 1, "ply must be kept");

    const Move illegal_source{Square{5, 5}, Square{5, 4}, PieceType::None, false};
    bool threw = false;
    try {
        (void)kadoka::music_ai::make_move_event(start, illegal_source, 1);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "source without a piece of the mover must throw");
}

void test_sonify_is_deterministic_and_in_range() {
    const Position start = Position::startpos();
    const Move push{Square{7, 7}, Square{7, 6}, PieceType::None, false};
    const MoveEvent event = kadoka::music_ai::make_move_event(start, push, 1);
    const SonifierPreset preset{};
    const NoteEvent first = kadoka::music_ai::sonify(event, 5, preset);
    const NoteEvent second = kadoka::music_ai::sonify(event, 5, preset);
    require(first.pitch == second.pitch && first.duration == second.duration && first.velocity == second.velocity,
            "same event and preset must give the same note");
    require(first.onset == 5, "onset must be passed through");
    require(first.pitch >= 0 && first.pitch <= 127, "pitch must be a MIDI value");
    require(first.duration >= 1, "duration must be positive");
    require(first.velocity >= 1 && first.velocity <= 127, "velocity must be in range");
    require(first.channel == 0 && !first.tense, "black quiet move is channel 0 and not tense");
}

void test_sonify_mirror_invariance() {
    // 先手の 5g5f と、その先後反転（5c5d の後手）は同じ音になる。
    const Position black = Position::from_sfen("4k4/9/9/9/9/9/4P4/9/4K4 b - 1");
    const Position white = Position::from_sfen("4k4/9/4p4/9/9/9/9/9/4K4 w - 1");
    const Move push{Square{5, 7}, Square{5, 6}, PieceType::None, false};
    const Move mirrored = mirror_move(push);
    const SonifierPreset preset{};
    const NoteEvent left = kadoka::music_ai::sonify(kadoka::music_ai::make_move_event(black, push, 1), 0, preset);
    const NoteEvent right = kadoka::music_ai::sonify(kadoka::music_ai::make_move_event(white, mirrored, 1), 0, preset);
    require(left.pitch == right.pitch && left.duration == right.duration && left.velocity == right.velocity,
            "mirrored move must sound the same");
    require(right.channel == 1, "white move must be on channel 1");
}

void test_choice_mirror_invariance() {
    // 先後反転した局面では、同じ形の手が選ばれる（同点を避けるため重みは既定値のまま局面を選ぶ）。
    const Position black = Position::from_sfen("4k4/9/9/9/9/9/4P4/9/4K4 b - 1");
    const Position white = Position::from_sfen("4k4/9/4p4/9/9/9/9/9/4K4 w - 1");
    MusicMachine machine(MusicMachineOptions{});
    const MusicChoice left = machine.choose(black, MusicState(8));
    const MusicChoice right = machine.choose(white, MusicState(8));
    require(left.score.total == right.score.total, "mirrored positions must have the same best score");
    require(same_move(mirror_move(left.move), right.move), "mirrored position must choose the mirrored move");
}

void test_window_components_by_hand() {
    // 音高 60, 62, 67, 67（順次・跳躍・同音）
    std::vector<NoteEvent> window(4);
    const std::array<int, 4> pitches{60, 62, 67, 67};
    for (std::size_t i = 0; i < 4; ++i) {
        window[i].pitch = pitches[i];
        window[i].duration = 1;
        window[i].velocity = 64;
    }
    const MusicWeights weights{};
    const MusicScore score = kadoka::music_ai::score_window(window, false, weights);
    // 組は3つ。順次は 60->62 の1つ、跳躍は 62->67 は5半音なので跳躍ではない、同音は 67->67 の1つ。
    require(score.components[MusicComponent::Step] == 1.0 / 3.0, "one step out of three pairs");
    require(score.components[MusicComponent::Leap] == 0.0, "no leap in this window");
    require(score.components[MusicComponent::Repeat] == 1.0 / 3.0, "one repeat out of three pairs");
    require(score.components[MusicComponent::Motif] == 0.0, "motif flag off");

    // 跳躍（60->73 は13半音）を含む窓
    window[1].pitch = 73;
    const MusicScore leap = kadoka::music_ai::score_window(window, true, weights);
    require(leap.components[MusicComponent::Leap] > 0.0, "13 semitones is a leap");
    require(leap.components[MusicComponent::Motif] == 1.0, "motif flag on");
}

void test_incremental_state_matches_recount() {
    const std::size_t tail_size = 6;
    MusicState state(tail_size);
    std::vector<NoteEvent> all;
    const std::array<int, 12> pitches{60, 62, 64, 60, 62, 64, 60, 62, 64, 65, 65, 65};
    for (std::size_t i = 0; i < pitches.size(); ++i) {
        NoteEvent note;
        note.pitch = pitches[i];
        note.onset = static_cast<int>(i) * 2;
        note.duration = 2;
        note.velocity = 64;
        state.append(note);
        all.push_back(note);
    }

    // 全音列から作り直した動機の出現数と、直近の音列を比べる。
    std::map<std::array<int, 3>, std::size_t> recount;
    for (std::size_t i = 3; i < all.size(); ++i) {
        const std::array<int, 3> key{all[i - 2].pitch - all[i - 3].pitch, all[i - 1].pitch - all[i - 2].pitch,
                                     all[i].pitch - all[i - 1].pitch};
        ++recount[key];
    }
    require(recount == state.motif_counts(), "incremental motif counts must match a full recount");
    require(state.note_count() == all.size(), "note count must match");
    require(state.next_onset() == all.back().onset + all.back().duration, "next onset must follow the last note");
    require(state.tail().size() == tail_size, "tail must keep tail_size notes");
    for (std::size_t i = 0; i < tail_size; ++i) {
        require(state.tail()[i].pitch == all[all.size() - tail_size + i].pitch, "tail must be the last notes");
    }
}

void test_choice_is_argmax_and_deterministic() {
    const Position start = Position::startpos();
    MusicMachine machine(MusicMachineOptions{});
    MusicState state(8);
    const MusicChoice first = machine.choose(start, state);
    const MusicChoice second = machine.choose(start, state);
    require(same_move(first.move, second.move), "same input must choose the same move");
    require(first.candidates == kadoka::shogi::generate_legal_moves(start).size(), "candidate count must match");

    // 候補ごとに評価し、最大であることを確かめる。
    double best_total = first.score.total;
    for (const Move& move : kadoka::shogi::generate_legal_moves(start)) {
        const MoveEvent event = kadoka::music_ai::make_move_event(start, move, 1);
        const NoteEvent note = kadoka::music_ai::sonify(event, state.next_onset(), SonifierPreset{});
        const MusicScore score = kadoka::music_ai::evaluate_candidate(state, note, MusicWeights{});
        require(score.total <= best_total, "chosen move must have the maximum score");
    }
}

void test_zero_weights_pick_smallest_move_key() {
    // 重みを0にすると全候補が同点になり、手の鍵が最小の手を選ぶ。
    MusicMachineOptions options{};
    options.weights.values.fill(0.0);
    MusicMachine machine(options);
    const Position start = Position::startpos();
    const MusicChoice choice = machine.choose(start, MusicState(8));

    // 手の鍵（移動元の筋・段、移動先の筋・段）で最小の手を求める。
    std::optional<Move> expected{};
    for (const Move& move : kadoka::shogi::generate_legal_moves(start)) {
        if (!expected) {
            expected = move;
            continue;
        }
        const auto key = [](const Move& m) {
            return std::make_tuple(m.from ? m.from->file : 0, m.from ? m.from->rank : 0, m.to.file, m.to.rank);
        };
        if (key(move) < key(*expected)) {
            expected = move;
        }
    }
    require(expected.has_value() && same_move(choice.move, *expected), "tie must pick the smallest move key");
}

void test_empty_candidates_resign() {
    // 詰んだ局面（手番側に合法手が無い）は投了を返し、手を選ばない。
    const Position mate = Position::from_sfen("4k4/9/9/9/9/9/9/3grg3/4K4 b - 1");
    MusicMachine machine(MusicMachineOptions{});
    const kadoka::shogi::SearchLimits limits{};
    const auto result = machine.search(mate, limits);
    require(result.action == kadoka::shogi::EngineAction::Resign, "terminal position must resign");
    require(result.nodes == 0, "no candidates must be reported");
}

void test_time_limit_is_ignored() {
    // 1手先読みのため時間制限は結果に影響しない（取消点は無い）。
    MusicMachine machine(MusicMachineOptions{});
    const Position start = Position::startpos();
    kadoka::shogi::SearchLimits none{};
    kadoka::shogi::SearchLimits tight{};
    tight.time_limit = std::chrono::milliseconds(1);
    const auto left = machine.search(start, none);
    const auto right = machine.search(start, tight);
    require(same_move(left.best_move, right.best_move), "time limit must not change the move");
    require(left.action == kadoka::shogi::EngineAction::Move, "start position must move");
}

void test_history_search_matches_manual_state() {
    // 3手の履歴（合法手で進める）を作り、履歴つき search と手作業の音列が同じ手を選ぶことを確かめる。
    std::vector<Position> history{Position::startpos()};
    MusicMachine machine(MusicMachineOptions{});
    MusicState manual(8);
    for (int step = 0; step < 3; ++step) {
        const Position& current = history.back();
        const auto moves = kadoka::shogi::generate_legal_moves(current);
        const Move move = moves.front();
        const MoveEvent event = kadoka::music_ai::make_move_event(current, move, step + 1);
        manual.append(kadoka::music_ai::sonify(event, manual.next_onset(), SonifierPreset{}));
        history.push_back(current.after_move(move));
    }
    const Position& now = history.back();
    kadoka::shogi::SearchRequest request{now, kadoka::shogi::SearchLimits{}, kadoka::shogi::SearchHistoryView{history}};
    require(machine.history_aware(), "music machine must be history aware");
    const auto result = machine.search(request);
    const MusicChoice expected = machine.choose(now, manual);
    require(same_move(result.best_move, expected.move), "history search must match the manual state");
}

void test_history_errors() {
    MusicMachine machine(MusicMachineOptions{});
    std::vector<Position> empty{};
    bool threw = false;
    try {
        kadoka::shogi::SearchRequest request{Position::startpos(), kadoka::shogi::SearchLimits{},
                                             kadoka::shogi::SearchHistoryView{empty}};
        (void)machine.search(request);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "empty history must throw");

    // 合法手で結べない二局面は拒否する。
    std::vector<Position> broken{Position::startpos(), Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1")};
    threw = false;
    try {
        kadoka::shogi::SearchRequest request{broken.back(), kadoka::shogi::SearchLimits{},
                                             kadoka::shogi::SearchHistoryView{broken}};
        (void)machine.search(request);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "non-legal transition must throw");
}

void test_invalid_options_throw() {
    bool threw = false;
    try {
        MusicMachineOptions options{};
        options.tail_size = 3; // 動機を数えるには4音以上が必要。
        MusicMachine machine(options);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "tail size below the minimum must throw");

    threw = false;
    try {
        MusicMachineOptions options{};
        options.weights.values[0] = std::numeric_limits<double>::quiet_NaN();
        MusicMachine machine(options);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "non-finite weights must throw");
}

void test_name_is_pure() {
    MusicMachine machine(MusicMachineOptions{});
    require(machine.name() == "pure_music_score_selector_v1", "name must be the pure identifier");
}

int run_all() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests{
        {"make_move_event_fields", test_make_move_event_fields},
        {"sonify_is_deterministic_and_in_range", test_sonify_is_deterministic_and_in_range},
        {"sonify_mirror_invariance", test_sonify_mirror_invariance},
        {"choice_mirror_invariance", test_choice_mirror_invariance},
        {"window_components_by_hand", test_window_components_by_hand},
        {"incremental_state_matches_recount", test_incremental_state_matches_recount},
        {"choice_is_argmax_and_deterministic", test_choice_is_argmax_and_deterministic},
        {"zero_weights_pick_smallest_move_key", test_zero_weights_pick_smallest_move_key},
        {"empty_candidates_resign", test_empty_candidates_resign},
        {"time_limit_is_ignored", test_time_limit_is_ignored},
        {"history_search_matches_manual_state", test_history_search_matches_manual_state},
        {"history_errors", test_history_errors},
        {"invalid_options_throw", test_invalid_options_throw},
        {"name_is_pure", test_name_is_pure},
    };

    int failures = 0;
    for (const auto& [name, test] : tests) {
        try {
            test();
            std::cout << "PASS " << name << '\n';
        } catch (const std::exception& error) {
            ++failures;
            std::cout << "FAIL " << name << ": " << error.what() << '\n';
        }
    }
    std::cout << (tests.size() - static_cast<std::size_t>(failures)) << "/" << tests.size() << " passed\n";
    return failures == 0 ? 0 : 1;
}

} // namespace

int main() {
    return run_all();
}
