#include "kadoka/yukimura/learning.hpp"

#include <exception>
#include <iostream>
#include <string>

namespace {

// {
//   責務: [apply_option: key=value の指定を条件に反映する],
//   引数: [options: 条件] [argument: 指定],
//   エラー: [未知の名前や数値でない値は std::invalid_argument]
// }
void apply_option(kadoka::yukimura::JobOptions& options, const std::string& argument) {
    using kadoka::yukimura::DataSource;
    const auto equals = argument.find('=');
    if (equals == std::string::npos)
        throw std::invalid_argument("option must be key=value: " + argument);
    const std::string key = argument.substr(0, equals);
    const std::string value = argument.substr(equals + 1);
    if (key == "source") {
        if (value == "league_all")
            options.source = DataSource::league_all;
        else if (value == "own_games")
            options.source = DataSource::own_games;
        else if (value == "auto")
            options.source = DataSource::auto_select;
        else if (value == "league_random_mix")
            options.source = DataSource::league_random_mix;
        else
            throw std::invalid_argument("unknown source: " + value);
        return;
    }
    const long long number = std::stoll(value);
    if (key == "seed")
        options.seed = static_cast<std::uint32_t>(number);
    else if (key == "self_games")
        options.self_games = static_cast<int>(number);
    else if (key == "trigger_games")
        options.trigger_games = static_cast<int>(number);
    else if (key == "match_games")
        options.match_games = static_cast<int>(number);
    else if (key == "max_plies")
        options.max_plies = static_cast<int>(number);
    else if (key == "time_limit_ms")
        options.time_limit_ms = number;
    else if (key == "node_limit")
        options.node_limit = number;
    else
        throw std::invalid_argument("unknown option: " + key);
}

} // namespace

// {
//   責務: [main: 学習ジョブの共通の入口 start・status・stop・result・trigger を実行する],
//   引数: [argv: 命令、作業場所、key=value の条件],
//   戻り値: [code: 成功は0、失敗は1、使い方の誤りは2]
// }
int main(int argc, char** argv) {
    if (argc < 3) {
        std::cerr << "usage: kadoka_yukimura_learn <start|status|stop|result|trigger> <directory> [key=value...]\n";
        return 2;
    }
    try {
        const std::string command = argv[1];
        const std::filesystem::path directory = argv[2];
        kadoka::yukimura::JobOptions options;
        for (int i = 3; i < argc; ++i)
            apply_option(options, argv[i]);
        if (command == "start")
            std::cout << kadoka::yukimura::start_job(directory, options) << '\n';
        else if (command == "status")
            std::cout << kadoka::yukimura::job_status(directory) << '\n';
        else if (command == "stop")
            kadoka::yukimura::request_stop(directory);
        else if (command == "result")
            std::cout << kadoka::yukimura::job_result(directory);
        else if (command == "trigger")
            std::cout << (kadoka::yukimura::trigger_job(directory, options) ? "trained" : "waiting") << '\n';
        else
            return 2;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
