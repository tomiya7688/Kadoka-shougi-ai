/* {"責務": "小規模ゲームで探索方式を同じ回数上限で比較し、全探索正解と照合した表を出力する（Issue #436）"} */
#include "kadoka/proof_number/search.hpp"
#include "kadoka/proof_number/small_games.hpp"

#include <iostream>

/* {"責務": "main: 局面の集合を方式ごとに解き、確定数、誤証明数、正着数、回数を出力する", "処理": ["1: 三目並べの2手までの局面と環ゲームを集める", "2: 各方式で探索して正解と照合する"], "引数": {}, "戻り値": {"exit_code": "誤証明があれば1"}, "副作用": "標準出力へ表を書く"} */
int main() {
    using namespace kadoka::proof_number;
    const TicTacToe tictactoe;
    const CycleGame cycle;
    std::vector<std::pair<const ProofGame*, std::string>> positions{{&tictactoe, ""}, {&cycle, "0"}};
    for (const std::string& first : tictactoe.legal_moves("")) {
        positions.emplace_back(&tictactoe, first);
        for (const std::string& second : tictactoe.legal_moves(first))
            positions.emplace_back(&tictactoe, first + second);
    }
    const char* names[] = {"uct", "mcts_solver", "pn_mcts", "pn_budget", "pn_search"};
    int exit_code = 0;
    std::cout << "positions=" << positions.size() << " simulations=2000\n"
              << "variant\tsolved\tfalse_proofs\twinning_move\twinnable\tsimulations\n";
    for (int variant = 0; variant < 5; ++variant) {
        std::size_t solved = 0, false_proofs = 0, correct = 0, winnable = 0;
        std::uint64_t simulations = 0;
        for (const auto& [game, state] : positions) {
            const PropositionSpec spec{Predicate::ForcedWin, game->side_to_move(state), std::nullopt,
                                       game->rule_version(), state};
            std::map<std::string, bool> memo;
            const bool truth = solve_exactly(*game, spec, state, 0, memo);
            SearchConfig config;
            config.variant = static_cast<Variant>(variant);
            config.simulations = 2000; // #436 比較用の仮の値
            const SearchReport report = search(*game, spec, config);
            simulations += report.simulations;
            if (report.status != ProofStatus::Unknown) {
                ++solved;
                false_proofs += (report.status == ProofStatus::Proven) != truth ? 1 : 0;
            }
            if (truth) {
                ++winnable;
                correct += solve_exactly(*game, spec, game->apply(state, report.move), 1, memo) ? 1 : 0;
            }
        }
        std::cout << names[variant] << '\t' << solved << '\t' << false_proofs << '\t' << correct << '\t' << winnable
                  << '\t' << simulations << '\n';
        if (false_proofs != 0)
            exit_code = 1;
    }
    return exit_code;
}
