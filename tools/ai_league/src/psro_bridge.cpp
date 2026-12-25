#include "kadoka/league/psro_bridge.hpp"

#include <map>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::league {

/* {
  "責務": {
    "tallies_from_history": "RatingStore の確定結果履歴を、Pool 上の組ごとの PairTally へ集計する"
  },
  "処理": [
    "Pool の ParticipantId を添字へ対応付け、重複を拒否する",
    "履歴ごとに先手・後手の添字を求め、同一参加者同士を拒否する",
    "添字の小さい側を first として勝敗を振り分ける",
    "組ごとに集計して first、second の昇順で返す"
  ],
  "引数": {
    "history": "対局順の確定結果履歴",
    "pool": "Pool の AI 一覧"
  },
  "戻り値": "対局のあった組だけの PairTally 一覧",
  "副作用": [],
  "エラー": [
    "pool の重複、履歴の未登録参加者、同一参加者同士の対局は std::invalid_argument"
  ],
  "補足": "未対局の組は含めない"
} */
std::vector<kadoka::psro::PairTally> tallies_from_history(const std::vector<RatingHistoryEntry>& history,
                                                          const std::vector<best::ParticipantId>& pool) {
    // Pool の ID を添字へ対応付ける。同じ ID が2回現れた場合は、添字が一意に決まらないので拒否する
    std::map<std::string, std::size_t> index_of;
    for (std::size_t i = 0; i < pool.size(); ++i) {
        if (!index_of.emplace(pool[i].value, i).second)
            throw std::invalid_argument("pool に同じ ParticipantId が重複している");
    }

    // 組（小さい添字, 大きい添字）ごとの集計。map なので出力は自然に昇順になる
    std::map<std::pair<std::size_t, std::size_t>, kadoka::psro::PairTally> tallies;
    for (const auto& entry : history) {
        const auto black = index_of.find(entry.black.value);
        const auto white = index_of.find(entry.white.value);
        if (black == index_of.end() || white == index_of.end())
            throw std::invalid_argument("履歴の参加者が pool に無い");
        if (black->second == white->second)
            throw std::invalid_argument("同一参加者同士の対局は集計できない");

        // 小さい添字を first として、勝敗を first 視点へ振り分ける
        const bool black_is_first = black->second < white->second;
        const std::size_t first = black_is_first ? black->second : white->second;
        const std::size_t second = black_is_first ? white->second : black->second;

        auto& tally = tallies[{first, second}];
        tally.first = first;
        tally.second = second;

        // 先手視点の結果を first 視点へ変換する
        switch (entry.result) {
        case GameResult::draw:
            ++tally.draws;
            break;
        case GameResult::black_win:
            if (black_is_first)
                ++tally.first_wins;
            else
                ++tally.second_wins;
            break;
        case GameResult::white_win:
            if (black_is_first)
                ++tally.second_wins;
            else
                ++tally.first_wins;
            break;
        }
    }

    std::vector<kadoka::psro::PairTally> result;
    result.reserve(tallies.size());
    for (const auto& [key, tally] : tallies) {
        (void)key;
        result.push_back(tally);
    }
    return result;
}

} /* namespace kadoka::league */
