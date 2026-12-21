#include "kadoka/official/hooks.hpp"

#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

/*
{
  "責務": {
    "parse_count_option": "非負の整数オプションを解釈し、負の値を拒否する"
  },
  "処理": [
    "先頭の空白を飛ばした最初の文字が '-' なら invalid_argument を送出する",
    "std::stoull で整数へ変換する"
  ],
  "引数": {
    "name": "オプション名（エラー表示用）",
    "value": "オプションの文字列"
  },
  "戻り値": {
    "count": "変換した非負の整数"
  },
  "エラー": {
    "std::invalid_argument": "負の値、または整数に変換できない場合"
  }
}
*/
std::uint64_t parse_count_option(const std::string& name, const std::string& value) {
    const auto first = value.find_first_not_of(" \t");
    if (first != std::string::npos && value[first] == '-') {
        throw std::invalid_argument(name + " must not be negative");
    }
    return std::stoull(value);
}

/*
{
  "責務": {
    "usage": "コマンドの使い方を標準エラーへ表示する"
  },
  "処理": [
    "必須の引数と任意の引数を列挙する"
  ],
  "副作用": [
    "標準エラーへ文字列を書く"
  ]
}
*/
void usage() {
    std::cerr << "usage: kadoka_official_generation --state PATH --decision PATH --checkpoint-dir DIR\n"
                 "       --champion-id ID --champion-version VERSION [--generation N]\n"
                 "       [--min-games-champion N] [--min-games-candidate N] [--min-score-rate R]\n"
                 "       [--min-rating-margin X]\n"
                 "exit: 0 = completed, 1 = failed (stage recorded in state), 2 = usage or config error\n";
}

/*
{
  "責務": {
    "stage_name": "段階を表示用の名前へ変換する"
  },
  "引数": {
    "stage": "段階"
  },
  "戻り値": {
    "name": "表示用の段階名"
  }
}
*/
std::string stage_name(kadoka::official::GenerationStage stage) {
    using kadoka::official::GenerationStage;
    switch (stage) {
    case GenerationStage::selfplay:
        return "selfplay";
    case GenerationStage::train:
        return "train";
    case GenerationStage::candidate:
        return "candidate";
    case GenerationStage::evaluate:
        return "evaluate";
    case GenerationStage::gate:
        return "gate";
    case GenerationStage::promote:
        return "promote";
    case GenerationStage::finished:
        return "finished";
    }
    return "unknown";
}

/*
{
  "責務": {
    "parse_options": "--key value 形式の引数を名前から値への対応へ変換する"
  },
  "処理": [
    "先頭の --key の後ろに値があることを確かめる",
    "同じ名前が2回現れたら使用法の誤りとして拒否する"
  ],
  "引数": {
    "argc・argv": "コマンドライン引数"
  },
  "戻り値": {
    "options": "名前から値への対応"
  },
  "エラー": {
    "std::invalid_argument": "値が無い、名前が不正、または重複している場合"
  }
}
*/
std::map<std::string, std::string> parse_options(int argc, char** argv) {
    std::map<std::string, std::string> options;
    for (int i = 1; i < argc; i += 2) {
        const std::string key = argv[i];
        if (key.rfind("--", 0) != 0 || i + 1 >= argc) {
            throw std::invalid_argument("invalid option: " + key);
        }
        if (options.contains(key)) {
            throw std::invalid_argument("duplicated option: " + key);
        }
        options[key] = argv[i + 1];
    }
    return options;
}

} // namespace

/*
{
  "責務": {
    "main": "1世代の公式モデル更新を1回実行するCLIの入口"
  },
  "処理": [
    "引数から保存先・公式モデル・閾値を組み立てる",
    "学習はtrainer_v1のhookを接続し、selfplay・evaluateは未接続のhookを置く",
    "Runner を1回実行し、完了なら0、失敗なら1を返す"
  ],
  "引数": {
    "argc・argv": "コマンドライン引数"
  },
  "戻り値": {
    "exit_code": "0 は完了、1 は段階の失敗、2 は引数や設定の誤り"
  },
  "副作用": [
    "state・decision・checkpoint-dir へ保存する"
  ],
  "補足": "selfplay・evaluate は Issue #69 で未接続のため、現状は selfplay 段階で失敗として状態に残る。"
}
*/
int main(int argc, char** argv) {
    std::map<std::string, std::string> options;
    try {
        options = parse_options(argc, argv);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        usage();
        return 2;
    }

    const std::vector<std::string> required{"--state", "--decision", "--checkpoint-dir", "--champion-id",
                                            "--champion-version"};
    for (const auto& name : required) {
        if (!options.contains(name)) {
            std::cerr << "missing option: " << name << '\n';
            usage();
            return 2;
        }
    }

    try {
        kadoka::official::RunnerConfig config;
        config.state_path = options.at("--state");
        config.decision_path = options.at("--decision");
        config.generation =
            options.contains("--generation") ? parse_count_option("--generation", options.at("--generation")) : 1;
        config.initial_champion.id = options.at("--champion-id");
        config.initial_champion.version = options.at("--champion-version");
        if (options.contains("--min-games-champion")) {
            config.thresholds.min_games_champion =
                parse_count_option("--min-games-champion", options.at("--min-games-champion"));
        }
        if (options.contains("--min-games-candidate")) {
            config.thresholds.min_games_candidate =
                parse_count_option("--min-games-candidate", options.at("--min-games-candidate"));
        }
        if (options.contains("--min-score-rate")) {
            config.thresholds.min_score_rate = std::stod(options.at("--min-score-rate"));
        }
        if (options.contains("--min-rating-margin")) {
            config.thresholds.min_rating_margin = std::stod(options.at("--min-rating-margin"));
        }

        kadoka::official::RunnerHooks hooks;
        // selfplay・evaluate は Issue #69 で未接続。呼ばれると失敗として状態に残る。
        hooks.selfplay = kadoka::official::make_unconnected_selfplay_hook();
        hooks.train = kadoka::official::make_trainer_v1_train_hook(options.at("--checkpoint-dir"));
        hooks.evaluate = kadoka::official::make_unconnected_evaluate_hook();

        kadoka::official::OneGenerationRunner runner(config, hooks);
        const kadoka::official::GenerationState state = runner.run();

        std::cout << "generation=" << state.generation << " stage=" << stage_name(state.next_stage) << '\n';
        if (state.status == kadoka::official::GenerationStatus::completed) {
            std::cout << "status=completed\n";
            return 0;
        }
        std::cout << "status=failed error_stage=" << state.error_stage << " error=" << state.error_message << '\n';
        return 1;
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << '\n';
        return 2;
    }
}
