#include "kadoka/yukimura/learning.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"

#include <algorithm>
#include <fstream>
#include <random>
#include <sstream>
#include <stdexcept>
#include <system_error>

namespace kadoka::yukimura {

namespace {

using shogi::Color;
using shogi::Position;

// 教師値を丸める範囲（代替の教師と同じ）。
constexpr int kTeacherLimit = 3000;

// {
//   責務: [read_file: ファイルの全文を読む],
//   引数: [path: 読むファイル],
//   戻り値: [text: 内容（無ければ空）]
// }
std::string read_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream text;
    if (in)
        text << in.rdbuf();
    return text.str();
}

// {
//   責務: [replace_file: 一時ファイルに書いてから名前を変え、途中の内容が残らないようにする],
//   引数: [path: 書くファイル] [text: 内容],
//   副作用: [path を置き換える],
//   エラー: [書けなければ例外]
// }
void replace_file(const std::filesystem::path& path, const std::string& text) {
    std::filesystem::path temporary = path;
    temporary += ".tmp";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out << text;
        out.flush();
        if (!out)
            throw std::runtime_error("failed to write " + temporary.string());
    }
    std::filesystem::rename(temporary, path);
}

// {
//   責務: [write_network_file: 重みをファイルに置き換えで保存する],
//   引数: [path: 保存先] [network: 重み],
//   副作用: [path を置き換える]
// }
void write_network_file(const std::filesystem::path& path, const Network& network) {
    std::ostringstream out(std::ios::binary);
    save_network(out, network);
    replace_file(path, out.str());
}

// {
//   責務: [read_network_file: 保存した重みを読む],
//   引数: [path: 読むファイル],
//   戻り値: [network: 重み],
//   エラー: [読めなければ std::runtime_error]
// }
Network read_network_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in)
        throw std::runtime_error("cannot open " + path.string());
    return load_network(in);
}

// {
//   責務: [read_records_file: 棋譜ファイルを読む],
//   引数: [path: 読むファイル],
//   戻り値: [records: 棋譜（無ければ空）]
// }
std::vector<GameRecord> read_records_file(const std::filesystem::path& path) {
    std::istringstream in(read_file(path));
    return read_records(in);
}

// {
//   責務: [stop_requested: stop ファイルの有無を返す],
//   引数: [directory: 作業場所],
//   戻り値: [requested: あれば true]
// }
bool stop_requested(const std::filesystem::path& directory) {
    return std::filesystem::exists(directory / "stop");
}

// {
//   責務: [check_job_options: ジョブの条件を検査する],
//   引数: [options: 条件],
//   エラー: [範囲外なら std::invalid_argument]
// }
void check_job_options(const JobOptions& options) {
    if (options.self_games < 0 || options.trigger_games <= 0 || options.match_games < 2 ||
        options.match_games % 2 != 0 || options.opening_plies <= 0 || options.max_plies <= 0 ||
        options.time_limit_ms <= 0 || options.node_limit <= 0 || options.relabel_depth <= 0 ||
        options.sample_every <= 0 || options.initial_samples <= 0)
        throw std::invalid_argument("job options are out of range");
}

} // namespace

void write_records(std::ostream& out, const std::vector<GameRecord>& records) {
    for (const GameRecord& record : records) {
        out << (record.source == RecordSource::own ? "own"
                                                   : (record.source == RecordSource::league ? "league" : "random"));
        out << '\t' << (!record.winner ? "draw" : (*record.winner == Color::Black ? "black" : "white"));
        for (const std::string& sfen : record.sfens)
            out << '\t' << sfen;
        out << '\n';
    }
    if (!out)
        throw std::runtime_error("failed to write records");
}

std::vector<GameRecord> read_records(std::istream& in) {
    std::vector<GameRecord> records;
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty())
            continue;
        std::istringstream fields(line);
        std::string source;
        std::string winner;
        if (!std::getline(fields, source, '\t') || !std::getline(fields, winner, '\t'))
            throw std::runtime_error("record line is too short");
        GameRecord record;
        if (source == "league")
            record.source = RecordSource::league;
        else if (source == "random")
            record.source = RecordSource::random;
        else if (source != "own")
            throw std::runtime_error("unknown record source");
        if (winner == "black")
            record.winner = Color::Black;
        else if (winner == "white")
            record.winner = Color::White;
        else if (winner != "draw")
            throw std::runtime_error("unknown record winner");
        for (std::string sfen; std::getline(fields, sfen, '\t');) {
            (void)Position::from_sfen(sfen);
            record.sfens.push_back(std::move(sfen));
        }
        records.push_back(std::move(record));
    }
    return records;
}

GameRecord play_self_game(const Network& network, const JobOptions& options, std::uint32_t game_seed,
                          const std::atomic<bool>* cancel) {
    if (options.max_plies <= 0 || options.node_limit <= 0 || options.time_limit_ms <= 0)
        throw std::invalid_argument("self play limits must be positive");
    std::vector<Position> history = make_fixed_positions(game_seed, 1, options.opening_plies);
    GameRecord record;
    record.sfens.push_back(history.back().to_sfen());
    for (int ply = 0; ply < options.max_plies; ++ply) {
        const Position& position = history.back();
        if (shogi::generate_legal_moves(position).empty()) {
            record.winner = shogi::opposite(position.side_to_move());
            break;
        }
        SearchConfig config;
        config.max_depth = profile_for_time(options.time_limit_ms).max_depth;
        config.hard_time_ms = options.time_limit_ms;
        config.node_limit = options.node_limit;
        config.cancel = cancel;
        config.history.assign(history.begin(), history.end() - 1);
        const ChoiceResult choice = search_move(network, position, config);
        if (cancel != nullptr && cancel->load())
            break;
        Position next = position.after_move(*choice.best_move);
        history.push_back(std::move(next));
        record.sfens.push_back(history.back().to_sfen());
        const auto status = shogi::adjudicate_repetition(history).status;
        if (status == shogi::RepetitionStatus::None)
            continue;
        if (status == shogi::RepetitionStatus::BlackLosesPerpetualCheck)
            record.winner = Color::White;
        else if (status == shogi::RepetitionStatus::WhiteLosesPerpetualCheck)
            record.winner = Color::Black;
        break;
    }
    return record;
}

std::vector<GameRecord> select_records(const std::vector<GameRecord>& own, const std::vector<GameRecord>& league,
                                       DataSource source, int trigger_games, std::uint32_t seed, int plies) {
    const bool enough_own = static_cast<int>(own.size()) >= trigger_games;
    if (source == DataSource::auto_select)
        source = enough_own ? DataSource::own_games : DataSource::league_random_mix;
    if (source == DataSource::own_games)
        return own;

    std::vector<GameRecord> external = league;
    if (enough_own) {
        const std::size_t limit = own.size() * kExternalRatioPercent / (100 - kExternalRatioPercent);
        if (external.size() > limit)
            external.erase(external.begin(), external.end() - static_cast<std::ptrdiff_t>(limit));
    }
    std::vector<GameRecord> records = own;
    records.insert(records.end(), external.begin(), external.end());
    if (source == DataSource::league_random_mix) {
        const int count = external.empty() ? trigger_games : static_cast<int>(external.size());
        for (const Position& position : make_fixed_positions(seed, count, plies))
            records.push_back(GameRecord{RecordSource::random, std::nullopt, {position.to_sfen()}});
    }
    return records;
}

std::vector<TrainingSample> make_mixed_samples(const std::vector<GameRecord>& records, const Network& old_network,
                                               const JobOptions& options, const std::atomic<bool>* cancel) {
    const TeacherMix& mix = options.mix;
    if (mix.search < 0 || mix.result < 0 || mix.old_checkpoint < 0 ||
        mix.search + mix.result + mix.old_checkpoint <= 0 || options.sample_every <= 0)
        throw std::invalid_argument("teacher mix is out of range");
    std::vector<TrainingSample> samples;
    for (const GameRecord& record : records) {
        for (std::size_t i = 0; i < record.sfens.size(); i += static_cast<std::size_t>(options.sample_every)) {
            if (cancel != nullptr && cancel->load())
                return samples;
            const Position position = Position::from_sfen(record.sfens[i]);
            if (shogi::generate_legal_moves(position).empty())
                continue;
            SearchConfig config;
            config.max_depth = options.relabel_depth;
            config.node_limit = options.node_limit;
            config.cancel = cancel;
            const ChoiceResult deep = search_move(old_network, position, config);
            std::int64_t sum = std::int64_t{mix.search} * std::clamp(deep.score, -kTeacherLimit, kTeacherLimit) +
                               std::int64_t{mix.old_checkpoint} *
                                   std::clamp(evaluate_position(old_network, position), -kTeacherLimit, kTeacherLimit);
            std::int64_t total = std::int64_t{mix.search} + mix.old_checkpoint;
            // 乱数進行の局は勝敗に意味が無いので、結果を混ぜない。
            if (record.source != RecordSource::random) {
                if (record.winner)
                    sum += std::int64_t{mix.result} *
                           (*record.winner == position.side_to_move() ? kResultScore : -kResultScore);
                total += mix.result;
            }
            if (total > 0)
                samples.push_back(TrainingSample{position, static_cast<int>(sum / total)});
        }
    }
    return samples;
}

bool should_adopt(const ComparisonJudgement& judgement) {
    return judgement.verdict == ComparisonVerdict::new_better;
}

std::string start_job(const std::filesystem::path& directory, const JobOptions& options) {
    check_job_options(options);
    std::filesystem::create_directories(directory);
    std::filesystem::remove(directory / "stop");
    replace_file(directory / "status.txt", "running");
    try {
        const auto champion_path = directory / "champion.nnue";
        if (!std::filesystem::exists(champion_path)) {
            // 第0世代: 軽量リーグの棋譜が無い間の代替の教師で学習する（#305）。
            Network network = make_random_network(options.seed);
            const auto samples = make_teacher_samples(options.seed, options.initial_samples, options.opening_plies);
            (void)train_network(network, samples, TrainingOptions{});
            write_network_file(champion_path, network);
        }
        const Network champion = read_network_file(champion_path);
        std::vector<GameRecord> own = read_records_file(directory / "own.games");
        for (int game = 0; game < options.self_games && !stop_requested(directory); ++game) {
            own.push_back(play_self_game(champion, options, options.seed + static_cast<std::uint32_t>(own.size())));
            std::ostringstream text;
            write_records(text, own);
            replace_file(directory / "own.games", text.str());
        }
        if (!stop_requested(directory))
            (void)trigger_job(directory, options);
    } catch (...) {
        replace_file(directory / "status.txt", "failed");
        throw;
    }
    const std::string state = stop_requested(directory) ? "stopped" : "idle";
    replace_file(directory / "status.txt", state);
    return state;
}

bool trigger_job(const std::filesystem::path& directory, const JobOptions& options) {
    check_job_options(options);
    const auto champion_path = directory / "champion.nnue";
    if (!std::filesystem::exists(champion_path))
        return false;
    const std::vector<GameRecord> own = read_records_file(directory / "own.games");
    // trained.txt は学習に使い終えた自分の対局の局数。
    std::size_t trained = 0;
    std::istringstream(read_file(directory / "trained.txt")) >> trained;
    if (own.size() < trained + static_cast<std::size_t>(options.trigger_games))
        return false;

    const Network champion = read_network_file(champion_path);
    const std::vector<GameRecord> league = read_records_file(directory / "league.games");
    const auto records =
        select_records(own, league, options.source, options.trigger_games, options.seed, options.opening_plies);
    const auto samples = make_mixed_samples(records, champion, options);
    if (samples.empty() || stop_requested(directory))
        return false;
    Network candidate = champion;
    const TrainingReport report = train_network(candidate, samples, TrainingOptions{});

    MatchOptions match{2, 0, options.opening_plies, options.max_plies, options.time_limit_ms, options.node_limit};
    MatchTally total;
    for (int pair = 0; pair < options.match_games / 2; ++pair) {
        if (stop_requested(directory))
            return false;
        match.seed = options.seed + static_cast<std::uint32_t>(trained + static_cast<std::size_t>(pair));
        const MatchTally tally = play_same_compute_match(candidate, champion, match);
        total.wins += tally.wins;
        total.draws += tally.draws;
        total.losses += tally.losses;
    }
    const ComparisonJudgement judgement = judge_comparison(total.wins, total.draws, total.losses);
    const bool adopted = should_adopt(judgement);

    // 版の記録: 世代番号ごとに新版を残し、採用した時だけ champion を置き換える。
    std::string history = read_file(directory / "history.tsv");
    const auto generation = 1 + std::count(history.begin(), history.end(), '\n');
    write_network_file(directory / ("gen-" + std::to_string(generation) + ".nnue"), candidate);
    std::ostringstream line;
    line << generation << '\t' << samples.size() << '\t' << report.loss_before << '\t' << report.loss_after << '\t'
         << total.wins << '\t' << total.draws << '\t' << total.losses << '\t' << (adopted ? "adopted" : "rejected")
         << '\n';
    if (adopted)
        write_network_file(champion_path, candidate);
    replace_file(directory / "history.tsv", history + line.str());
    replace_file(directory / "trained.txt", std::to_string(own.size()));
    return true;
}

void request_stop(const std::filesystem::path& directory) {
    std::filesystem::create_directories(directory);
    replace_file(directory / "stop", "stop");
}

std::string job_status(const std::filesystem::path& directory) {
    const std::string state = read_file(directory / "status.txt");
    return state.empty() ? "none" : state;
}

std::string job_result(const std::filesystem::path& directory) {
    return read_file(directory / "history.tsv");
}

} // namespace kadoka::yukimura
