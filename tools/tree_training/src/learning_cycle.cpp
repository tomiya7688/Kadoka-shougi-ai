#include "kadoka/tree_training/learning_cycle.hpp"

#include "kadoka/tree/pure_tree.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <map>
#include <stdexcept>

namespace kadoka::tree_training {

namespace {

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

} // namespace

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

    LeagueLoopOutcome outcome{};
    TreeTrainingBaseModel accepted = initial;
    const CompareSide candidate_side{"candidate", plan.side.strategy, plan.side.weights};
    const CompareSide accepted_side{"champion", plan.side.strategy, plan.side.weights};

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

        // 学習: 棋譜を採用中の木の複製へ取り込む。
        TreeTrainingBaseModel candidate = accepted;
        record.learned_games = candidate.learn_games(played.games);

        // 判定: 同じ計算量で候補（第1側）と採用中の木（第2側）を比べ、改善した時だけ採用する。
        record.comparison = compare_tree_models(candidate, candidate_side, accepted, accepted_side, plan.compare);
        record.accepted = record.comparison.first_score_rate() > plan.min_score_rate;
        if (record.accepted)
            accepted = std::move(candidate);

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
        json += "}, \"learned_games\": " + std::to_string(r.learned_games) +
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
