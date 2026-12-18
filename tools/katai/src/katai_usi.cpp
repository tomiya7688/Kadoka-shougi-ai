#include "kadoka/katai/katai_usi.hpp"

#include "kadoka/alpha_beta/evaluation_terms.hpp"
#include "kadoka/katai/katai_selector.hpp"
#include "kadoka/position.hpp"
#include "kadoka/usi.hpp"

#include <charconv>
#include <cstdint>
#include <iostream>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace kadoka::katai {

namespace {

// {
//   責務: [split_tokens: 1行の USI コマンドを空白で区切った語の列にする],
//   処理: [1: 空白で区切る] [2: 空の語は含めない],
//   引数: [line: 標準入力から読んだ1行],
//   戻り値: [tokens: 語の列。空行なら空],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<std::string> split_tokens(const std::string& line) {
    std::istringstream stream(line);
    std::vector<std::string> tokens;
    std::string token;
    while (stream >> token)
        tokens.push_back(token);
    return tokens;
}

// {
//   責務: [parse_positive: 語を1以上の整数として読む],
//   処理: [1: 数字だけか確かめる] [2: 整数に直す] [3: 1以上か確かめる],
//   引数: [text: 読む語],
//   戻り値: [value: 読んだ値。不正なら nullopt],
//   副作用: [なし],
//   エラー: [なし]
// }
std::optional<std::int64_t> parse_positive(const std::string& text) {
    std::int64_t value = 0;
    const char* begin = text.data();
    const char* end = text.data() + text.size();
    const auto [ptr, ec] = std::from_chars(begin, end, value);
    if (ec != std::errc() || ptr != end || value < 1)
        return std::nullopt;
    return value;
}

// {
//   責務: [build_position: position コマンドの語から局面を作る],
//   処理: [1: startpos か sfen を読む] [2: moves の後の指し手を順に指す] [3: 指せない手があれば例外],
//   引数: [tokens: position コマンドの語（先頭は position）],
//   戻り値: [position: 作った局面],
//   副作用: [なし],
//   エラー: [形式や指し手が不正なら std::invalid_argument]
// }
shogi::Position build_position(const std::vector<std::string>& tokens) {
    if (tokens.size() < 2)
        throw std::invalid_argument("position needs startpos or sfen");
    std::size_t index = 2;
    shogi::Position position = shogi::Position::startpos();
    if (tokens[1] == "sfen") {
        std::string sfen;
        while (index < tokens.size() && tokens[index] != "moves") {
            if (!sfen.empty())
                sfen += ' ';
            sfen += tokens[index];
            ++index;
        }
        if (sfen.empty())
            throw std::invalid_argument("position sfen is empty");
        position = shogi::Position::from_sfen(sfen);
    } else if (tokens[1] != "startpos") {
        throw std::invalid_argument("position must be startpos or sfen");
    }
    if (index < tokens.size() && tokens[index] == "moves") {
        for (std::size_t i = index + 1; i < tokens.size(); ++i) {
            const std::optional<shogi::Move> move = shogi::move_from_usi(position, tokens[i]);
            if (!move.has_value())
                throw std::invalid_argument("illegal move in position: " + tokens[i]);
            position = position.after_move(*move);
        }
    }
    return position;
}

} // namespace

// {
//   責務: [run_usi_session: USI のコマンド列を読み、応答を書き出す（quit まで）],
//   処理: [1: 評価関数を作る] [2: 行ごとにコマンドを処理する] [3: go で選択して bestmove を返す] [4: quit で終える],
//   引数: [in: 入力（USI コマンドの列）] [out: 出力（応答）] [base: 既定の選択設定（setoption で変わる）],
//   戻り値: [status: 正常終了なら0],
//   副作用: [in から読み、out へ書く],
//   エラー: [不正なコマンドは info string で報告し、セッションは続ける]
// }
int run_usi_session(std::istream& in, std::ostream& out, const KataiConfig& base) {
    // 評価関数は既存の USI エンジンと同じ既定の重み付き和を使う。
    const std::unique_ptr<alpha_beta::WeightedEvaluator> evaluator =
        alpha_beta::make_evaluator_from_spec(alpha_beta::kDefaultEvalSpec);
    KataiConfig config = base;
    shogi::Position position = shogi::Position::startpos();

    std::string line;
    while (std::getline(in, line)) {
        const std::vector<std::string> tokens = split_tokens(line);
        if (tokens.empty())
            continue;
        const std::string& command = tokens.front();

        if (command == "usi") {
            out << "id name katai\n";
            out << "id author Tomiya\n";
            out << "option name Depth type spin default " << config.depth << " min 1 max 8\n";
            out << "option name NodeLimit type spin default " << config.node_limit << " min 1 max 100000000\n";
            out << "option name RandomSeed type string default none\n";
            out << "usiok\n";
        } else if (command == "isready") {
            out << "readyok\n";
        } else if (command == "usinewgame") {
            position = shogi::Position::startpos();
        } else if (command == "setoption") {
            // 形式は setoption name <名前> value <値>。
            if (tokens.size() >= 5 && tokens[1] == "name" && tokens[3] == "value" && tokens[2] == "RandomSeed") {
                // 抽選の seed。none で抽選を止め、整数で抽選を有効にする（0 も有効）。
                if (tokens[4] == "none") {
                    config.random_seed.reset();
                } else {
                    std::uint64_t seed = 0;
                    const char* end = tokens[4].data() + tokens[4].size();
                    const auto [ptr, ec] = std::from_chars(tokens[4].data(), end, seed);
                    if (ec != std::errc() || ptr != end)
                        out << "info string error invalid RandomSeed value\n";
                    else
                        config.random_seed = seed;
                }
            } else if (tokens.size() >= 5 && tokens[1] == "name" && tokens[3] == "value") {
                const std::optional<std::int64_t> value = parse_positive(tokens[4]);
                if (!value.has_value()) {
                    out << "info string error invalid option value\n";
                } else if (tokens[2] == "Depth" && *value <= 8) {
                    config.depth = static_cast<int>(*value);
                } else if (tokens[2] == "NodeLimit") {
                    config.node_limit = *value;
                } else {
                    out << "info string error unknown option " << tokens[2] << "\n";
                }
            }
        } else if (command == "position") {
            try {
                position = build_position(tokens);
            } catch (const std::exception& error) {
                out << "info string error " << error.what() << "\n";
            }
        } else if (command == "go") {
            KataiConfig search_config = config;
            for (std::size_t i = 1; i + 1 < tokens.size(); ++i) {
                const std::optional<std::int64_t> value = parse_positive(tokens[i + 1]);
                if (tokens[i] == "depth" && value.has_value() && *value <= 8)
                    search_config.depth = static_cast<int>(*value);
                else if (tokens[i] == "nodes" && value.has_value())
                    search_config.node_limit = *value;
            }
            const KataiDecision decision = choose_move(position, *evaluator, search_config);
            out << "info string reason " << decision.reason << " safe_count " << decision.safe_count << " candidates "
                << decision.candidates.size() << "\n";
            if (decision.move.has_value())
                out << "bestmove " << shogi::move_to_usi(*decision.move) << "\n";
            else
                out << "bestmove resign\n";
        } else if (command == "stop") {
            // 探索は go の中で完結するので、停止は何もしない。
        } else if (command == "quit") {
            break;
        }
        out << std::flush;
    }
    return 0;
}

} // namespace kadoka::katai
