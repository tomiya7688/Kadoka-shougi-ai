/*
{
  "責務": { "kadoka_path_evaluator": "学習sample JSON Lines と経路（初期局面・着手列）から、候補手の順位を表示する実行口（#57）" },
  "依存": ["kadoka_shogi_path_evaluator"]
}
*/

#include "kadoka/ai_package/path_history.hpp"
#include "kadoka/path_evaluator/path_evaluator.hpp"
#include "kadoka/position.hpp"
#include "kadoka/trainer_v1/trainer_v1.hpp"
#include "kadoka/usi.hpp"

#include <cstdio>
#include <exception>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace {

/*
{
  "責務": { "split_words": "空白区切りの文字列を語の一覧にする" },
  "処理": ["空白で区切って語を取り出す"],
  "引数": { "text": "空白区切りの文字列" },
  "戻り値": { "words": "取り出した語（空なら空の一覧）" },
  "副作用": { "なし": "" }
}
*/
std::vector<std::string> split_words(const std::string& text) {
    std::vector<std::string> words;
    std::istringstream stream(text);
    std::string word;
    while (stream >> word) {
        words.push_back(word);
    }
    return words;
}

/*
{
  "責務": { "usage": "使い方を標準エラーへ出す" },
  "処理": ["引数の書式を表示する"],
  "引数": {},
  "戻り値": [],
  "副作用": { "標準エラー": "使い方を書く" }
}
*/
void usage() {
    std::cerr << "usage: kadoka_path_evaluator [--samples <file.jsonl>] [--initial <sfen|startpos>]"
              << " [--moves \"<usi ...>\"] --candidates \"<usi ...>\"\n";
}

} // namespace

/*
{
  "責務": { "main": "学習sampleから履歴付きと局面のみの統計を作り、経路に対する候補手を順位づけて表示する" },
  "処理": [
    "引数を読む",
    "初期局面から着手列を合法性つきで記録する",
    "sample を経路つきと局面のみの学習器へ読み込む",
    "評価器で候補を順位づけして表示する"
  ],
  "引数": { "argc": "引数の数", "argv": "引数（--samples, --initial, --moves, --candidates）" },
  "戻り値": { "exit_code": "成功なら0、不正な入力や失敗なら1" },
  "副作用": { "標準出力": "結果を書く", "標準エラー": "不正な入力の理由を書く" }
}
*/
int main(int argc, char** argv) {
    std::string samples_path;
    std::string initial = "startpos";
    std::string moves_text;
    std::string candidates_text;
    bool has_candidates = false;

    // 引数を組にして読む。値の無い指定は使い方を出して失敗にする
    for (int i = 1; i < argc; ++i) {
        const std::string flag = argv[i];
        if (i + 1 >= argc) {
            usage();
            return 1;
        }
        const std::string value = argv[++i];
        if (flag == "--samples") {
            samples_path = value;
        } else if (flag == "--initial") {
            initial = value;
        } else if (flag == "--moves") {
            moves_text = value;
        } else if (flag == "--candidates") {
            candidates_text = value;
            has_candidates = true;
        } else {
            usage();
            return 1;
        }
    }
    if (!has_candidates) {
        usage();
        return 1;
    }

    try {
        // 初期局面と着手列から経路履歴を作る。着手は合法性を確かめてから記録する
        const std::string initial_sfen =
            initial == "startpos" ? kadoka::shogi::Position::startpos().to_sfen() : initial;
        kadoka::shogi::Position current = kadoka::shogi::Position::from_sfen(initial_sfen);
        auto history = std::make_unique<kadoka::shogi::ai_package::FullMovePathHistory>(initial_sfen);
        for (const std::string& usi : split_words(moves_text)) {
            const auto move = kadoka::shogi::move_from_usi(current, usi);
            if (!move.has_value()) {
                std::cerr << "error: 合法でない着手です: " << usi << "\n";
                return 1;
            }
            current = current.after_move(*move);
            history->record(usi, current.to_sfen());
        }

        // 同じsampleを、経路を使う学習器と局面のみの学習器の両方へ読み込む
        using kadoka::trainer_v1::KeyMode;
        using kadoka::trainer_v1::TrainerV1;
        std::vector<std::unique_ptr<kadoka::path_evaluator::PathFeatureSource>> sources;
        if (!samples_path.empty()) {
            TrainerV1 by_history(KeyMode::history_aware);
            TrainerV1 by_position(KeyMode::position_only);
            kadoka::trainer_v1::add_json_lines(by_history, samples_path);
            kadoka::trainer_v1::add_json_lines(by_position, samples_path);
            sources.push_back(std::make_unique<kadoka::path_evaluator::TrainerModelSource>(std::move(by_history)));
            sources.push_back(std::make_unique<kadoka::path_evaluator::TrainerModelSource>(std::move(by_position)));
        }

        // 候補手を評価して順位を表示する。モデルが無ければ入力順になる
        const kadoka::path_evaluator::PathAwareEvaluator evaluator(std::move(sources));
        const std::vector<std::string> candidates = split_words(candidates_text);
        const kadoka::path_evaluator::EvaluationResult result = evaluator.evaluate(*history, candidates);

        std::cout << "source: " << result.source << "\n";
        std::cout << "rank\tmove\tscore\n";
        std::size_t rank = 1;
        for (const auto& ranked : result.ranked) {
            char score[64];
            std::snprintf(score, sizeof(score), "%.6f", ranked.score);
            std::cout << rank++ << "\t" << ranked.move_usi << "\t" << score << "\n";
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << "\n";
        return 1;
    }
}
