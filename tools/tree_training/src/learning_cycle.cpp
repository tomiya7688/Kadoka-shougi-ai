#include "kadoka/tree_training/learning_cycle.hpp"

#include "kadoka/tree/pure_tree.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <map>
#include <random>
#include <stdexcept>

namespace kadoka::tree_training {

namespace {

// {
//   責務: [kLeaguePoolEmptySource: リーグの棋譜が空のために own_games に落ちたことを表す、記録上の元の名前],
//   補足: [effective_sources に理由ごと残す（#323）。own_games の既定の名前とは別の名前にして、落ちたことを区別できるようにする]
// }
constexpr const char* kLeaguePoolEmptySource = "own_games:league_pool_empty";

// {
//   責務: [fnv1a64: 文字列の FNV-1a 64bit ハッシュを返す],
//   処理: [1: オフセット基底から始める] [2: 各バイトを XOR して素数を掛ける],
//   引数: [text: ハッシュする文字列],
//   戻り値: [hash: 64bit のハッシュ値],
//   副作用: [なし],
//   エラー: [なし]
// }
std::uint64_t fnv1a64(const std::string& text) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (const unsigned char byte : text) {
        hash ^= static_cast<std::uint64_t>(byte);
        hash *= 1099511628211ULL;
    }
    return hash;
}

// {
//   責務: [format_hash: 64bit の値を、接頭辞つきの16桁の16進にする],
//   処理: [1: 16桁で書式化する] [2: 接頭辞 fnv1a64: を付ける],
//   引数: [value: ハッシュ値],
//   戻り値: [text: 識別子],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string format_hash(std::uint64_t value) {
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "fnv1a64:%016llx", static_cast<unsigned long long>(value));
    return std::string(buffer);
}

// {
//   責務: [format_rate: 得点率を小数6桁の文字列にする],
//   処理: [1: 小数6桁で書式化する],
//   引数: [value: 得点率],
//   戻り値: [text: 数値の文字列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string format_rate(double value) {
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%.6f", value);
    return std::string(buffer);
}

// {
//   責務: [validate_plan: サイクルの条件を検証する],
//   処理: [1: 局数と手数上限が正か確かめる] [2: 時間上限が正か確かめる] [3: 下限が有限か確かめる] [4: 終局ごとでない場合は N が正か確かめる],
//   引数: [plan: 検証する条件],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [不正なら invalid_argument]
// }
void validate_plan(const LearningCyclePlan& plan) {
    if (plan.games == 0)
        throw std::invalid_argument("learning cycle needs at least one self-play game");
    if (plan.max_plies == 0)
        throw std::invalid_argument("learning cycle max_plies must be positive");
    if (plan.max_wall_clock_ms == 0)
        throw std::invalid_argument("learning cycle wall-clock budget must be positive (Issue #428)");
    if (!std::isfinite(plan.min_score_rate))
        throw std::invalid_argument("learning cycle min_score_rate must be finite");
    if (plan.trigger == LearningTrigger::EveryNGames && plan.every_n_games == 0)
        throw std::invalid_argument("every_n_games must be positive for the N-games trigger");
}

// {
//   責務: [select_training_games: 学習データの元の規則で、このイベントで学習する棋譜を選ぶ。リーグの棋譜が空なら own_games に落ち、その理由を記録する（#323）],
//   処理: [1: リーグの棋譜が空で own_games 以外が選ばれていたら、own_games:league_pool_empty と記録して自分の対局を返す（#323 の落ち先）] [2: own_games は自分の対局だけ] [3: league_all はリーグの棋譜] [4: auto は、自分の対局の累計が閾値未満でリーグの棋譜があれば league_all、そうでなければ own_games] [5: league_random_mix は自分の対局に、リーグの棋譜から seed で無作為に取った mix_ratio 分を混ぜる],
//   引数: [plan: ループの条件] [own: このイベントの自分の対局] [own_total: これまでに学んだ自分の対局の累計] [seed: 無作為な選択の種] [used: 実際に使った元の名前の出力（落ちた時は own_games:league_pool_empty）],
//   戻り値: [games: 学習する棋譜],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<GameRecord> select_training_games(const LeagueLoopPlan& plan, const std::vector<GameRecord>& own,
                                              std::uint64_t own_total, std::uint64_t seed, std::string& used) {
    const bool has_pool = !plan.league_pool.empty();
    // リーグの棋譜が無い時は、リーグを使う元（league_all・league_random_mix・auto）も自分の対局に落ちる。理由を残すため、名前を分ける（#323）。
    if (plan.data_source != TrainingDataSource::OwnGames && !has_pool) {
        used = kLeaguePoolEmptySource;
        return own;
    }
    TrainingDataSource source = plan.data_source;
    if (source == TrainingDataSource::Auto)
        source = (own_total < plan.auto_own_games_threshold && has_pool) ? TrainingDataSource::LeagueAll
                                                                         : TrainingDataSource::OwnGames;
    if (source == TrainingDataSource::OwnGames) {
        used = "own_games";
        return own;
    }
    if (source == TrainingDataSource::LeagueAll) {
        used = "league_all";
        return plan.league_pool;
    }
    // league_random_mix: リーグの棋譜から無作為な一部を、自分の対局に混ぜる。
    used = "league_random_mix";
    std::vector<GameRecord> mixed = own;
    std::vector<std::size_t> order(plan.league_pool.size());
    for (std::size_t index = 0; index < order.size(); ++index)
        order[index] = index;
    std::mt19937_64 random(seed);
    for (std::size_t index = order.size(); index > 1; --index)
        std::swap(order[index - 1], order[static_cast<std::size_t>(random() % index)]);
    const std::size_t take =
        std::min(order.size(), static_cast<std::size_t>(plan.mix_ratio * static_cast<double>(own.size()) + 0.5));
    for (std::size_t index = 0; index < take; ++index)
        mixed.push_back(plan.league_pool[order[index]]);
    return mixed;
}

} // namespace

const char* training_data_source_name(TrainingDataSource source) noexcept {
    switch (source) {
    case TrainingDataSource::LeagueAll:
        return "league_all";
    case TrainingDataSource::OwnGames:
        return "own_games";
    case TrainingDataSource::Auto:
        return "auto";
    case TrainingDataSource::LeagueRandomMix:
        return "league_random_mix";
    }
    return "unknown";
}

std::optional<TrainingDataSource> parse_training_data_source(const std::string& name) {
    for (const TrainingDataSource source : {TrainingDataSource::LeagueAll, TrainingDataSource::OwnGames,
                                            TrainingDataSource::Auto, TrainingDataSource::LeagueRandomMix}) {
        if (name == training_data_source_name(source))
            return source;
    }
    return std::nullopt;
}

std::string model_identity(const TreeTrainingBaseModel& model) {
    std::string text = kadoka::shogi::tree::serialize_pure_tree(model.export_pure_tree());
    text += '\n';
    text += model.stats().to_text();
    return format_hash(fnv1a64(text));
}

LearningCycleOutcome run_learning_cycle(const TreeTrainingBaseModel& champion, const LearningCyclePlan& plan) {
    validate_plan(plan);

    SelfPlayConfig config{};
    config.seed = plan.seed;
    config.games = plan.games;
    config.max_plies = plan.max_plies;
    config.dataset_id = plan.dataset_id;
    config.game_id_prefix = plan.game_id_prefix;
    const std::vector<GameRecord> games = generate_self_play_games(config);

    LearningCycleOutcome outcome{};
    outcome.report.champion_before = model_identity(champion);
    outcome.report.self_play_config_hash = training_config_hash(config);
    outcome.report.dataset_ids = {plan.dataset_id};
    outcome.report.generated_games = games.size();

    // 1 イベントあたりの局数。終局ごとは 1、N 局ごとは N。
    const std::size_t batch = plan.trigger == LearningTrigger::PerGame ? 1 : plan.every_n_games;

    // 採用中の木。学習後の候補は、採用された時だけ差し替える。
    TreeTrainingBaseModel accepted = champion;
    const CompareSide candidate_side{"candidate", plan.side.strategy, plan.side.weights};
    const CompareSide accepted_side{"champion", plan.side.strategy, plan.side.weights};

    const auto start = std::chrono::steady_clock::now();
    outcome.report.stop_reason = "completed";
    for (std::size_t begin = 0; begin < games.size(); begin += batch) {
        const auto elapsed =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
        if (static_cast<std::uint64_t>(elapsed) >= plan.max_wall_clock_ms) {
            outcome.report.stop_reason = "time_budget_exhausted";
            break;
        }

        const std::size_t end = std::min(begin + batch, games.size());
        const std::vector<GameRecord> slice(games.begin() + static_cast<std::ptrdiff_t>(begin),
                                            games.begin() + static_cast<std::ptrdiff_t>(end));

        // 候補は採用中の木の複製に取り込む。元の採用中の木は、比較の結果が出るまで変えない。
        TreeTrainingBaseModel candidate = accepted;
        const std::size_t applied = candidate.learn_games(slice);

        // 学習後（候補）を第1側、学習前（採用中の木）を第2側として、同じ条件で比べる。
        LearningEvent event{};
        event.first_game_index = begin;
        event.last_game_index = end;
        event.comparison = compare_tree_models(candidate, candidate_side, accepted, accepted_side, plan.compare);
        // #428 は「改善した更新だけを採用する」なので、下限と同点（得点率が下限ちょうど）は棄却する。
        event.accepted = event.comparison.first_score_rate() > plan.min_score_rate;

        if (event.accepted) {
            accepted = std::move(candidate);
            outcome.report.learned_games += applied;
        } else {
            outcome.report.rejected_games += end - begin;
        }
        outcome.report.events.push_back(std::move(event));
    }

    outcome.report.champion_after = model_identity(accepted);
    outcome.champion = std::move(accepted);
    return outcome;
}

LeagueLoopOutcome run_league_loop(const TreeTrainingBaseModel& initial, const LeagueLoopPlan& plan,
                                  const LeagueLoopControl* control) {
    if (plan.rounds == 0)
        throw std::invalid_argument("league loop needs at least one round");
    if (!std::isfinite(plan.min_score_rate))
        throw std::invalid_argument("league loop min_score_rate must be finite");
    if (plan.learn_every_n_games > plan.self_play.games)
        throw std::invalid_argument("learn_every_n_games must not exceed the games per round");
    if (!(plan.mix_ratio >= 0.0 && plan.mix_ratio <= 1.0))
        throw std::invalid_argument("mix_ratio must be between 0 and 1");

    LeagueLoopOutcome outcome{};
    TreeTrainingBaseModel accepted = initial;
    const CompareSide candidate_side{"candidate", plan.side.strategy, plan.side.weights};
    const CompareSide accepted_side{"champion", plan.side.strategy, plan.side.weights};
    std::uint64_t own_total = 0;

    for (std::uint32_t round = 0; round < plan.rounds; ++round) {
        if (control != nullptr && control->stop != nullptr && control->stop->load()) {
            outcome.stopped = true;
            break;
        }
        if (control != nullptr && control->on_round_start)
            control->on_round_start(round);
        LeagueRound record{};
        record.round = round;
        record.champion_before = model_identity(accepted);

        // 対局: 採用中の木が自分自身と指す。ラウンドごとに seed を変える。
        TreeSelfPlayConfig config = plan.self_play;
        config.seed = plan.self_play.seed + 7919ULL * round;
        config.game_id_prefix = plan.self_play.game_id_prefix + "r" + std::to_string(round);
        if (control != nullptr && control->stop != nullptr)
            config.stop = control->stop;
        const TreeSelfPlayResult played = generate_tree_self_play_games(accepted, plan.side, config);
        // 停止の要求で対局が打ち切られたラウンドは、学習も記録もしない。
        if (control != nullptr && control->stop != nullptr && control->stop->load()) {
            outcome.stopped = true;
            break;
        }

        record.games = played.games.size();
        std::map<std::string, std::uint64_t> reasons;
        for (std::size_t index = 0; index < played.games.size(); ++index) {
            const GameResult result = played.games[index].result;
            if (result == GameResult::BlackWin)
                ++record.black_wins;
            else if (result == GameResult::WhiteWin)
                ++record.white_wins;
            else
                ++record.draws;
            ++reasons[game_end_reason_name(played.reasons[index])];
        }
        record.end_reasons.assign(reasons.begin(), reasons.end());

        // 学習と判定: 対局の N 局ごとに、選んだ学習データの元で候補へ学習し、同じ計算量で比べる。
        // N が 0 ならラウンド単位（ラウンドの全局を1回で学習する）。
        const std::size_t batch = plan.learn_every_n_games == 0 ? played.games.size() : plan.learn_every_n_games;
        record.learn_every_n_games = static_cast<std::uint32_t>(batch);
        record.data_source = training_data_source_name(plan.data_source);
        record.comparison.first_name = "candidate";
        record.comparison.second_name = "champion";
        for (std::size_t begin = 0; begin < played.games.size(); begin += batch) {
            const std::size_t end = std::min(begin + batch, played.games.size());
            const std::vector<GameRecord> slice(played.games.begin() + static_cast<std::ptrdiff_t>(begin),
                                                played.games.begin() + static_cast<std::ptrdiff_t>(end));
            std::string used;
            const std::vector<GameRecord> training =
                select_training_games(plan, slice, own_total, plan.self_play.seed + 104729ULL * round + begin, used);
            if (std::find(record.effective_sources.begin(), record.effective_sources.end(), used) ==
                record.effective_sources.end())
                record.effective_sources.push_back(used);

            TreeTrainingBaseModel candidate = accepted;
            record.learned_games += candidate.learn_games(training);
            own_total += slice.size();

            ComparePlan compare = plan.compare;
            compare.seed = plan.compare.seed + 31ULL * (record.learn_events + 1);
            const ComparisonResult event =
                compare_tree_models(candidate, candidate_side, accepted, accepted_side, compare);
            record.comparison.games += event.games;
            record.comparison.first_wins += event.first_wins;
            record.comparison.second_wins += event.second_wins;
            record.comparison.draws += event.draws;
            record.comparison.records.insert(record.comparison.records.end(), event.records.begin(),
                                             event.records.end());
            ++record.learn_events;
            if (event.first_score_rate() > plan.min_score_rate) {
                accepted = std::move(candidate);
                ++record.accepted_events;
            }
        }
        record.accepted = record.accepted_events > 0;

        // 再対局: 次のラウンドは、ここで残った採用中の木で指す。
        record.champion_after = model_identity(accepted);
        outcome.rounds.push_back(record);
        if (control != nullptr && control->on_round)
            control->on_round(outcome.rounds.back());
    }
    outcome.champion = std::move(accepted);
    return outcome;
}

std::string league_loop_to_json(const LeagueLoopOutcome& outcome) {
    std::string json = "{\n  \"format\": \"kadoka.league_loop\",\n  \"version\": 1,\n  \"rounds\": [\n";
    for (std::size_t index = 0; index < outcome.rounds.size(); ++index) {
        const LeagueRound& r = outcome.rounds[index];
        json += "    {\"round\": " + std::to_string(r.round) + ", \"champion_before\": \"" + r.champion_before +
                "\", \"champion_after\": \"" + r.champion_after + "\", \"games\": " + std::to_string(r.games) +
                ", \"black_wins\": " + std::to_string(r.black_wins) +
                ", \"white_wins\": " + std::to_string(r.white_wins) + ", \"draws\": " + std::to_string(r.draws) +
                ", \"end_reasons\": {";
        for (std::size_t k = 0; k < r.end_reasons.size(); ++k)
            json +=
                (k == 0 ? "\"" : ", \"") + r.end_reasons[k].first + "\": " + std::to_string(r.end_reasons[k].second);
        std::string sources;
        for (std::size_t k = 0; k < r.effective_sources.size(); ++k)
            sources += (k == 0 ? "\"" : ", \"") + r.effective_sources[k] + "\"";
        json += "}, \"learn_every_n_games\": " + std::to_string(r.learn_every_n_games) + ", \"data_source\": \"" +
                r.data_source + "\", \"effective_sources\": [" + sources +
                "], \"learn_events\": " + std::to_string(r.learn_events) +
                ", \"accepted_events\": " + std::to_string(r.accepted_events) +
                ", \"learned_games\": " + std::to_string(r.learned_games) +
                ", \"compare_games\": " + std::to_string(r.comparison.games) +
                ", \"compare_first_wins\": " + std::to_string(r.comparison.first_wins) +
                ", \"compare_second_wins\": " + std::to_string(r.comparison.second_wins) +
                ", \"compare_draws\": " + std::to_string(r.comparison.draws) +
                ", \"first_score_rate\": " + format_rate(r.comparison.first_score_rate()) +
                ", \"accepted\": " + (r.accepted ? "true" : "false") + "}";
        json += index + 1 == outcome.rounds.size() ? "\n" : ",\n";
    }
    json += "  ]\n}\n";
    return json;
}

std::string learning_cycle_to_json(const LearningCycleReport& report) {
    std::string json = "{\n"
                       "  \"format\": \"kadoka.learning_cycle\",\n"
                       "  \"version\": 1,\n"
                       "  \"champion_before\": \"" +
                       report.champion_before +
                       "\",\n"
                       "  \"champion_after\": \"" +
                       report.champion_after +
                       "\",\n"
                       "  \"self_play_config_hash\": \"" +
                       report.self_play_config_hash +
                       "\",\n"
                       "  \"dataset_ids\": [";
    for (std::size_t index = 0; index < report.dataset_ids.size(); ++index) {
        if (index != 0)
            json += ", ";
        json += "\"" + report.dataset_ids[index] + "\"";
    }
    json += "],\n"
            "  \"generated_games\": " +
            std::to_string(report.generated_games) +
            ",\n"
            "  \"learned_games\": " +
            std::to_string(report.learned_games) +
            ",\n"
            "  \"rejected_games\": " +
            std::to_string(report.rejected_games) +
            ",\n"
            "  \"stop_reason\": \"" +
            report.stop_reason +
            "\",\n"
            "  \"events\": [\n";
    for (std::size_t index = 0; index < report.events.size(); ++index) {
        const LearningEvent& event = report.events[index];
        // 引き分けの理由別の局数を数える（循環の判定を、手数上限による引き分けと区別するため）。
        std::uint64_t ply_limit_draws = 0;
        std::uint64_t terminal_draws = 0;
        std::uint64_t repetition_draws = 0;
        std::uint64_t no_legal_move_draws = 0;
        for (const CompareGameRecord& record : event.comparison.records) {
            if (record.outcome != 2)
                continue;
            if (record.reason == GameEndReason::PlyLimit)
                ++ply_limit_draws;
            else if (record.reason == GameEndReason::Repetition)
                ++repetition_draws;
            else if (record.reason == GameEndReason::TerminalDraw)
                ++terminal_draws;
            else
                ++no_legal_move_draws;
        }
        json += "    {\"first_game_index\": " + std::to_string(event.first_game_index) +
                ", \"last_game_index\": " + std::to_string(event.last_game_index) +
                ", \"games\": " + std::to_string(event.comparison.games) +
                ", \"first_wins\": " + std::to_string(event.comparison.first_wins) +
                ", \"second_wins\": " + std::to_string(event.comparison.second_wins) +
                ", \"draws\": " + std::to_string(event.comparison.draws) +
                ", \"draw_ply_limit\": " + std::to_string(ply_limit_draws) +
                ", \"draw_repetition\": " + std::to_string(repetition_draws) +
                ", \"draw_terminal\": " + std::to_string(terminal_draws) +
                ", \"draw_no_legal_moves\": " + std::to_string(no_legal_move_draws) +
                ", \"first_score_rate\": " + format_rate(event.comparison.first_score_rate()) +
                ", \"accepted\": " + (event.accepted ? "true" : "false") + "}";
        json += index + 1 == report.events.size() ? "\n" : ",\n";
    }
    json += "  ]\n}\n";
    return json;
}

} // namespace kadoka::tree_training
