#include "kadoka/diffusearch/usi_session.hpp"

#include "go_time.hpp"
#include "kadoka/diffusearch/lifecycle.hpp"
#include "kadoka/usi.hpp"

#include <istream>
#include <iterator>
#include <memory>
#include <mutex>
#include <ostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace kadoka::shogi::diffusearch {

namespace {

/*
{
  "責務": { "parse_position": "position コマンドから履歴（開始局面から現局面まで）を作る" },
  "引数": { "tokens": "コマンドの語", "history": "成功時だけ置き換える" },
  "戻り値": { "ok": "作れたら true" }
}
*/
bool parse_position(const std::vector<std::string>& tokens, std::vector<Position>& history) {
    std::size_t index = 2;
    std::vector<Position> built;
    if (tokens.size() >= 2 && tokens[1] == "startpos") {
        built.push_back(Position::startpos());
    } else if (tokens.size() >= 2 && tokens[1] == "sfen") {
        std::string sfen;
        for (; index < tokens.size() && tokens[index] != "moves"; ++index) {
            sfen += (sfen.empty() ? "" : " ") + tokens[index];
        }
        try {
            built.push_back(Position::from_sfen(sfen));
        } catch (const std::exception&) {
            return false;
        }
    } else {
        return false;
    }
    if (index < tokens.size()) {
        if (tokens[index] != "moves") {
            return false;
        }
        for (++index; index < tokens.size(); ++index) {
            const std::optional<Move> move = move_from_usi(built.back(), tokens[index]);
            if (!move) {
                return false;
            }
            built.push_back(built.back().after_move(*move));
        }
    }
    history = std::move(built);
    return true;
}

} // namespace

/*
{
  "責務": { "run_usi_session": "USI の 1 セッションを処理する" },
  "引数": { "in": "入力", "out": "出力" }
}
*/
void run_usi_session(std::istream& in, std::ostream& out) {
    std::vector<Position> history{Position::startpos()};
    InferenceConfig config;
    std::shared_ptr<const DiffusionModel> model;
    std::unique_ptr<DiffuSearchEngine> engine;
    std::thread worker;
    std::mutex output;
    const auto say = [&](const std::string& line) {
        const std::lock_guard<std::mutex> lock(output);
        out << line << '\n' << std::flush;
    };
    // 実行中の探索を待つ。cancel が true なら先に中断を要求する
    const auto finish = [&](bool cancel) {
        if (cancel && engine) {
            engine->request_cancel();
        }
        if (worker.joinable()) {
            worker.join();
        }
    };
    const auto prepare = [&] {
        if (!model) {
            say("info string untrained default model (set ModelPackage)");
            model = std::make_shared<const DiffusionModel>();
        }
        if (!engine) {
            engine = std::make_unique<DiffuSearchEngine>(model, config);
        }
    };
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream stream(line);
        const std::vector<std::string> tokens{std::istream_iterator<std::string>(stream),
                                              std::istream_iterator<std::string>()};
        if (tokens.empty()) {
            continue;
        }
        const std::string& command = tokens[0];
        if (command == "usi") {
            say("id name DareMoShiranaiSekai");
            say("id author Tomiya");
            say("option name ModelPackage type string default <empty>");
            say("option name Passes type spin default 4 min 1 max 64");
            say("option name Samples type spin default 1 min 1 max 64");
            say("option name Seed type spin default 1 min 0 max 2147483647");
            say("usiok");
        } else if (command == "isready") {
            finish(false);
            prepare();
            say("readyok");
        } else if (command == "setoption" && tokens.size() >= 5 && tokens[1] == "name" && tokens[3] == "value") {
            finish(false);
            try {
                if (tokens[2] == "ModelPackage") {
                    // パスは空白を含みうるので value 以降の全体を使う
                    std::string path = tokens[4];
                    for (std::size_t i = 5; i < tokens.size(); ++i) {
                        path += " " + tokens[i];
                    }
                    model = std::make_shared<const DiffusionModel>(load_model_package(path));
                } else {
                    const unsigned long value = std::stoul(tokens[4]);
                    if (tokens[2] == "Seed") {
                        config.seed = value;
                    } else if ((tokens[2] == "Passes" || tokens[2] == "Samples") && value >= 1 && value <= 64) {
                        (tokens[2] == "Passes" ? config.passes : config.samples) = static_cast<std::uint32_t>(value);
                    } else {
                        say("info string ignored option " + tokens[2]);
                    }
                }
                engine.reset();
            } catch (const std::exception& error) {
                say(std::string("info string setoption error: ") + error.what());
            }
        } else if (command == "position") {
            finish(false);
            if (!parse_position(tokens, history)) {
                say("info string invalid position ignored");
            }
        } else if (command == "go") {
            finish(false);
            if (tokens.size() > 1 && tokens[1] == "mate") {
                say("checkmate notimplemented");
                continue;
            }
            prepare();
            engine->clear_cancel();
            SearchLimits limits;
            if (const auto time = usi_engine::compute_time_limit_ms(tokens, history.back().side_to_move())) {
                limits.time_limit = std::chrono::milliseconds(*time);
            }
            for (std::size_t i = 1; i + 1 < tokens.size(); ++i) {
                if (tokens[i] == "nodes") {
                    std::istringstream number(tokens[i + 1]);
                    std::uint64_t nodes = 0;
                    if (number >> nodes) {
                        limits.node_limit = nodes;
                    }
                }
            }
            worker = std::thread([&, limits, positions = history] {
                std::string best = "resign";
                try {
                    const DenoiseOutcome outcome = engine->search_with_outcome(SearchRequest{
                        positions.back(), limits, SearchHistoryView{std::span<const Position>(positions)}});
                    if (!outcome.legal_moves.empty()) {
                        best = move_to_usi(outcome.legal_moves[outcome.best_index]);
                    }
                    say("info nodes " + std::to_string(outcome.passes_done) + " string stop=" + outcome.stop);
                } catch (const std::exception& error) {
                    say(std::string("info string search error: ") + error.what());
                }
                say("bestmove " + best);
            });
        } else if (command == "stop") {
            finish(true);
        } else if (command == "quit") {
            finish(true);
            return;
        }
    }
    finish(false);
}

} // namespace kadoka::shogi::diffusearch
