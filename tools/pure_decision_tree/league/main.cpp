#include "kadoka/decision_tree/decision_tree_league.hpp"
#include "kadoka/decision_tree/external_records.hpp"
#include "kadoka/decision_tree/pure_decision_tree_engine.hpp"
#include "kadoka/decision_tree/training.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::runtime;
using namespace kadoka::shogi::decision_tree;

namespace {

// {
//   責務: [open_input: 外部棋譜の入力ファイルを開く],
//   引数: [path: ファイルの場所],
//   戻り値: [開いた入力ストリーム],
//   エラー: [開けなければ std::invalid_argument]
// }
std::ifstream open_input(const std::string& path) {
    std::ifstream stream(path);
    if (!stream) {
        throw std::invalid_argument("cannot open external record file: " + path);
    }
    return stream;
}

// {
//   責務: [winner_name: 対局結果の名前から勝者の個体 ID を返す],
//   引数: [game: 1 局の記録（先手・後手の ID を含む）],
//   戻り値: [勝者の ID（引分など勝者が無ければ "draw"）]
// }
std::string winner_name(const LeagueGameLog& game) {
    if (game.result == "black_win") {
        return game.black_id;
    }
    if (game.result == "white_win") {
        return game.white_id;
    }
    return "draw";
}

} // namespace

// {
//   責務: [main: 自己生成（と任意の外部棋譜）で決定木を学習し、ai_league の総当たりで同予算の αβ 対照と対局させる],
//   引数: [argv: 学習対局数 seed ノード上限 最大手数 盤面JSONL 補助JSONL（後の 2 件は省略可）],
//   処理: [1: 自己生成データを作る] [2: 外部棋譜があれば対局単位で追加する] [3: 検証データで木を選ぶ] [4: 木と対照を Registry へ登録し総当たりで対局する] [5: 結果と不正手数を表示する],
//   戻り値: [不正出力が 0 なら 0、あれば 1],
//   副作用: [標準出力へ結果を書く],
//   エラー: [引数・入力ファイルが不正なら 2 を返す]
// }
int main(int argc, char** argv) {
    const auto train_games =
        static_cast<std::uint32_t>(argc > 1 ? std::strtoul(argv[1], nullptr, 10) : 256); // 既定 256 は暫定値 #476
    const auto seed = static_cast<std::uint64_t>(argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 1);
    const auto node_limit = static_cast<std::uint64_t>(argc > 3 ? std::strtoull(argv[3], nullptr, 10) : 1000); // 既定 1000 は仮の値（#476）
    const auto max_plies = static_cast<std::uint32_t>(argc > 4 ? std::strtoul(argv[4], nullptr, 10) : 200); // 既定 200 は仮の値（#476）
    const bool has_board = argc > 5;
    const bool has_aux = argc > 6;
    if (train_games < 2 || node_limit == 0 || max_plies == 0 || has_board != has_aux) {
        std::cerr << "usage: kadoka_pure_decision_tree_league [train_games>=2] [seed] [node_limit>0] [max_plies>0] "
                     "[board.jsonl aux.jsonl]\n";
        return 2;
    }

    // 学習は自己生成データで行い、外部棋譜があれば対局単位で同じ分け方に加える（#476）
    SelfPlayOptions self_play;
    self_play.seed = seed;
    self_play.games = train_games;
    self_play.max_plies = 120; // 暫定値 #476
    self_play.heldout_modulo = 4;
    SplitDataset split = generate_selfplay_dataset(self_play);
    try {
        if (has_board) {
            std::ifstream board = open_input(argv[5]);
            std::ifstream aux = open_input(argv[6]);
            const std::vector<training::ParsedRecord> records = read_core_history(board, aux);
            const ExternalImportReport report =
                append_external_records(split, records, self_play.heldout_modulo, train_games);
            std::cout << "external games_imported=" << report.games_imported
                      << " games_skipped=" << report.games_skipped << " rows=" << report.rows << "\n";
        }
    } catch (const std::invalid_argument& error) {
        std::cerr << error.what() << "\n";
        return 2;
    }

    const ValidationResult chosen = fit_with_validation(split.train, split.heldout, default_tree_grid());
    std::cout << "model nodes=" << chosen.tree.node_count() << " max_depth=" << chosen.params.max_depth
              << " min_samples_leaf=" << chosen.params.min_samples_leaf << " heldout_mse=" << chosen.heldout_mse
              << " train_rows=" << split.train.targets.size() << " heldout_rows=" << split.heldout.targets.size()
              << "\n";

    // 決定木と同予算の αβ 対照を、それぞれ Registry の個体にして総当たりで対局させる（ai_league の計画）
    PureDecisionTreeConfig config;
    config.seed = seed;
    config.default_node_limit = node_limit;
    config.max_depth = chosen.params.max_depth;
    config.min_samples_leaf = chosen.params.min_samples_leaf;
    PureDecisionTreeEngine tree(chosen.tree, config);
    AlphaBetaReferenceEngine baseline(static_cast<std::int64_t>(node_limit));
    const std::vector<LeagueEntrant> entrants{
        {make_pure_decision_tree_participant(chosen.tree, config), &tree},
        {make_alpha_beta_reference_participant(static_cast<std::int64_t>(node_limit)), &baseline},
    };

    MatchLimits limits;
    limits.black_search.node_limit = node_limit;
    limits.white_search.node_limit = node_limit;
    limits.max_plies = max_plies;
    kadoka::league::SchedulerOptions options;
    options.seed = seed;
    const LeagueRun run = run_decision_tree_league(entrants, options, limits, Position::startpos());

    std::map<std::string, int> wins;
    std::size_t draws = 0;
    std::uint32_t illegal_outputs = 0;
    for (const LeagueGameLog& game : run.games) {
        std::cout << "match=" << game.match_id << " seed=" << game.seed << " black=" << game.black_id
                  << " white=" << game.white_id << " result=" << game.result << " plies=" << game.plies
                  << " black_illegal=" << game.black_illegal << " white_illegal=" << game.white_illegal << "\n";
        const std::string winner = winner_name(game);
        if (winner == "draw") {
            ++draws;
        } else {
            ++wins[winner];
        }
        illegal_outputs += game.black_illegal + game.white_illegal;
    }
    std::cout << "league games=" << run.games.size() << " draws=" << draws << " illegal_outputs=" << illegal_outputs
              << "\n";
    for (const LeagueEntrant& entrant : entrants) {
        std::cout << "entrant id=" << entrant.participant.id.value << " family=" << entrant.participant.family
                  << " wins=" << wins[entrant.participant.id.value] << "\n";
    }
    return illegal_outputs == 0 ? 0 : 1;
}
