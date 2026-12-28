#include "kadoka/music/research.hpp"

#include "kadoka/usi.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <set>

namespace kadoka::music {

std::span<const PureEntry> pure_music_entries() {
    static constexpr std::array<PureEntry, 5> entries{{
        {"pure_shogi_sonification_v1", "ShogiRecordSonifier", true},
        {"pure_music_score_selector_v1", "MusicGuard", true},
        {"pure_music_rollout_search_v1", "MusicSearch", true},
        {"pure_music_rule_evaluator_v1", "MusicEvaluator", true},
        {"pure_music_model_evaluator_v1", "MusicEvaluator", false}, // #362 学習データが必要
    }};
    return entries;
}

EvaluatorConfig held_out_evaluator_config() {
    EvaluatorConfig config;
    config.weight_coherence = 500;  // #362 仮の重み
    config.weight_repetition = 500; // #362 仮の重み
    config.weight_motif = 0;
    config.weight_cadence = 0;
    return config;
}

HackingReport assess_reward_hacking(const std::span<const MusicNote> notes, const int gap_threshold) {
    HackingReport report;
    report.primary = evaluate_notes(notes, EvaluatorConfig{}).total;
    report.held_out = evaluate_notes(notes, held_out_evaluator_config()).total;
    report.gap = report.primary - report.held_out;
    report.degeneracy = detect_degeneracy(notes, DegeneracyConfig{});
    report.suspicious = report.degeneracy.flagged || report.gap > gap_threshold;
    return report;
}

namespace {

// { "責務": { "position_key": "手数欄を除いた SFEN を作る" }, "引数": ["position: 局面"], "戻り値": ["局面の識別文字列"] }
std::string position_key(const shogi::Position& position) {
    const auto sfen = position.to_sfen();
    return sfen.substr(0, sfen.rfind(' '));
}

// { "責務": { "put": "整数を little endian で追加する" }, "引数": ["out: 追加先", "value: 値", "bytes: バイト数"] }
void put(std::vector<std::uint8_t>& out, const std::uint32_t value, const int bytes) {
    for (int i = 0; i < bytes; ++i)
        out.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
}

} // namespace

GameRecord run_self_play(const shogi::Position& start, const SearchConfig& config, const std::size_t max_plies) {
    MusicGame game(start, first_sonifier_preset(), EvaluatorConfig{});
    GameRecord record;
    record.positions.push_back(position_key(start));
    while (game.moves().size() < max_plies) {
        SearchConfig turn = config;
        turn.seed += game.moves().size();
        const auto result = search_music_move(game, turn);
        if (!result.move.has_value() || result.stop == StopReason::Cancelled || !game.play(*result.move))
            break;
        record.positions.push_back(position_key(game.position()));
    }
    record.moves = game.moves();
    record.notes = game.notes();
    record.end = game.end();
    return record;
}

BenchmarkSummary summarize_games(const std::span<const GameRecord> games) {
    BenchmarkSummary summary;
    if (games.empty())
        return summary;
    std::int64_t music = 0;
    std::int64_t held_out = 0;
    std::size_t degenerate = 0;
    std::size_t plies = 0;
    std::set<std::string> positions;
    for (const auto& game : games) {
        const auto report = assess_reward_hacking(game.notes);
        music += report.primary;
        held_out += report.held_out;
        degenerate += report.degeneracy.flagged ? 1U : 0U;
        plies += game.moves.size();
        positions.insert(game.positions.begin(), game.positions.end());
    }
    const auto count = static_cast<std::int64_t>(games.size());
    summary.games = games.size();
    summary.mean_music = static_cast<int>(music / count);
    summary.mean_held_out = static_cast<int>(held_out / count);
    summary.degenerate_permille = static_cast<int>(1000 * degenerate / games.size());
    summary.mean_plies = plies / games.size();
    summary.unique_positions = positions.size();
    return summary;
}

std::vector<std::size_t> pareto_front(const std::span<const ParetoPoint> points) {
    std::vector<std::size_t> front;
    for (std::size_t i = 0; i < points.size(); ++i) {
        const bool dominated = std::any_of(points.begin(), points.end(), [&](const ParetoPoint& other) {
            return other.music >= points[i].music && other.strength >= points[i].strength &&
                   (other.music > points[i].music || other.strength > points[i].strength);
        });
        if (!dominated)
            front.push_back(i);
    }
    return front;
}

std::string trace_to_json(const SearchResult& result) {
    static constexpr std::array<std::string_view, 4> stops{"completed", "terminal", "node_budget", "cancelled"};
    std::string json = "{\"search_version\":" + std::to_string(kMusicSearchVersion) + ",\"move\":";
    json += result.move ? "\"" + shogi::move_to_usi(*result.move) + "\"" : std::string("null");
    json += ",\"score\":" + std::to_string(result.score) + ",\"stop\":\"";
    json += stops.at(static_cast<std::size_t>(result.stop));
    json += "\",\"nodes\":" + std::to_string(result.nodes) + ",\"candidates\":[";
    for (std::size_t i = 0; i < result.candidates.size(); ++i) {
        const auto& c = result.candidates[i];
        json += (i == 0 ? "{\"move\":\"" : ",{\"move\":\"") + shogi::move_to_usi(c.move) + "\"";
        json += ",\"score\":" + std::to_string(c.score) + ",\"lines\":" + std::to_string(c.lines);
        json += ",\"coherence\":" + std::to_string(c.components.coherence);
        json += ",\"repetition\":" + std::to_string(c.components.repetition);
        json += ",\"motif\":" + std::to_string(c.components.motif);
        json += ",\"cadence\":" + std::to_string(c.components.cadence);
        json += std::string(",\"degenerate\":") + (c.degenerate ? "true" : "false");
        json += std::string(",\"allowed\":") + (c.allowed ? "true" : "false") + "}";
    }
    return json + "]}";
}

std::optional<std::vector<std::uint8_t>> encode_wav(const std::span<const MusicNote> notes, const int tempo_bpm,
                                                    const int sample_rate) {
    if (tempo_bpm < 1 || tempo_bpm > 1000 || sample_rate < 8000 || sample_rate > 48000)
        return std::nullopt;
    constexpr double kTicksPerQuarter = 480.0;
    constexpr std::int64_t kMaxSeconds = 600; // #362 出力の上限（仮）
    const double samples_per_tick = 60.0 * sample_rate / (tempo_bpm * kTicksPerQuarter);
    const double max_ticks = static_cast<double>(kMaxSeconds * sample_rate) / samples_per_tick;
    std::size_t length = 0;
    for (const auto& note : notes) {
        if (note.pitch < 0 || note.pitch > 127 || note.velocity < 1 || note.velocity > 127 || note.onset_tick < 0 ||
            note.duration_ticks < 1 || static_cast<double>(note.onset_tick) > max_ticks ||
            static_cast<double>(note.duration_ticks) > max_ticks - static_cast<double>(note.onset_tick))
            return std::nullopt;
        const auto end = static_cast<double>(note.onset_tick + note.duration_ticks) * samples_per_tick;
        length = std::max(length, static_cast<std::size_t>(end));
    }
    std::vector<double> mix(length, 0.0);
    const double fade = sample_rate * 0.005; // クリック音を防ぐ 5ms の立ち上がりと減衰
    for (const auto& note : notes) {
        const auto begin = static_cast<std::size_t>(static_cast<double>(note.onset_tick) * samples_per_tick);
        const auto end =
            static_cast<std::size_t>(static_cast<double>(note.onset_tick + note.duration_ticks) * samples_per_tick);
        const double frequency = 440.0 * std::pow(2.0, (note.pitch - 69) / 12.0);
        const double amplitude = 0.25 * note.velocity / 127.0;
        for (std::size_t i = begin; i < end; ++i) {
            const double edge = static_cast<double>(std::min(i - begin, end - i));
            mix[i] += amplitude * std::min(1.0, edge / fade) *
                      std::sin(2.0 * 3.14159265358979323846 * frequency * static_cast<double>(i - begin) / sample_rate);
        }
    }
    std::vector<std::uint8_t> out{'R', 'I', 'F', 'F'};
    const auto data_bytes = static_cast<std::uint32_t>(length * 2);
    put(out, 36 + data_bytes, 4);
    for (const char c : std::string_view("WAVEfmt "))
        out.push_back(static_cast<std::uint8_t>(c));
    put(out, 16, 4);
    put(out, 1, 2);
    put(out, 1, 2);
    put(out, static_cast<std::uint32_t>(sample_rate), 4);
    put(out, static_cast<std::uint32_t>(sample_rate * 2), 4);
    put(out, 2, 2);
    put(out, 16, 2);
    for (const char c : std::string_view("data"))
        out.push_back(static_cast<std::uint8_t>(c));
    put(out, data_bytes, 4);
    for (const double value : mix)
        put(out, static_cast<std::uint16_t>(static_cast<std::int16_t>(std::clamp(value, -1.0, 1.0) * 32767.0)), 2);
    return out;
}

} // namespace kadoka::music
