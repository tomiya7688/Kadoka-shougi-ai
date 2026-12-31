#include "kadoka/diffusearch/usi_session.hpp"

#include "go_time.hpp"
#include "kadoka/diffusearch/diffusearch_engine.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <charconv>
#include <condition_variable>
#include <cstdint>
#include <exception>
#include <fstream>
#include <istream>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <ostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace kadoka::shogi::diffusearch {

namespace {

/*
{
  "責務": { "parse_count": "語を 0 以上の整数として読む" },
  "引数": { "text": "読む語" },
  "戻り値": { "value": "読めた値。不正なら nullopt" }
}
*/
std::optional<std::uint64_t> parse_count(const std::string& text) {
    std::uint64_t value = 0;
    const char* last = text.data() + text.size();
    const auto [ptr, error] = std::from_chars(text.data(), last, value);
    if (error != std::errc{} || ptr != last) {
        return std::nullopt;
    }
    return value;
}

/*
{
  "責務": { "parse_history": "position コマンドの語から、開始局面と指し手後の局面履歴を作る" },
  "引数": { "tokens": "position コマンドの語（先頭は position）" },
  "戻り値": { "history": "末尾が現在局面の履歴。形式・指し手が不正なら nullopt" }
}
*/
std::optional<std::vector<Position>> parse_history(const std::vector<std::string>& tokens) {
    if (tokens.size() < 2) {
        return std::nullopt;
    }
    const auto moves_at = std::find(tokens.begin() + 2, tokens.end(), "moves");
    std::vector<Position> history;
    try {
        if (tokens[1] == "startpos" && moves_at == tokens.begin() + 2) {
            history.push_back(Position::startpos());
        } else if (tokens[1] == "sfen") {
            std::string sfen;
            for (auto it = tokens.begin() + 2; it != moves_at; ++it) {
                sfen += (sfen.empty() ? "" : " ") + *it;
            }
            history.push_back(Position::from_sfen(sfen));
        } else {
            return std::nullopt;
        }
    } catch (const std::exception&) {
        return std::nullopt;
    }
    for (auto it = moves_at == tokens.end() ? moves_at : moves_at + 1; it != tokens.end(); ++it) {
        const std::optional<Move> move = move_from_usi(history.back(), *it);
        if (!move) {
            return std::nullopt;
        }
        history.push_back(history.back().after_move(*move));
    }
    return history;
}

/*
{
  "責務": { "UsiSession": "USI の設定・局面と実行中の探索スレッドを保持する" },
  "フィールド": {
    "output": "応答の出力", "output_mutex": "出力の排他", "model": "使うモデル（未指定なら未学習を作る）", "config": "推論の設定",
    "history": "現在局面までの履歴", "engine": "実行中の Engine", "worker": "探索スレッド",
    "stop_mutex・stop_signal・stop_requested": "go infinite が stop を待つための同期"
  }
}
*/
struct UsiSession {
    std::ostream& output;
    std::mutex output_mutex{};
    std::shared_ptr<const DiffusionModel> model{};
    InferenceConfig config{};
    std::vector<Position> history{Position::startpos()};
    std::unique_ptr<DiffuSearchEngine> engine{};
    std::thread worker{};
    std::mutex stop_mutex{};
    std::condition_variable stop_signal{};
    bool stop_requested{false};

    /*
    {
      "責務": { "say": "1 行を排他して出力し flush する" },
      "引数": { "line": "出力する行" },
      "副作用": { "output": "1 行追記する" }
    }
    */
    void say(const std::string& line) {
        const std::lock_guard<std::mutex> lock(output_mutex);
        output << line << '\n' << std::flush;
    }

    /*
    {
      "責務": { "finish": "探索スレッドがあれば終了を待つ" },
      "引数": { "cancel": "true なら中断を要求してから待つ。false でも go infinite の待ちは解く" },
      "副作用": { "worker": "join される" }
    }
    */
    void finish(bool cancel) {
        if (!worker.joinable()) {
            return;
        }
        if (cancel) {
            engine->request_cancel();
        }
        {
            const std::lock_guard<std::mutex> lock(stop_mutex);
            stop_requested = true;
        }
        stop_signal.notify_all();
        worker.join();
    }

    /*
    {
      "責務": { "set_option": "setoption name X value Y を設定へ反映する" },
      "引数": { "tokens": "コマンドの語" },
      "副作用": { "model・config": "有効な値の時だけ変わる" }
    }
    */
    void set_option(const std::vector<std::string>& tokens) {
        if (tokens.size() < 5 || tokens[1] != "name" || tokens[3] != "value") {
            return;
        }
        const std::string& key = tokens[2];
        if (key == "ModelFile") {
            std::string path = tokens[4];
            for (std::size_t index = 5; index < tokens.size(); ++index) {
                path += " " + tokens[index];
            }
            std::ifstream file(path, std::ios::binary);
            const std::string bytes{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
            try {
                model = std::make_shared<const DiffusionModel>(DiffusionModel::deserialize(bytes));
            } catch (const std::exception& error) {
                say(std::string("info string ModelFile error: ") + error.what());
            }
            return;
        }
        const std::optional<std::uint64_t> value = parse_count(tokens[4]);
        if (key == "Passes" && value && *value >= 1 && *value <= 1024) {
            config.passes = static_cast<std::uint32_t>(*value);
        } else if (key == "Samples" && value && *value >= 1 && *value <= 1024) {
            config.samples = static_cast<std::uint32_t>(*value);
        } else if (key == "Seed" && value) {
            config.seed = *value;
        } else {
            say("info string invalid option: " + key);
        }
    }

    /*
    {
      "責務": { "go": "時間・回数の上限を作り、別スレッドで探索して bestmove を出す" },
      "引数": { "tokens": "go コマンドの語" },
      "副作用": { "engine・worker": "作り直す" }
    }
    */
    void go(const std::vector<std::string>& tokens) {
        finish(true);
        if (!model) {
            say("info string no ModelFile; using an untrained model");
            model = std::make_shared<const DiffusionModel>(DiffusionModelConfig{});
        }
        SearchLimits limits;
        if (const auto time = usi_engine::compute_time_limit_ms(tokens, history.back().side_to_move())) {
            limits.time_limit = std::chrono::milliseconds(*time);
        }
        const bool infinite = std::find(tokens.begin(), tokens.end(), "infinite") != tokens.end();
        for (std::size_t index = 1; index + 1 < tokens.size(); ++index) {
            if (tokens[index] == "nodes") {
                limits.node_limit = parse_count(tokens[index + 1]);
            }
        }
        engine = std::make_unique<DiffuSearchEngine>(model, config);
        stop_requested = false;
        worker = std::thread([this, limits, infinite] {
            std::string best = "resign";
            try {
                const SearchRequest request{history.back(), limits,
                                            SearchHistoryView{std::span<const Position>(history)}};
                const SearchResult result = engine->search(request);
                say("info string " + result.info);
                // 合法手が無い結果は depth が 0 のままなので resign にする
                if (result.depth != 0) {
                    best = move_to_usi(result.best_move);
                }
            } catch (const std::exception& error) {
                say(std::string("info string search error: ") + error.what());
            }
            if (infinite) {
                std::unique_lock<std::mutex> lock(stop_mutex);
                stop_signal.wait(lock, [this] { return stop_requested; });
            }
            say("bestmove " + best);
        });
    }
};

} // namespace

/*
{
  "責務": { "run_usi_session": "USI コマンドを 1 行ずつ処理する" },
  "引数": { "input": "入力", "output": "出力" },
  "戻り値": { "exit_code": "正常終了は 0" }
}
*/
int run_usi_session(std::istream& input, std::ostream& output) {
    UsiSession session{output};
    std::string line;
    while (std::getline(input, line)) {
        std::istringstream stream(line);
        const std::vector<std::string> tokens{std::istream_iterator<std::string>(stream),
                                              std::istream_iterator<std::string>()};
        if (tokens.empty()) {
            continue;
        }
        const std::string& command = tokens[0];
        if (command == "usi") {
            session.say("id name Kadoka DiffuSearch");
            session.say("id author Tomiya");
            session.say("option name ModelFile type filename default <empty>");
            session.say("option name Passes type spin default 4 min 1 max 1024");
            session.say("option name Samples type spin default 1 min 1 max 1024");
            session.say("option name Seed type spin default 1 min 0 max 2147483647");
            session.say("usiok");
        } else if (command == "isready") {
            session.say("readyok");
        } else if (command == "setoption") {
            session.finish(true);
            session.set_option(tokens);
        } else if (command == "position") {
            session.finish(true);
            if (std::optional<std::vector<Position>> history = parse_history(tokens)) {
                session.history = std::move(*history);
            } else {
                session.say("info string invalid position");
            }
        } else if (command == "go") {
            session.go(tokens);
        } else if (command == "stop") {
            session.finish(true);
        } else if (command == "quit") {
            break;
        }
    }
    session.finish(true);
    return 0;
}

} // namespace kadoka::shogi::diffusearch
