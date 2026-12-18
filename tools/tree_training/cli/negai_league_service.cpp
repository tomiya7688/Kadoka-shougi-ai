// {
//   責務: [negai_league_service: 願いの大樹の「学習▶対局▶再学習」のループを、AI 作成ツールの GUI（#98・#99）から開始・進捗確認・停止・結果取得できるようにする常駐プロセス。標準入力に1行1リクエストの JSON、標準出力に1行1応答の JSON を使う（ADR-0003）（Issue #197）],
//   依存: [kadoka_shogi_tree_training の run_league_loop、kadoka_shogi_tree_strategy の PUCT]
// }

#include "kadoka/tree_strategy/tree_search_strategy.hpp"
#include "kadoka/tree_training/league_pool.hpp"
#include "kadoka/tree_training/learning_cycle.hpp"
#include "kadoka/tree_training/tree_search_compare.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace {

using kadoka::tree_training::LeagueLoopControl;
using kadoka::tree_training::LeagueLoopOutcome;
using kadoka::tree_training::LeagueLoopPlan;
using kadoka::tree_training::LeagueRound;
using kadoka::tree_training::TreeTrainingBaseModel;

// {
//   責務: [find_number: 平らな JSON 文字列から、数値のキーの値を取り出す],
//   処理: [1: "key" を探す] [2: コロンの後の数値を読む],
//   引数: [json: リクエストの1行] [key: キー名],
//   戻り値: [value: 数値。無ければ nullopt。数値でなければ invalid_argument],
//   副作用: [なし]
// }
std::optional<double> find_number(const std::string& json, const std::string& key) {
    const std::string needle = "\"" + key + "\"";
    const std::size_t at = json.find(needle);
    if (at == std::string::npos)
        return std::nullopt;
    const std::size_t colon = json.find(':', at + needle.size());
    if (colon == std::string::npos)
        throw std::invalid_argument("missing value for " + key);
    const char* begin = json.c_str() + colon + 1;
    char* end = nullptr;
    const double value = std::strtod(begin, &end);
    if (end == begin)
        throw std::invalid_argument("not a number: " + key);
    return value;
}

// {
//   責務: [find_string: 平らな JSON 文字列から、文字列のキーの値を取り出す（エスケープは扱わない）],
//   引数: [json: リクエストの1行] [key: キー名],
//   戻り値: [value: 文字列。無ければ空]
// }
std::string find_string(const std::string& json, const std::string& key) {
    const std::string needle = "\"" + key + "\"";
    const std::size_t at = json.find(needle);
    if (at == std::string::npos)
        return {};
    const std::size_t open = json.find('"', json.find(':', at) + 1);
    if (open == std::string::npos)
        return {};
    const std::size_t close = json.find('"', open + 1);
    return close == std::string::npos ? std::string{} : json.substr(open + 1, close - open - 1);
}

// {
//   責務: [bounded: 数値のパラメーターを範囲内の整数にする],
//   引数: [json: リクエスト] [key: キー名] [fallback: 無い時の値] [low・high: 許す範囲],
//   戻り値: [value: 整数],
//   エラー: [範囲外は invalid_argument]
// }
std::uint32_t bounded(const std::string& json, const std::string& key, std::uint32_t fallback, std::uint32_t low,
                      std::uint32_t high) {
    const auto found = find_number(json, key);
    if (!found)
        return fallback;
    if (*found < static_cast<double>(low) || *found > static_cast<double>(high))
        throw std::invalid_argument(key + " must be between " + std::to_string(low) + " and " + std::to_string(high));
    return static_cast<std::uint32_t>(*found);
}

// {
//   責務: [LoopJob: 実行中または完了したループ1件の状態を、スレッド間で安全に保持する],
//   フィールド: [state: idle・running・stopping・done・stopped・failed] [total_rounds: 全ラウンド数] [current_round: 実行中のラウンド（0始まり）] [rounds: 確定したラウンドの記録] [message: 失敗の理由] [stop: 停止の要求] [worker: 実行スレッド] [learn_every_n_games・data_source: 実行中のジョブの N と学習データの元] [last_trigger_count: trigger が前回ジョブを起動した時のリーグの対局数] [league_pool_games・league_skipped_rows: 読み込んだリーグの棋譜の局数と、対象外にした行数（#323）]
// }
struct LoopJob {
    std::mutex mutex;
    std::string state{"idle"};
    std::uint32_t total_rounds{0};
    std::uint32_t current_round{0};
    std::vector<LeagueRound> rounds;
    std::string message;
    std::atomic<bool> stop{false};
    std::thread worker;
    std::uint32_t learn_every_n_games{0};
    std::string data_source{"own_games"};
    std::uint64_t last_trigger_count{0};
    std::uint64_t league_pool_games{0};
    std::uint64_t league_skipped_rows{0};
    kadoka::tree_strategy::PuctStrategy strategy{1.0};
};

// {
//   責務: [error_response: エラー応答の1行を作る],
//   引数: [message: 理由],
//   戻り値: [json: {"ok":false,"error":...} の1行]
// }
std::string error_response(const std::string& message) {
    std::string escaped;
    for (const char c : message)
        escaped += (c == '"' || c == '\\') ? std::string("_") : std::string(1, c);
    return "{\"ok\":false,\"error\":\"" + escaped + "\"}";
}

// {
//   責務: [status_json: ジョブの状態の1行を作る（ロックを持った状態で呼ぶ）],
//   引数: [job: ジョブ],
//   戻り値: [json: 状態・ラウンドの進み・採用数・メッセージ]
// }
std::string status_json(const LoopJob& job) {
    std::uint32_t accepted = 0;
    for (const LeagueRound& round : job.rounds)
        accepted += round.accepted ? 1 : 0;
    return "{\"ok\":true,\"state\":\"" + job.state + "\",\"total_rounds\":" + std::to_string(job.total_rounds) +
           ",\"current_round\":" + std::to_string(job.current_round) +
           ",\"rounds_done\":" + std::to_string(job.rounds.size()) +
           ",\"accepted_rounds\":" + std::to_string(accepted) +
           ",\"learn_every_n_games\":" + std::to_string(job.learn_every_n_games) + ",\"data_source\":\"" +
           job.data_source + "\",\"league_pool_games\":" + std::to_string(job.league_pool_games) +
           ",\"league_skipped_rows\":" + std::to_string(job.league_skipped_rows) + ",\"message\":\"" + job.message +
           "\"}";
}

// {
//   責務: [join_if_finished: 終わったジョブのスレッドを回収する（ロックを持たずに呼ぶ）],
//   引数: [job: ジョブ]
// }
void join_if_finished(LoopJob& job) {
    bool finished = false;
    {
        std::lock_guard<std::mutex> lock(job.mutex);
        finished = job.state != "running" && job.state != "stopping";
    }
    if (finished && job.worker.joinable())
        job.worker.join();
}

// {
//   責務: [start_job: リクエストの条件でループを別スレッドで始める],
//   処理: [1: 実行中でないか確かめる] [2: 条件を範囲つきで読む] [3: 空の木から run_league_loop を始める],
//   引数: [job: ジョブ] [request: start のリクエスト行],
//   戻り値: [json: 応答の1行],
//   副作用: [実行スレッドを作る],
//   エラー: [実行中・範囲外は ok:false の応答にする]
// }
std::string start_job(LoopJob& job, const std::string& request) {
    join_if_finished(job);
    LeagueLoopPlan plan{};
    kadoka::tree_training::LeaguePoolLoad league_load{};
    try {
        plan.rounds = bounded(request, "rounds", 3, 1, 1000);
        plan.self_play.games = bounded(request, "games", 8, 1, 10000);
        plan.self_play.max_plies = bounded(request, "max_plies", 128, 1, 2048);
        plan.self_play.opening_plies = bounded(request, "opening_plies", 4, 0, 64);
        plan.self_play.simulations = bounded(request, "simulations", 16, 0, 4096);
        plan.self_play.seed = bounded(request, "seed", 1, 0, 4000000000U);
        plan.self_play.dataset_id = "negai_loop_gui";
        plan.self_play.game_id_prefix = "gui";
        // N の既定は 8（仮の値: #197）。ラウンドの局数が少なければラウンド単位（局数）にする。範囲外は拒否する。
        plan.learn_every_n_games = bounded(
            request, "learn_every_n_games",
            std::min(kadoka::tree_training::kDefaultLearnEveryNGames, plan.self_play.games), 1, plan.self_play.games);
        const std::string source_name = find_string(request, "data_source");
        const auto source =
            kadoka::tree_training::parse_training_data_source(source_name.empty() ? "own_games" : source_name);
        if (!source)
            throw std::invalid_argument("data_source must be league_all, own_games, auto or league_random_mix");
        plan.data_source = *source;
        // リーグの棋譜フォルダ（games.jsonl の入った所）。無ければ空のまま（league_all 等は own_games に落ち、記録に残る）（#323）。
        const std::string league_dir = find_string(request, "league_games_dir");
        if (!league_dir.empty()) {
            league_load = kadoka::tree_training::load_league_pool(league_dir);
            plan.league_pool = league_load.games;
        }
        if (const auto ratio = find_number(request, "mix_ratio")) {
            if (!(*ratio >= 0.0 && *ratio <= 1.0))
                throw std::invalid_argument("mix_ratio must be between 0 and 1");
            plan.mix_ratio = *ratio;
        }
        plan.auto_own_games_threshold = bounded(request, "auto_own_games_threshold",
                                                kadoka::tree_training::kDefaultAutoOwnGamesThreshold, 0, 1000000);
        plan.compare.seed = plan.self_play.seed + 1000;
        plan.compare.pairs = bounded(request, "compare_pairs", 8, 1, 1000);
        plan.compare.max_plies = plan.self_play.max_plies;
        plan.compare.opening_plies = bounded(request, "compare_opening_plies", 8, 0, 64);
        plan.compare.simulations = plan.self_play.simulations;
        const auto rate = find_number(request, "min_score_rate");
        // 既定の 0.5 は仮の値（#197）。
        plan.min_score_rate = rate ? *rate : 0.5;
        if (!(plan.min_score_rate >= 0.0 && plan.min_score_rate <= 1.0))
            throw std::invalid_argument("min_score_rate must be between 0 and 1");
    } catch (const std::exception& error) {
        return error_response(error.what());
    }
    std::lock_guard<std::mutex> lock(job.mutex);
    if (job.state == "running" || job.state == "stopping")
        return error_response("a job is already running");
    plan.side = kadoka::tree_training::CompareSide{"loop", &job.strategy, kadoka::tree_training::all_sources_weight()};
    job.state = "running";
    job.learn_every_n_games = plan.learn_every_n_games;
    job.data_source = kadoka::tree_training::training_data_source_name(plan.data_source);
    job.league_pool_games = league_load.games.size();
    job.league_skipped_rows = league_load.skipped_rows;
    job.total_rounds = plan.rounds;
    job.current_round = 0;
    job.rounds.clear();
    job.message.clear();
    job.stop.store(false);
    job.worker = std::thread([&job, plan]() {
        LeagueLoopControl control{};
        control.stop = &job.stop;
        control.on_round_start = [&job](std::uint32_t round) {
            std::lock_guard<std::mutex> lock(job.mutex);
            job.current_round = round;
        };
        control.on_round = [&job](const LeagueRound& round) {
            std::lock_guard<std::mutex> lock(job.mutex);
            job.rounds.push_back(round);
        };
        std::string final_state = "done";
        std::string message;
        try {
            const LeagueLoopOutcome outcome =
                kadoka::tree_training::run_league_loop(TreeTrainingBaseModel{}, plan, &control);
            final_state = outcome.stopped ? "stopped" : "done";
        } catch (const std::exception& error) {
            final_state = "failed";
            message = "run failed";
        }
        std::lock_guard<std::mutex> lock(job.mutex);
        job.state = final_state;
        job.message = message;
    });
    return status_json(job);
}

// {
//   責務: [handle_request: 1行のリクエストを処理して1行の応答を返す],
//   処理: [1: cmd を読む] [2: start・status・stop・result に振り分ける],
//   引数: [job: ジョブ] [request: リクエストの1行],
//   戻り値: [json: 応答の1行]
// }
std::string handle_request(LoopJob& job, const std::string& request) {
    const std::string cmd = find_string(request, "cmd");
    if (cmd == "start")
        return start_job(job, request);
    if (cmd == "trigger") {
        // リーグの対局数（league_games）が前回の起動から every_games 局以上増え、ジョブが実行中でなければ、start と同じ条件で起動する（yuki_job の trigger と同じ形）。
        const auto games = find_number(request, "league_games");
        const auto every = find_number(request, "every_games");
        if (!games || !every || *every < 1 || *games < 0)
            return error_response("trigger needs league_games (>= 0) and every_games (>= 1)");
        join_if_finished(job);
        {
            std::lock_guard<std::mutex> lock(job.mutex);
            const bool running = job.state == "running" || job.state == "stopping";
            if (running ||
                static_cast<std::uint64_t>(*games) < job.last_trigger_count + static_cast<std::uint64_t>(*every))
                return "{\"ok\":true,\"started\":false,\"state\":\"" + job.state + "\"}";
        }
        const std::string answer = start_job(job, request);
        if (answer.rfind("{\"ok\":true", 0) != 0)
            return answer;
        std::lock_guard<std::mutex> lock(job.mutex);
        job.last_trigger_count = static_cast<std::uint64_t>(*games);
        return "{\"ok\":true,\"started\":true,\"state\":\"" + job.state + "\"}";
    }
    if (cmd == "status") {
        std::lock_guard<std::mutex> lock(job.mutex);
        return status_json(job);
    }
    if (cmd == "stop") {
        std::lock_guard<std::mutex> lock(job.mutex);
        if (job.state == "running") {
            job.state = "stopping";
            job.stop.store(true);
        }
        return status_json(job);
    }
    if (cmd == "result") {
        std::lock_guard<std::mutex> lock(job.mutex);
        LeagueLoopOutcome outcome{};
        outcome.rounds = job.rounds;
        outcome.stopped = job.state == "stopped";
        return "{\"ok\":true,\"state\":\"" + job.state +
               "\",\"result\":" + kadoka::tree_training::league_loop_to_json(outcome) + "}";
    }
    return error_response("unknown cmd");
}

} // namespace

// {
//   責務: [main: 標準入力の1行ごとにリクエストを処理し、1行の応答を返す。入力が閉じたら実行中のジョブを止めて終わる],
//   戻り値: [終了コード: 0]
// }
int main() {
    LoopJob job;
    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty())
            continue;
        std::string response;
        try {
            response = handle_request(job, line);
        } catch (const std::exception& error) {
            response = error_response(error.what());
        }
        // result の応答は複数行になるため、改行を空白にして1行にする。
        for (char& c : response)
            if (c == '\n')
                c = ' ';
        std::cout << response << std::endl;
    }
    job.stop.store(true);
    if (job.worker.joinable())
        job.worker.join();
    return 0;
}
