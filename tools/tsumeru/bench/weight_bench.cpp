/* {
  "責務": { "kadoka_tsumeru_weight_bench（#193）": "駒の価値の測り方（MaterialMode）を変えて、固定 SFEN 集合の各局面で根の手を選び、3手先の基準探索との差（後悔値）を比べる" },
  "依存": ["kadoka/tsumeru/search_contract.hpp（search_root）", "kadoka/tsumeru/root_scoring.hpp（make_tsumeru_scorer）", "kadoka/alpha_beta/alpha_beta_search.hpp（MaterialEvaluator）"],
  "使い方": ["kadoka_tsumeru_weight_bench <固定SFEN集合> <N> <ノード上限>"],
  "基準": "根の手の後、防御側の応手ごとに攻め側の最善を1回選ぶ3手先の最小最大の値（同じ駒の価値）。後悔値 = 基準の最良値 - 選んだ手の基準値",
  "出力": "測り方ごとの、最良手と同じ手を選んだ局面数、平均後悔値",
  "補足": ["詰み証明の層は全測り方で同じ。差は層の中の同点解消に出る", "基準の値は駒の価値だけで測るため、詰みの局面では参考値"]
} */

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/tsumeru/root_scoring.hpp"
#include "kadoka/tsumeru/search_contract.hpp"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

namespace {

using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::tsumeru::MaterialMode;

constexpr int kMateValue = 10000000;

/* {
  "責務": { "reference_value": "根の手を指した後の3手先の基準値（攻め側の視点）を返す" },
  "処理": [
    "防御側の各応手について、攻め側の最善の着手後の評価を取る（最大）",
    "防御側は、その最大値が最小になる応手を選ぶ（最小）",
    "防御側に応手が無ければ詰みの値、攻め側に着手が無ければ負けの値とする"
  ],
  "引数": {
    "root": "攻め側の手番の局面",
    "move": "根の手",
    "evaluator": "駒の価値の評価関数"
  },
  "戻り値": { "value": "攻め側の視点の値" },
  "副作用": "なし",
  "エラー": "なし"
} */
int reference_value(const Position& root, const Move& move, const kadoka::alpha_beta::MaterialEvaluator& evaluator) {
    const Position after = root.after_move(move);
    const std::vector<Move> replies = kadoka::shogi::generate_legal_moves(after);
    if (replies.empty()) {
        return kMateValue;
    }
    int worst = std::numeric_limits<int>::max();
    for (const Move& reply : replies) {
        const Position attacker_turn = after.after_move(reply);
        const std::vector<Move> attacks = kadoka::shogi::generate_legal_moves(attacker_turn);
        if (attacks.empty()) {
            worst = std::min(worst, -kMateValue);
            continue;
        }
        int best = std::numeric_limits<int>::min();
        for (const Move& attack : attacks) {
            best = std::max(best, -evaluator.evaluate(attacker_turn.after_move(attack)));
        }
        worst = std::min(worst, best);
    }
    return worst;
}

/* {
  "責務": { "mode_name": "測り方の表示名を返す" },
  "引数": { "mode": "測り方" },
  "戻り値": { "name": "表示名" },
  "副作用": "なし",
  "エラー": "なし"
} */
const char* mode_name(const MaterialMode mode) {
    switch (mode) {
    case MaterialMode::None:
        return "None（駒の価値なし）";
    case MaterialMode::AfterMove:
        return "AfterMove（1手先）";
    case MaterialMode::WorstReply:
        return "WorstReply（2手先の最悪値）";
    }
    return "?";
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 4) {
        std::cerr << "usage: kadoka_tsumeru_weight_bench <固定SFEN集合> <N> <ノード上限>\n";
        return 2;
    }
    std::ifstream input(argv[1]);
    if (!input) {
        std::cerr << "cannot open fixed set\n";
        return 2;
    }
    const auto mate_moves = static_cast<unsigned>(std::atoi(argv[2]));
    const auto node_limit = static_cast<std::uint64_t>(std::atoll(argv[3]));
    const kadoka::alpha_beta::MaterialEvaluator evaluator;

    std::vector<Position> positions;
    std::string line;
    while (std::getline(input, line)) {
        if (line.empty() || line[0] == '#') {
            continue;
        }
        std::istringstream fields(line);
        std::string name;
        fields >> name;
        std::string rest;
        std::getline(fields, rest);
        if (!rest.empty() && rest[0] == ' ') {
            rest.erase(0, 1);
        }
        positions.push_back(Position::from_sfen(rest));
    }

    const MaterialMode modes[] = {MaterialMode::None, MaterialMode::AfterMove, MaterialMode::WorstReply};
    std::cout << "| 測り方 | 局面 | 最良手と一致 | 平均後悔値 |\n| --- | --- | --- | --- |\n";
    for (const MaterialMode mode : modes) {
        kadoka::tsumeru::ScoringConfig config;
        config.mate_moves = mate_moves;
        config.budget.node_limit = node_limit;
        config.material_mode = mode;
        const kadoka::tsumeru::RootScorer scorer = kadoka::tsumeru::make_tsumeru_scorer(config, evaluator);

        std::size_t counted = 0;
        std::size_t optimal = 0;
        double regret_sum = 0.0;
        for (const Position& root : positions) {
            const std::vector<Move> moves = kadoka::shogi::generate_legal_moves(root);
            if (moves.empty()) {
                continue;
            }
            std::vector<int> values;
            int best_value = std::numeric_limits<int>::min();
            for (const Move& move : moves) {
                values.push_back(reference_value(root, move, evaluator));
                best_value = std::max(best_value, values.back());
            }
            kadoka::tsumeru::SearchInput search_input;
            search_input.position = root;
            search_input.budget.node_limit = node_limit;
            search_input.seed = 1;
            search_input.version = "tsumeru-v1";
            const kadoka::tsumeru::SearchOutput output = kadoka::tsumeru::search_root(search_input, scorer);
            if (!output.best_move.has_value()) {
                continue;
            }
            const auto found = std::find_if(moves.begin(), moves.end(), [&](const Move& move) {
                return move.from == output.best_move->from && move.to == output.best_move->to &&
                       move.drop_piece == output.best_move->drop_piece && move.promote == output.best_move->promote;
            });
            if (found == moves.end()) {
                continue;
            }
            const int chosen_value = values[static_cast<std::size_t>(found - moves.begin())];
            ++counted;
            optimal += chosen_value == best_value ? 1 : 0;
            regret_sum += static_cast<double>(best_value - chosen_value);
        }
        const double mean_regret = counted == 0 ? 0.0 : regret_sum / static_cast<double>(counted);
        std::cout << "| " << mode_name(mode) << " | " << counted << " | " << optimal << " | " << mean_regret << " |\n";
    }
    return 0;
}
