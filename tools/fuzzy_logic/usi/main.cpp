// {
//   責務: [長老ピヨルのUSI実行ファイル。usi・isready・position・go・quit を処理する（#440）],
//   依存: [kadoka_shogi_elder_piyoru, tools/usi_engine/go_time.hpp]
// }

#include "go_time.hpp"
#include "kadoka/fuzzy/piyoru.hpp"
#include "kadoka/usi.hpp"

#include <exception>
#include <iostream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

namespace {

using kadoka::shogi::Position;

// 時間指定も node 指定も無い go で使う探索の深さ（暫定、#440）。
constexpr int kDepth = 3;

// {
//   責務: [parse_position: position コマンドから局面を作る],
//   引数: [tokens: コマンドの語] [position: 成功時だけ書き換える局面],
//   戻り値: [なし],
//   エラー: [不正な形式・不正な手は無視し、直前の局面を保つ]
// }
void parse_position(const std::vector<std::string>& tokens, Position& position) {
    std::size_t index = 2;
    Position current = Position::startpos();
    if (tokens.size() >= 6 && tokens[1] == "sfen") {
        current = Position::from_sfen(tokens[2] + ' ' + tokens[3] + ' ' + tokens[4] + ' ' + tokens[5]);
        index = 6;
    } else if (tokens.size() < 2 || tokens[1] != "startpos") {
        return;
    }
    if (index < tokens.size()) {
        if (tokens[index] != "moves") {
            return;
        }
        for (++index; index < tokens.size(); ++index) {
            const auto move = kadoka::shogi::move_from_usi(current, tokens[index]);
            if (!move) {
                return;
            }
            current = current.after_move(*move);
        }
    }
    position = current;
}

} // namespace

// {
//   責務: [main: 標準入力のUSIコマンドを順に処理する],
//   引数: [なし],
//   戻り値: [0]
// }
int main() {
    namespace piyoru = kadoka::fuzzy::piyoru;
    piyoru::PiyoruOptions options;
    options.depth = kDepth;
    piyoru::PiyoruEngine engine(options, piyoru::initial_rule_set());
    Position position = Position::startpos();
    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream stream(line);
        const std::vector<std::string> tokens{std::istream_iterator<std::string>(stream),
                                              std::istream_iterator<std::string>()};
        if (tokens.empty()) {
            continue;
        }
        if (tokens[0] == "usi") {
            std::cout << "id name Kadoka Elder Piyoru\nid author Tomiya\nusiok\n" << std::flush;
        } else if (tokens[0] == "isready") {
            std::cout << "readyok\n" << std::flush;
        } else if (tokens[0] == "quit") {
            break;
        } else if (tokens[0] == "position") {
            try {
                parse_position(tokens, position);
            } catch (const std::exception& error) {
                std::cerr << "position が不正です: " << error.what() << '\n';
            }
        } else if (tokens[0] == "go") {
            std::string best = "resign";
            try {
                kadoka::shogi::SearchLimits limits;
                if (const auto ms = kadoka::usi_engine::compute_time_limit_ms(tokens, position.side_to_move())) {
                    limits.time_limit = std::chrono::milliseconds(*ms);
                }
                if (const auto nodes = kadoka::usi_engine::read_go_value(tokens, "nodes")) {
                    limits.node_limit = static_cast<std::uint64_t>(*nodes);
                }
                const auto result = engine.search(position, limits);
                if (result.action == kadoka::shogi::EngineAction::Move) {
                    best = kadoka::shogi::move_to_usi(result.best_move);
                }
            } catch (const std::exception& error) {
                std::cerr << "着手の生成に失敗しました: " << error.what() << '\n';
            }
            std::cout << "bestmove " << best << '\n' << std::flush;
        }
    }
    return 0;
}
