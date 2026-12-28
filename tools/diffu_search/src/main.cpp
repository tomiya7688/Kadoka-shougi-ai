#include "go_time.hpp"
#include "kadoka/diffu_search/experiment.hpp"
#include "kadoka/usi.hpp"

#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <sstream>
#include <thread>

namespace {

using kadoka::diffu_search::Denoiser;
using kadoka::diffu_search::DiffuSearchEngine;
using kadoka::shogi::Position;

/*
{ "責務": { "train": "棋譜ファイルの train 区分でモデルを学習して保存する（既存モデルがあれば追加学習）" },
  "処理": ["実対局・読み筋を読み、train 区分だけを例にする", "指定回数学習して保存する"],
  "引数": { "records": "棋譜ファイル", "model_path": "読込・保存先", "epochs": "回数" },
  "戻り値": { "code": "成功は0" }, "エラー": { "std::exception": "読込・形式の失敗" } }
*/
int train(const std::string& records, const std::string& model_path, int epochs) {
    std::ifstream input(records);
    if (!input)
        throw std::runtime_error("棋譜を開けません: " + records);
    std::ifstream existing(model_path);
    Denoiser model = existing ? Denoiser::load(existing) : Denoiser({});
    std::vector<kadoka::diffu_search::Example> examples;
    for (const auto& record : kadoka::diffu_search::read_records(input)) {
        if (kadoka::diffu_search::split_of(record.id) != kadoka::diffu_search::Split::train)
            continue;
        const auto more = kadoka::diffu_search::make_examples(model.config().spec, record);
        examples.insert(examples.end(), more.begin(), more.end());
    }
    std::mt19937_64 rng(model.config().seed);
    for (int epoch = 0; epoch < epochs; ++epoch) {
        std::cout << "epoch " << epoch + 1 << " loss " << model.train_epoch(examples, rng) << '\n';
    }
    std::ofstream output(model_path);
    model.save(output);
    if (!output.flush())
        throw std::runtime_error("モデルを保存できません: " + model_path);
    return 0;
}

/*
{ "責務": { "run_usi": "USI で対局する。探索は別スレッドで行い、stop で取り消せる" },
  "処理": ["ModelPath を読む（未指定は未学習の初期モデル）", "position は履歴を保つ", "go は時間を配分して探索する"],
  "引数": {}, "戻り値": { "code": "0" } }
*/
int run_usi() {
    std::unique_ptr<DiffuSearchEngine> engine;
    std::vector<Position> line{Position::startpos()};
    std::string model_path;
    std::atomic<bool> cancel{false};
    std::thread worker;
    const auto finish = [&] {
        if (worker.joinable())
            worker.join();
    };
    for (std::string text; std::getline(std::cin, text);) {
        std::istringstream stream(text);
        const std::vector<std::string> words{std::istream_iterator<std::string>(stream), {}};
        if (words.empty())
            continue;
        if (words[0] == "usi") {
            std::cout << "id name 誰も知らないせかい\nid author Tomiya\n"
                         "option name ModelPath type filename default <empty>\nusiok\n"
                      << std::flush;
        } else if (words[0] == "isready") {
            finish();
            try {
                std::ifstream input(model_path);
                if (!model_path.empty() && !input)
                    throw std::runtime_error("モデルを開けません");
                engine = std::make_unique<DiffuSearchEngine>(model_path.empty() ? Denoiser({}) : Denoiser::load(input),
                                                             kadoka::diffu_search::InferenceConfig{});
                engine->set_cancel(&cancel);
                std::cout << "readyok\n" << std::flush;
            } catch (const std::exception& error) {
                std::cout << "info string " << error.what() << '\n' << std::flush;
            }
        } else if (words[0] == "setoption" && words.size() >= 5 && words[2] == "ModelPath") {
            model_path = text.substr(text.find(" value ") + 7);
        } else if (words[0] == "position" && words.size() >= 2) {
            finish();
            try {
                std::size_t at = 2;
                std::vector<Position> next{Position::startpos()};
                if (words[1] == "sfen" && words.size() >= 6) {
                    next = {Position::from_sfen(words[2] + ' ' + words[3] + ' ' + words[4] + ' ' + words[5])};
                    at = 6;
                }
                for (std::size_t i = at + 1; i < words.size(); ++i) {
                    const auto move = kadoka::shogi::move_from_usi(next.back(), words[i]);
                    if (!move)
                        throw std::invalid_argument("合法でない手です: " + words[i]);
                    next.push_back(next.back().after_move(*move));
                }
                line = std::move(next);
            } catch (const std::exception& error) {
                std::cout << "info string " << error.what() << '\n' << std::flush;
            }
        } else if (words[0] == "go") {
            finish();
            if (!engine) {
                std::cout << "bestmove resign\n" << std::flush;
                continue;
            }
            cancel = false;
            kadoka::shogi::SearchLimits limits;
            if (const auto ms = kadoka::usi_engine::compute_time_limit_ms(words, line.back().side_to_move())) {
                limits.time_limit = std::chrono::milliseconds(*ms);
            }
            worker = std::thread([&engine, line, limits] {
                const auto result = engine->search(kadoka::shogi::SearchRequest{line.back(), limits, {line}});
                std::cout << "info string " << result.info << "\nbestmove "
                          << (result.action == kadoka::shogi::EngineAction::Move
                                  ? kadoka::shogi::move_to_usi(result.best_move)
                                  : std::string("resign"))
                          << '\n'
                          << std::flush;
            });
        } else if (words[0] == "stop") {
            cancel = true;
            finish();
        } else if (words[0] == "quit") {
            break;
        }
    }
    cancel = true;
    finish();
    return 0;
}

} // namespace

/*
{ "責務": { "main": "引数なしは USI、train 指定は学習を行う" }, "処理": ["引数で分岐する"],
  "引数": { "argc・argv": "train <棋譜> <モデル> <回数>" }, "戻り値": { "code": "成功は0、失敗は1" } }
*/
int main(int argc, char** argv) {
    try {
        if (argc == 5 && std::string(argv[1]) == "train")
            return train(argv[2], argv[3], std::stoi(argv[4]));
        if (argc != 1) {
            std::cerr << "usage: kadoka_diffu_search [train <records> <model> <epochs>]\n";
            return 1;
        }
        return run_usi();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
