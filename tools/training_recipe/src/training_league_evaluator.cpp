#include "kadoka/training/training_league_evaluator.hpp"

#include <stdexcept>
#include <utility>
#include <vector>

namespace kadoka::shogi::training {

namespace {

/*
{
  "責務": {
    "candidate_points": "対局の結果を候補側の得点（勝ち1・引き分け0.5・負け0）へ変換する"
  },
  "処理": [
    "候補が先手なら先手視点の結果をそのまま使う",
    "候補が後手なら勝敗を入れ替えて後手側の得点にする"
  ],
  "引数": {
    "result": "先手視点の対局結果",
    "candidate_is_black": "候補が先手ならtrue"
  },
  "戻り値": {
    "double": "候補側の得点。1.0・0.5・0.0のいずれか"
  },
  "副作用": {},
  "エラー": {},
  "補足": [
    "引き分けは0.5点とする。一般的なリーグの得点率の定義に合わせる（Issue #66）"
  ]
}
*/
double candidate_points(league::GameResult result, bool candidate_is_black) {
    if (result == league::GameResult::draw)
        return 0.5;
    const bool black_won = result == league::GameResult::black_win;
    return black_won == candidate_is_black ? 1.0 : 0.0;
}

} // namespace

TemplateScoreFunction make_league_score_function(const best::ParticipantRegistry& registry,
                                                 const LeagueEvaluationConfig& config, LeagueMatchPlayer play) {
    if (config.candidate.value.empty())
        throw std::invalid_argument("league candidate id is empty");
    if (registry.find(config.candidate) == nullptr)
        throw std::invalid_argument("league candidate is not registered");
    if (!play)
        throw std::invalid_argument("league match player is empty");

    // 候補が参加する対局だけを残す。他の個体同士の対局は候補の得点率に影響しない。
    std::vector<league::MatchConfig> candidate_matches;
    for (league::MatchConfig& match : league::create_schedule(registry, config.scheduler)) {
        if (match.black == config.candidate || match.white == config.candidate)
            candidate_matches.push_back(std::move(match));
    }

    return [candidate = config.candidate, matches = std::move(candidate_matches),
            play = std::move(play)](const std::map<std::string, double>& values) -> double {
        if (matches.empty())
            throw std::invalid_argument("league candidate has no matches");
        double points = 0.0;
        for (const league::MatchConfig& match : matches) {
            const bool candidate_is_black = match.black == candidate;
            points += candidate_points(play(match, values), candidate_is_black);
        }
        return points / static_cast<double>(matches.size());
    };
}

} // namespace kadoka::shogi::training
