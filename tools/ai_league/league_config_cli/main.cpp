#include "kadoka/league/league_config.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <map>
#include <random>
#include <set>
#include <string>
#include <vector>

namespace {

using namespace kadoka;

// {
//   責務: [RandomEngine: 一定の割合で不正な手を返すランダムAI（学習初期AIの代わり）]
// }
class RandomEngine final : public shogi::Engine {
  public:
    // {
    //   責務: [RandomEngine: 乱数の種と不正な出力の割合を受け取る]
    //   引数: [seed: 乱数の種] [illegal_percent: 不正な手を返す百分率]
    // }
    RandomEngine(std::uint64_t seed, unsigned illegal_percent) : random_(seed), illegal_percent_(illegal_percent) {}

    // {
    //   責務: [name: Engine名を返す]
    //   戻り値: [固定の名前]
    // }
    [[nodiscard]] std::string name() const override {
        return "random";
    }

    // {
    //   責務: [search: 合法手を無作為に選ぶ。指定の割合では不正な手を返す]
    //   引数: [position: 現局面] [limits: 使わない]
    //   戻り値: [選んだ手]
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position, const shogi::SearchLimits&) override {
        shogi::SearchResult result;
        const auto moves = shogi::generate_legal_moves(position);
        if (random_() % 100 < illegal_percent_ || moves.empty())
            result.best_move = shogi::Move{shogi::Square{5, 5}, shogi::Square{5, 5}, shogi::PieceType::None, false};
        else
            result.best_move = moves[random_() % moves.size()];
        return result;
    }

  private:
    std::mt19937_64 random_;
    unsigned illegal_percent_;
};

// {
//   責務: [EvasiveEngine: 王手を避け、未出現の局面を選ぶ長期戦AI。実物の長期戦AIの仮の代役（#548）]
// }
class EvasiveEngine final : public shogi::Engine {
  public:
    // {
    //   責務: [EvasiveEngine: 乱数の種を受け取る]
    //   引数: [seed: 乱数の種]
    // }
    explicit EvasiveEngine(std::uint64_t seed) : random_(seed) {}

    // {
    //   責務: [name: Engine名を返す]
    //   戻り値: [固定の名前]
    // }
    [[nodiscard]] std::string name() const override {
        return "evasive";
    }

    // {
    //   責務: [search: 駒を取らず、自分が過去に作っていない局面になる手を優先する]
    //   引数: [position: 現局面] [limits: 使わない]
    //   戻り値: [選んだ手]
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position, const shogi::SearchLimits&) override {
        auto moves = shogi::generate_legal_moves(position);
        std::shuffle(moves.begin(), moves.end(), random_);
        shogi::SearchResult result;
        result.best_move = moves.front();
        for (const bool allow_capture : {false, true}) {
            for (const shogi::Move& move : moves) {
                if (!allow_capture && position.at(move.to).type != shogi::PieceType::None)
                    continue;
                const std::string sfen = position.after_move(move).to_sfen();
                if (seen_.insert(sfen.substr(0, sfen.rfind(' '))).second) {
                    result.best_move = move;
                    return result;
                }
            }
        }
        return result;
    }

  private:
    std::mt19937_64 random_;
    std::set<std::string> seen_;
};

// {
//   責務: [compare: AIの組と上限の組ごとに、打切り率と学習局面の分布を表にして出す]
//   引数: [games: 1条件の対局数] [seed: 乱数の種]
//   戻り値: []
// }
void compare(unsigned games, std::uint64_t seed) {
    league::LeagueConfig bounded = league::benchmark_league_config();
    league::LeagueConfig unlimited = league::official_league_config();
    unlimited.time_control.reset(); // 思考時間の違いを除き、上限の影響だけを比べる
    std::cout << "pair\tconfig\tgames\ttruncated\tplies_mean\tplies_max\tpos_1_100\tpos_101_300\tpos_301_\n";
    for (const std::string pair : {"random", "beginner", "evasive"}) {
        for (const auto& [label, config] : {std::pair{"benchmark", bounded}, std::pair{"unlimited", unlimited}}) {
            unsigned truncated = 0;
            std::size_t total = 0, longest = 0, early = 0, middle = 0, late = 0;
            for (unsigned game = 0; game < games; ++game) {
                RandomEngine random_black(seed + 2 * game, pair == "beginner" ? 30 : 0);
                RandomEngine random_white(seed + 2 * game + 1, pair == "beginner" ? 30 : 0);
                EvasiveEngine evasive_black(seed + 2 * game);
                EvasiveEngine evasive_white(seed + 2 * game + 1);
                shogi::Engine& black = pair == "evasive" ? static_cast<shogi::Engine&>(evasive_black) : random_black;
                shogi::Engine& white = pair == "evasive" ? static_cast<shogi::Engine&>(evasive_white) : random_white;
                const auto result = shogi::runtime::run_headless_match(black, white, shogi::Position::startpos(),
                                                                       league::to_match_limits(config));
                const auto reason = result.outcome.reason;
                if (reason == shogi::runtime::GameEndReason::PlyLimit ||
                    reason == shogi::runtime::GameEndReason::EngineAttemptLimit)
                    ++truncated;
                const std::size_t plies = result.accepted_moves.size();
                total += plies;
                longest = std::max(longest, plies);
                early += std::min<std::size_t>(plies, 100);
                middle += plies > 100 ? std::min<std::size_t>(plies, 300) - 100 : 0;
                late += plies > 300 ? plies - 300 : 0;
            }
            std::cout << pair << '\t' << label << '\t' << games << '\t' << truncated << '\t' << total / games << '\t'
                      << longest << '\t' << early << '\t' << middle << '\t' << late << '\n';
        }
    }
}

} // namespace

// {
//   責務: [main: show で規則の実効値を表示し、compare で打切り率を比べる]
//   引数: [argc: 引数の数] [argv: show <file> または compare [games] [seed]]
//   戻り値: [0は成功、1は設定の誤り、2は使い方の誤り]
// }
int main(int argc, char** argv) {
    const std::string command = argc > 1 ? argv[1] : "";
    try {
        if (command == "show" && argc == 3) {
            const league::LeagueConfig config = league::load_league_config(argv[2]);
            std::cout << league::describe_league_config(config) << '\n' << league::league_config_hash(config) << '\n';
            return 0;
        }
        if (command == "compare" && argc <= 4) {
            const unsigned long games = argc > 2 ? std::strtoul(argv[2], nullptr, 10) : 20;
            if (games > 0) {
                compare(static_cast<unsigned>(games), argc > 3 ? std::strtoull(argv[3], nullptr, 10) : 1);
                return 0;
            }
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cerr << "usage: kadoka_league_config show <file> | compare [games>0] [seed]\n";
    return 2;
}
