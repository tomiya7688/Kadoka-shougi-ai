#include "kadoka/training/training_league_evaluator.hpp"

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace kadoka::shogi::training;
namespace league = kadoka::league;

namespace {

// 実行したcheckの件数と失敗件数。最後に表示して終了コードへ反映する。
int g_checks = 0;
int g_failures = 0;

/*
{
  "責務": {
    "check": "1件の条件を検証し、失敗時は項目名を標準エラーへ出す"
  },
  "処理": [
    "検証件数を増やす",
    "条件が偽なら失敗件数を増やして名前を出す"
  ],
  "引数": {
    "condition": "成功条件",
    "label": "検証の名前"
  },
  "戻り値": {
    "void": "なし"
  },
  "副作用": {
    "g_checks": "件数を増やす",
    "g_failures": "条件が偽の時に増やす"
  },
  "エラー": {}
}
*/
void check(bool condition, const char* label) {
    ++g_checks;
    if (!condition) {
        ++g_failures;
        std::cerr << "FAILED: " << label << "\n";
    }
}

/*
{
  "責務": {
    "make_registry": "候補 alpha と対戦相手 beta・gamma を登録したRegistryを作る"
  },
  "処理": [
    "各個体の系統・モデル・設定hashを決め、IDを生成して登録する"
  ],
  "引数": {},
  "戻り値": {
    "ParticipantRegistry": "3名の個体を登録したRegistry"
  },
  "副作用": {},
  "エラー": {}
}
*/
kadoka::best::ParticipantRegistry make_registry(const std::vector<std::string>& families) {
    kadoka::best::ParticipantRegistry registry;
    for (const std::string& family : families) {
        kadoka::best::Participant participant;
        participant.family = family;
        participant.model_id = family + ".model";
        participant.model_version = "1.0.0";
        participant.search_config_hash = kadoka::best::compute_config_hash({{"depth", "8"}});
        participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"mode", "usi"}});
        participant.time_control_config_hash = kadoka::best::compute_config_hash({{"byoyomi_ms", "1000"}});
        participant.id = kadoka::best::participant_id(participant);
        registry.register_participant(std::move(participant));
    }
    return registry;
}

/*
{
  "責務": {
    "id_of": "系統名からRegistry内の個体IDを取り出す"
  },
  "処理": [
    "系統名で作ったIDをそのまま返す（make_registryと同じ入力から同じIDになる）"
  ],
  "引数": {
    "registry": "検索するRegistry",
    "family": "系統名"
  },
  "戻り値": {
    "ParticipantId": "個体ID"
  },
  "副作用": {},
  "エラー": {
    "std::runtime_error": "系統の個体が無い時"
  }
}
*/
kadoka::best::ParticipantId id_of(const kadoka::best::ParticipantRegistry& registry, const std::string& family) {
    for (const auto& [key, participant] : registry.participants()) {
        if (participant.family == family)
            return participant.id;
    }
    throw std::runtime_error("個体が無い: " + family);
}

/*
{
  "責務": {
    "expect_throw": "処理が指定した例外を送出するかを検証する"
  },
  "処理": [
    "処理を呼び、std::invalid_argument が出れば成功とする"
  ],
  "引数": {
    "action": "検証する処理",
    "label": "検証の名前"
  },
  "戻り値": {
    "void": "なし"
  },
  "副作用": {},
  "エラー": {}
}
*/
template <typename Action> void expect_invalid(Action action, const char* label) {
    try {
        action();
        check(false, label);
    } catch (const std::invalid_argument&) {
        check(true, label);
    }
}

/*
{
  "責務": {
    "result_for_side": "指定した側が勝つ先手視点の結果を返す"
  },
  "処理": [
    "先手側が勝つなら black_win、後手側が勝つなら white_win を返す"
  ],
  "引数": {
    "black_side": "勝つ側が先手ならtrue"
  },
  "戻り値": {
    "league::GameResult": "先手視点の勝敗"
  },
  "副作用": {},
  "エラー": {}
}
*/
league::GameResult result_for_side(bool black_side) {
    return black_side ? league::GameResult::black_win : league::GameResult::white_win;
}

/*
{
  "責務": {
    "test_rejects_invalid_inputs": "候補の未指定・未登録・個体不足・対局関数の欠落を拒否する"
  },
  "処理": [
    "不正な入力ごとに make_league_score_function が invalid_argument を送出するかを確かめる"
  ],
  "引数": {},
  "戻り値": {
    "void": "なし"
  },
  "副作用": {},
  "エラー": {}
}
*/
void test_rejects_invalid_inputs() {
    const auto registry = make_registry({"alpha", "beta", "gamma"});
    const LeagueMatchPlayer player = [](const league::MatchConfig&, const std::map<std::string, double>&) {
        return league::GameResult::draw;
    };
    const LeagueEvaluationConfig valid{id_of(registry, "alpha"), {}};

    expect_invalid([&] { return make_league_score_function(registry, LeagueEvaluationConfig{}, player); },
                   "空の候補IDを拒否する");
    expect_invalid(
        [&] {
            return make_league_score_function(
                registry, LeagueEvaluationConfig{kadoka::best::ParticipantId{"sha256:none"}, {}}, player);
        },
        "未登録の候補を拒否する");
    expect_invalid([&] { return make_league_score_function(registry, valid, LeagueMatchPlayer{}); },
                   "空の対局関数を拒否する");

    kadoka::best::ParticipantRegistry single;
    kadoka::best::Participant only = make_registry({"alpha"}).participants().begin()->second;
    single.register_participant(only);
    expect_invalid([&] { return make_league_score_function(single, LeagueEvaluationConfig{only.id, {}}, player); },
                   "個体が1名だけの時を拒否する");
}

/*
{
  "責務": {
    "test_score_matches_results": "候補の勝ち・引き分け・負けが得点率へ正しく反映されることを確かめる"
  },
  "処理": [
    "常に勝つ・常に引き分け・常に負けるの3種の対局関数で得点率を調べる",
    "候補が先手の時と後手の時の両方を含めて判定する"
  ],
  "引数": {},
  "戻り値": {
    "void": "なし"
  },
  "副作用": {},
  "エラー": {}
}
*/
void test_score_matches_results() {
    const auto registry = make_registry({"alpha", "beta", "gamma"});
    const auto alpha = id_of(registry, "alpha");
    const LeagueEvaluationConfig config{alpha, {}};
    const std::map<std::string, double> values{{"learning_rate", 1e-3}};

    // 候補が先手の時に勝つ、後手の時に勝つ、を両方返す対局関数。得点率は1.0になる
    const auto winning = make_league_score_function(
        registry, config, [&](const league::MatchConfig& match, const std::map<std::string, double>&) {
            return result_for_side(match.black == alpha);
        });
    check(winning(values) == 1.0, "候補が全勝の時の得点率は1.0");

    const auto drawing = make_league_score_function(
        registry, config,
        [](const league::MatchConfig&, const std::map<std::string, double>&) { return league::GameResult::draw; });
    check(drawing(values) == 0.5, "全部引き分けの時の得点率は0.5");

    const auto losing = make_league_score_function(
        registry, config, [&](const league::MatchConfig& match, const std::map<std::string, double>&) {
            return result_for_side(match.black != alpha);
        });
    check(losing(values) == 0.0, "候補が全敗の時の得点率は0.0");

    // 先手が常に勝つ対局関数。候補は先手の局だけ勝ち、後手の局は負けるため得点率は0.5になる
    const auto black_always_wins = make_league_score_function(
        registry, config,
        [](const league::MatchConfig&, const std::map<std::string, double>&) { return league::GameResult::black_win; });
    check(black_always_wins(values) == 0.5, "先手だけ勝つ時の得点率は0.5（先後で結果が分かれる）");
}

/*
{
  "責務": {
    "test_only_candidate_matches_and_colors": "候補の対局だけが指され、先後が同数になることを確かめる"
  },
  "処理": [
    "対局関数が呼んだ対局の参加者を記録し、候補以外同士の対局が無いことを確かめる",
    "候補が先手の局と後手の局の数が等しいことを確かめる"
  ],
  "引数": {},
  "戻り値": {
    "void": "なし"
  },
  "副作用": {},
  "エラー": {}
}
*/
void test_only_candidate_matches_and_colors() {
    const auto registry = make_registry({"alpha", "beta", "gamma"});
    const auto alpha = id_of(registry, "alpha");
    std::size_t played = 0;
    std::size_t as_black = 0;
    std::size_t as_white = 0;
    bool other_pair_seen = false;

    const auto score =
        make_league_score_function(registry, LeagueEvaluationConfig{alpha, {}},
                                   [&](const league::MatchConfig& match, const std::map<std::string, double>&) {
                                       ++played;
                                       if (match.black == alpha)
                                           ++as_black;
                                       else if (match.white == alpha)
                                           ++as_white;
                                       else
                                           other_pair_seen = true;
                                       return league::GameResult::draw;
                                   });
    score({});

    check(!other_pair_seen, "候補が参加しない対局は指さない");
    check(played == 4, "候補は2名の相手と各2局、合計4局を指す");
    check(as_black == as_white, "候補の先手局と後手局は同数");
}

/*
{
  "責務": {
    "test_values_and_reproducibility": "候補の値が対局関数へ渡ることと、同じ入力で同じ評価値になることを確かめる"
  },
  "処理": [
    "対局関数が受け取った値を記録し、学習率を使う判定で評価値が変わることを確かめる",
    "同じ設定の2つの評価関数が同じ評価値を返すことを確かめる"
  ],
  "引数": {},
  "戻り値": {
    "void": "なし"
  },
  "副作用": {},
  "エラー": {}
}
*/
void test_values_and_reproducibility() {
    const auto registry = make_registry({"alpha", "beta", "gamma"});
    const auto alpha = id_of(registry, "alpha");
    const LeagueEvaluationConfig config{alpha, league::SchedulerOptions{league::ScheduleMode::random, 7}};
    bool received_expected_value = false;

    // 学習率が3e-3の時だけ候補が勝つ人工の対局関数
    const LeagueMatchPlayer player = [&](const league::MatchConfig& match,
                                         const std::map<std::string, double>& values) {
        const auto found = values.find("learning_rate");
        const bool tuned = found != values.end() && found->second == 3e-3;
        if (tuned)
            received_expected_value = true;
        if (!tuned)
            return league::GameResult::draw;
        return result_for_side(match.black == alpha);
    };

    const auto first = make_league_score_function(registry, config, player);
    const auto second = make_league_score_function(registry, config, player);

    check(first({{"learning_rate", 3e-3}}) == 1.0, "学習率3e-3の時は候補が全勝する");
    check(received_expected_value, "対局関数に候補の値が渡る");
    check(first({{"learning_rate", 1e-2}}) == 0.5, "学習率が違う時は引き分けになる");
    check(first({{"learning_rate", 3e-3}}) == second({{"learning_rate", 3e-3}}),
          "同じ設定の評価関数は同じ評価値を返す");
}

} // namespace

int main() {
    test_rejects_invalid_inputs();
    test_score_matches_results();
    test_only_candidate_matches_and_colors();
    test_values_and_reproducibility();

    std::cout << "training_league_evaluator_test: " << (g_checks - g_failures) << "/" << g_checks << " checks passed\n";
    if (g_failures != 0) {
        std::cout << "FAILED\n";
        return 1;
    }
    std::cout << "PASS\n";
    return 0;
}
