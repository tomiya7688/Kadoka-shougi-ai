#include "kadoka/datagen/pilot.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <iostream>
#include <numeric>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::shogi::Position;
using namespace kadoka::datagen;

/* {
  "責務": "expect: 条件が偽なら失敗にする",
  "引数": "condition: 期待する条件 / message: 失敗理由",
  "戻り値": "なし"
} */
void expect(bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "verdict: USI の手を独立検査にかける",
  "引数": "position: 局面 / usi: 指し手",
  "戻り値": "判定。合法手でなければ失敗"
} */
MoveVerdict verdict(const Position& position, const std::string& usi) {
    for (const auto& move : kadoka::shogi::generate_legal_moves(position))
        if (kadoka::shogi::move_to_usi(move) == usi)
            return judge_move(position, move);
    throw std::runtime_error("illegal fixture move " + usi);
}

/* {
  "責務": "test_judge: 正常・駒損・詰みを許す手の3種を区別することを確かめる",
  "引数": "なし",
  "戻り値": "なし"
} */
void test_judge() {
    expect(verdict(Position::startpos(), "7g7f") == MoveVerdict::ok, "quiet move");
    const auto middle = Position::from_sfen("lnsgkgsnl/1r5b1/pppppp1pp/6p2/9/2P6/PP1PPPPPP/1B5R1/LNSGKGSNL b - 3");
    expect(verdict(middle, "8h4d") == MoveVerdict::material_blunder, "hanging bishop");
    expect(verdict(middle, "8h2b+") == MoveVerdict::ok, "even exchange");
    const auto mate = Position::from_sfen("4k4/9/9/9/9/9/P7p/9/8K b g 1");
    expect(verdict(mate, "9g9f") == MoveVerdict::allows_mate, "mate in one");
}

/* {
  "責務": "test_metrics: 重複・再生失敗・対局の接続口を通した指標を確かめる",
  "引数": "なし",
  "戻り値": "なし"
} */
void test_metrics() {
    const MoveChooser first = [](const Position& position, std::uint64_t) -> std::optional<ChosenMove> {
        const auto moves = kadoka::shogi::generate_legal_moves(position);
        ChosenMove chosen;
        chosen.move = moves.front();
        chosen.record.chosen_move = kadoka::shogi::move_to_usi(chosen.move);
        chosen.record.candidate_count = moves.size();
        chosen.record.selection_probability = 1.0;
        return chosen;
    };
    GameJob job;
    job.job_key = "pilot-test";
    job.black_id = "a";
    job.white_id = "b";
    const auto game = play_chosen_game(job, first, first, "hash", 6);
    expect(game.record.termination == Termination::budget_cutoff, "cutoff");
    auto broken = game;
    broken.usi_moves = {"1a1b"};
    const auto metrics = measure_pilot({game, game, broken});
    expect(metrics.games == 3 && metrics.replayed_games == 2, "replay count");
    expect(metrics.duplicate_games == 1 && metrics.budget_cutoff_games == 3, "duplicates");
    expect(metrics.moves == 12 && metrics.unique_positions <= 6, "positions");
    expect(metrics.useful_positions <= metrics.unique_positions, "useful subset");
    expect(measure_pilot({}).games == 0, "empty");
}

/* {
  "責務": "test_thresholds: 合格する指標と、各軸の不合格を確かめる",
  "引数": "なし",
  "戻り値": "なし"
} */
void test_thresholds() {
    PilotMetrics league;
    league.games = league.replayed_games = 40;
    league.moves = 1000;
    league.material_blunders = 100;
    league.cell_entropy = 5.0;
    league.useful_positions = 800;
    league.cpu_seconds = 10.0;
    PilotMetrics uniform = league;
    uniform.material_blunders = 400;
    PilotMetrics greedy = league;
    greedy.useful_positions = 100;
    const auto passed = [](const std::vector<ThresholdCheck>& checks, const std::string& name) {
        for (const auto& check : checks)
            if (check.name == name)
                return check.passed;
        throw std::runtime_error("missing check " + name);
    };
    for (const auto& check : judge_pilot(league, uniform, greedy, {}))
        expect(check.passed, "should pass " + check.name);
    auto bad = league;
    bad.games = 10;
    bad.replayed_games = 9;
    bad.abnormal_games = 1;
    bad.duplicate_games = 5;
    bad.material_blunders = 900;
    bad.cell_entropy = 1.0;
    bad.useful_positions = 1;
    for (const auto& check : judge_pilot(bad, uniform, greedy, {}))
        expect(!check.passed, "should fail " + check.name);
    uniform.material_blunders = 0;
    expect(!passed(judge_pilot(league, uniform, greedy, {}), "bad_move_ratio"), "zero denominator fails");
}

/* {
  "責務": "test_allocation: 最低 quota・総和・比例・不正入力を確かめる",
  "引数": "なし",
  "戻り値": "なし"
} */
void test_allocation() {
    const auto games = allocate_games({3.0, 1.0, 0.0}, 100, 10);
    expect(games == std::vector<std::size_t>({63, 27, 10}) || games == std::vector<std::size_t>({62, 28, 10}),
           "proportional");
    expect(std::accumulate(games.begin(), games.end(), std::size_t{0}) == 100, "total");
    expect(allocate_games({0.0, 0.0}, 5, 1) == std::vector<std::size_t>({3, 2}), "even");
    for (const auto& [deficits, total] :
         std::vector<std::pair<std::vector<double>, std::size_t>>{{{}, 10}, {{1.0, 1.0}, 1}, {{-1.0}, 10}}) {
        bool thrown = false;
        try {
            static_cast<void>(allocate_games(deficits, total, 1));
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        expect(thrown, "invalid allocation");
    }
}

} // namespace

/* {
  "責務": "test_contributions: グループ別の手数・固有局面・未知 ID の拒否を確かめる",
  "引数": "なし",
  "戻り値": "なし"
} */
void test_contributions() {
    const auto chooser = [](bool last) {
        return MoveChooser([last](const Position& position, std::uint64_t) -> std::optional<ChosenMove> {
            const auto moves = kadoka::shogi::generate_legal_moves(position);
            ChosenMove chosen;
            chosen.move = last ? moves.back() : moves.front();
            chosen.record.chosen_move = kadoka::shogi::move_to_usi(chosen.move);
            chosen.record.candidate_count = moves.size();
            chosen.record.selection_probability = 1.0;
            return chosen;
        });
    };
    GameJob job;
    job.job_key = "contribution-a";
    job.black_id = "a";
    job.white_id = "b";
    const auto first = play_chosen_game(job, chooser(false), chooser(false), "hash", 2);
    job.job_key = "contribution-c";
    job.black_id = "c";
    const auto second = play_chosen_game(job, chooser(true), chooser(false), "hash", 2);

    const auto rows = measure_contributions({first, second}, {{"a", "x"}, {"b", "y"}, {"c", "z"}});
    expect(rows.size() == 3 && rows[0].group == "x" && rows[2].group == "z", "group order");
    expect(rows[0].games == 1 && rows[1].games == 2 && rows[2].games == 1, "group games");
    expect(rows[0].moves == 1 && rows[1].moves == 2 && rows[2].moves == 1, "group moves");
    // 初期局面は x と z の両方が供給するため、どちらの固有局面にもならない
    expect(rows[0].useful_positions == 1 && rows[0].exclusive_useful_positions == 0, "shared position");
    expect(rows[2].exclusive_useful_positions == 0 && rows[1].exclusive_useful_positions == 2, "exclusive");

    const auto merged = measure_contributions({first}, {{"a", "x"}, {"b", "x"}});
    expect(merged.size() == 1 && merged[0].games == 1 && merged[0].moves == 2, "same group");
    expect(measure_contributions({}, {}).empty(), "empty contribution");
    bool thrown = false;
    try {
        static_cast<void>(measure_contributions({first}, {{"a", "x"}}));
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    expect(thrown, "unknown participant");
}

/* {
  "責務": "main: pilot の独立検査・指標・閾値・配分の試験を実行する",
  "引数": "なし",
  "戻り値": "成功は0、失敗は1"
} */
int main() {
    try {
        test_judge();
        test_metrics();
        test_thresholds();
        test_allocation();
        test_contributions();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "data_generation_pilot_test passed\n";
    return 0;
}
