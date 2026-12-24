/*
{
  "責務": "星屑の標本箱の対局計画（先後交換・未見相手の切り分け）を作る",
  "依存": ["kadoka/stardust/match_plan.hpp"]
}
*/

#include "kadoka/stardust/match_plan.hpp"

#include <cstddef>
#include <set>
#include <stdexcept>

namespace kadoka::stardust {

std::vector<MatchGame> make_color_swapped_plan(const std::vector<std::string>& specimens,
                                               const std::vector<std::string>& opponents, int rounds_per_pair) {
    // 空の入力と、1未満の回数は計画を作れないので例外にする
    if (specimens.empty() || opponents.empty()) {
        throw std::invalid_argument("specimens and opponents must not be empty");
    }
    if (rounds_per_pair < 1) {
        throw std::invalid_argument("rounds_per_pair must be 1 or more");
    }

    std::vector<MatchGame> plan;
    plan.reserve(specimens.size() * opponents.size() * static_cast<std::size_t>(rounds_per_pair) * 2);
    for (const auto& specimen : specimens) {
        for (const auto& opponent : opponents) {
            // 組ごとに、標本が先手の対局と後手の対局を交互に並べる
            for (int round = 0; round < rounds_per_pair; ++round) {
                plan.push_back(MatchGame{specimen, opponent, true});
                plan.push_back(MatchGame{specimen, opponent, false});
            }
        }
    }
    return plan;
}

OpponentSplit split_unseen_opponents(const std::vector<std::string>& all_opponents,
                                     const std::vector<std::string>& seen_opponents) {
    const std::set<std::string> seen_set(seen_opponents.begin(), seen_opponents.end());
    std::set<std::string> emitted;
    OpponentSplit split;
    for (const auto& opponent : all_opponents) {
        // 同じ識別子は1回だけ結果に入れる
        if (!emitted.insert(opponent).second) {
            continue;
        }
        if (seen_set.count(opponent) > 0) {
            split.seen.push_back(opponent);
        } else {
            split.unseen.push_back(opponent);
        }
    }
    return split;
}

Outcome specimen_outcome(GameResult result, bool specimen_is_black) {
    // 引き分けは手番に関係なく Draw にする
    switch (result) {
    case GameResult::Draw:
        return Outcome::Draw;
    case GameResult::BlackWin:
        return specimen_is_black ? Outcome::Win : Outcome::Loss;
    case GameResult::WhiteWin:
        return specimen_is_black ? Outcome::Loss : Outcome::Win;
    }
    // 未知の値（範囲外の整数を変換された場合など）は例外にする
    throw std::invalid_argument("unknown GameResult");
}

} // namespace kadoka::stardust
