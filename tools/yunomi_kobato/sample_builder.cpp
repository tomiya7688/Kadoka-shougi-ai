/*
{
  "責務": { "kadoka_yunomi_sample_builder": "対局記録（平手からの指し手列）から経路つき学習sampleを作り、既存モデルでの経路の利用率を報告する（#57・#58）" },
  "依存": ["kadoka_shogi_yunomi_kobato", "kadoka_shogi_training_sample（書き出し）"]
}
*/

#include "kadoka/ai_package/path_history.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/path_evaluator/path_evaluator.hpp"
#include "kadoka/position.hpp"
#include "kadoka/trainer_v1/trainer_v1.hpp"
#include "kadoka/training_sample/training_sample.hpp"
#include "kadoka/usi.hpp"

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

// 1 局の記録。結果は先手から見た値（1 先手勝ち、-1 後手勝ち、0 引き分け）
struct GameRecord {
    int black_result = 0;
    std::vector<std::string> moves;
};

/*
{
  "責務": { "read_games": "対局記録ファイルを読む。1行は「先手視点の結果 指し手...」" },
  "処理": ["1行ずつ空白で区切る", "先頭を先手視点の結果（1・-1・0）として読む", "残りを指し手の列とする"],
  "引数": { "path": "対局記録ファイル" },
  "戻り値": { "games": "読んだ対局の列" },
  "副作用": { "なし": "" },
  "エラー": { "std::runtime_error": "ファイルを開けない場合、結果が不正な場合" }
}
*/
std::vector<GameRecord> read_games(const std::string& path) {
    std::ifstream in(path);
    if (!in) {
        throw std::runtime_error("対局記録を開けません: " + path);
    }
    std::vector<GameRecord> games;
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream stream(line);
        std::string head;
        if (!(stream >> head)) {
            continue;
        }
        GameRecord game;
        if (head == "1") {
            game.black_result = 1;
        } else if (head == "-1") {
            game.black_result = -1;
        } else if (head == "0") {
            game.black_result = 0;
        } else {
            throw std::runtime_error("結果は 1・-1・0 のいずれかにしてください: " + head);
        }
        std::string move;
        while (stream >> move) {
            game.moves.push_back(move);
        }
        games.push_back(std::move(game));
    }
    return games;
}

/*
{
  "責務": { "build_samples": "1局の指し手から、各局面の経路つき sample を作る" },
  "処理": [
    "平手から指し手を1手ずつ合法性つきで適用する",
    "適用前の局面で、経路・合法手・実際の指し手・手番視点の結果を sample にする",
    "候補の評価値は 0 とする（学習の統計は選んだ手と結果だけを使う）"
  ],
  "引数": { "game": "対局記録" },
  "戻り値": { "samples": "局面ごとの sample の列" },
  "副作用": { "なし": "" },
  "エラー": { "std::runtime_error": "指し手が合法でない場合" }
}
*/
std::vector<kadoka::training_sample::TrainingSample> build_samples(const GameRecord& game) {
    using namespace kadoka::shogi;
    std::vector<kadoka::training_sample::TrainingSample> samples;
    Position position = Position::startpos();
    const std::string initial_sfen = position.to_sfen();
    ai_package::FullMovePathHistory history(initial_sfen);

    for (const std::string& usi : game.moves) {
        const auto move = move_from_usi(position, usi);
        if (!move) {
            throw std::runtime_error("合法でない指し手です: " + usi);
        }
        kadoka::training_sample::TrainingSample sample;
        sample.format_id = std::string(history.format_id());
        sample.position_sfen = position.to_sfen();
        sample.moves_usi = history.moves_usi();
        sample.initial_position_sfen = initial_sfen;
        sample.side_to_move = position.side_to_move() == Color::Black ? "b" : "w";
        for (const Move& legal : generate_legal_moves(position)) {
            sample.candidates.push_back(kadoka::training_sample::Candidate{move_to_usi(legal), 0.0});
        }
        sample.chosen_move = usi;
        // 結果は手番側から見た値にする
        sample.result = position.side_to_move() == Color::Black ? game.black_result : -game.black_result;
        sample.model_id = "selfplay-alphabeta";
        sample.model_version = "1";
        samples.push_back(std::move(sample));

        position = position.after_move(*move);
        history.record(usi, position.to_sfen());
    }
    return samples;
}

} // namespace

/*
{
  "責務": { "main": "対局記録から経路つき sample を書き出し、指定があれば既存モデルで経路の利用率を報告する" },
  "処理": [
    "引数を読む（--games 必須、--out と --model は任意）",
    "対局記録から sample を作る",
    "--out があれば JSON Lines として書き出す（既存の exporter で読み直して確かめる）",
    "--model があれば経路つき・局面のみの統計で、各局面が使われるかを数えて表示する"
  ],
  "引数": { "argc": "引数の数", "argv": "--games FILE [--out FILE] [--model FILE]" },
  "戻り値": { "exit_code": "成功は 0、失敗は 1" },
  "副作用": { "--out": "sample の JSON Lines を書く", "標準出力": "利用率の報告" }
}
*/
int main(int argc, char** argv) {
    std::string games_path;
    std::string out_path;
    std::string model_path;
    for (int i = 1; i + 1 < argc; i += 2) {
        const std::string flag = argv[i];
        if (flag == "--games") {
            games_path = argv[i + 1];
        } else if (flag == "--out") {
            out_path = argv[i + 1];
        } else if (flag == "--model") {
            model_path = argv[i + 1];
        } else {
            std::cerr << "未知の引数です: " << flag << '\n';
            return 1;
        }
    }
    if (games_path.empty()) {
        std::cerr << "usage: kadoka_yunomi_sample_builder --games FILE [--out FILE] [--model FILE]\n";
        return 1;
    }

    try {
        std::vector<kadoka::training_sample::TrainingSample> all;
        for (const GameRecord& game : read_games(games_path)) {
            std::vector<kadoka::training_sample::TrainingSample> samples = build_samples(game);
            all.insert(all.end(), samples.begin(), samples.end());
        }

        if (!out_path.empty()) {
            kadoka::training_sample::export_json_lines(out_path, all);
            std::cout << "written samples: " << all.size() << "\n";
        }

        if (!model_path.empty()) {
            // 経路つきと局面のみの統計を作り、各局面で使われる情報源を数える
            using kadoka::trainer_v1::KeyMode;
            kadoka::trainer_v1::TrainerV1 by_history(KeyMode::history_aware);
            kadoka::trainer_v1::TrainerV1 by_position(KeyMode::position_only);
            kadoka::trainer_v1::add_json_lines(by_history, model_path);
            kadoka::trainer_v1::add_json_lines(by_position, model_path);
            const kadoka::path_evaluator::TrainerModelSource history_source(std::move(by_history));
            const kadoka::path_evaluator::TrainerModelSource position_source(std::move(by_position));

            std::size_t positions = 0;
            std::size_t history_hits = 0;
            std::size_t position_only_hits = 0;
            for (const GameRecord& game : read_games(games_path)) {
                kadoka::shogi::Position position = kadoka::shogi::Position::startpos();
                kadoka::shogi::ai_package::FullMovePathHistory history(position.to_sfen());
                for (const std::string& usi : game.moves) {
                    const auto move = kadoka::shogi::move_from_usi(position, usi);
                    if (!move) {
                        throw std::runtime_error("合法でない指し手です: " + usi);
                    }
                    ++positions;
                    if (history_source.lookup(history)) {
                        ++history_hits;
                    } else if (position_source.lookup(history)) {
                        ++position_only_hits;
                    }
                    position = position.after_move(*move);
                    history.record(usi, position.to_sfen());
                }
            }
            std::cout << "positions: " << positions << "\n";
            std::cout << "history_hits: " << history_hits << "\n";
            std::cout << "position_only_hits: " << position_only_hits << "\n";
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << '\n';
        return 1;
    }
}
