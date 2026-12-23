#include "kadoka/specialty/trajectory_selection.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::specialty::select_best_trajectory;
using kadoka::specialty::TrajectoryCandidate;
using kadoka::specialty::TrajectoryLimits;

/*
{
  "責務": "検査条件が偽なら例外を投げる",
  "引数": { "condition": "検査する条件", "message": "失敗時の説明" },
  "副作用": "なし",
  "エラー": "condition が偽なら runtime_error"
}
*/
void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/*
{
  "責務": "手の列と評価値から候補軌跡を作る",
  "引数": { "moves": "手の並び", "score": "評価値" },
  "戻り値": "候補軌跡",
  "副作用": "なし",
  "エラー": "なし"
}
*/
TrajectoryCandidate candidate(std::vector<std::string> moves, double score) {
    TrajectoryCandidate c;
    c.moves = std::move(moves);
    c.score = score;
    return c;
}

/*
{
  "責務": "候補が空なら選択なしになることを検査する",
  "処理": ["1: 空の候補列で選択する", "2: found が false であることを確かめる"],
  "副作用": "なし",
  "エラー": "検査に失敗したら runtime_error"
}
*/
void test_empty_candidates() {
    const std::vector<TrajectoryCandidate> empty;
    const auto result = select_best_trajectory(empty, TrajectoryLimits{});
    require(!result.found, "empty candidates must not select a trajectory");
    require(result.index == 0 && result.moves.empty() && result.score == 0.0, "empty result must be zeroed");
}

/*
{
  "責務": "score が最大の候補が選ばれることを検査する",
  "処理": ["1: 3候補の列で選択する", "2: 最大 score の入力位置と評価値を確かめる"],
  "副作用": "なし",
  "エラー": "検査に失敗したら runtime_error"
}
*/
void test_highest_score_wins() {
    const std::vector<TrajectoryCandidate> candidates = {
        candidate({"7g7f"}, 0.2),
        candidate({"2g2f", "8c8d"}, 0.9),
        candidate({"6i7h"}, -1.0),
    };
    const auto result = select_best_trajectory(candidates, TrajectoryLimits{});
    require(result.found, "a trajectory must be selected");
    require(result.index == 1, "highest score must be selected");
    require(result.score == 0.9, "selected score must be kept");
    require(result.moves == std::vector<std::string>({"2g2f", "8c8d"}), "selected moves must be kept");
}

/*
{
  "責務": "同点の候補では辞書順で小さい軌跡が選ばれ、入力順に依存しないことを検査する",
  "処理": ["1: 同じ score の2候補を入力順を入れ替えて選ぶ", "2: どちらの順でも辞書順の小さい軌跡が選ばれることを確かめる"],
  "副作用": "なし",
  "エラー": "検査に失敗したら runtime_error"
}
*/
void test_tie_break_by_moves() {
    const std::vector<TrajectoryCandidate> forward = {
        candidate({"7g7f"}, 0.5),
        candidate({"2g2f"}, 0.5),
    };
    const std::vector<TrajectoryCandidate> reversed = {
        candidate({"2g2f"}, 0.5),
        candidate({"7g7f"}, 0.5),
    };
    const auto a = select_best_trajectory(forward, TrajectoryLimits{});
    const auto b = select_best_trajectory(reversed, TrajectoryLimits{});
    require(a.moves == std::vector<std::string>({"2g2f"}), "tie must choose the smaller moves");
    require(b.moves == std::vector<std::string>({"2g2f"}), "tie must not depend on input order");
    require(a.index == 1 && b.index == 0, "index must follow the input position of the chosen candidate");
}

/*
{
  "責務": "同点かつ同じ軌跡では入力位置が小さい候補が選ばれることを検査する",
  "処理": ["1: 同じ score と同じ moves の2候補で選択する", "2: 先に並んだ候補の位置が選ばれることを確かめる"],
  "副作用": "なし",
  "エラー": "検査に失敗したら runtime_error"
}
*/
void test_tie_break_by_position() {
    const std::vector<TrajectoryCandidate> candidates = {
        candidate({"2g2f"}, 0.5),
        candidate({"2g2f"}, 0.5),
    };
    const auto result = select_best_trajectory(candidates, TrajectoryLimits{});
    require(result.index == 0, "identical candidates must keep the earlier position");
}

/*
{
  "責務": "軌跡の手数が max_length で切り捨てられることを検査する",
  "処理": ["1: 5手の軌跡を max_length 3 で選ぶ", "2: 3手に切り捨てられていることを確かめる"],
  "副作用": "なし",
  "エラー": "検査に失敗したら runtime_error"
}
*/
void test_length_cap() {
    const std::vector<TrajectoryCandidate> candidates = {
        candidate({"a", "b", "c", "d", "e"}, 1.0),
    };
    const auto result = select_best_trajectory(candidates, TrajectoryLimits{.max_candidates = 8, .max_length = 3});
    require(result.moves == std::vector<std::string>({"a", "b", "c"}), "moves must be cut to max_length");
}

/*
{
  "責務": "候補数が max_candidates を超えた候補が比較されないことを検査する",
  "処理": ["1: 2番目の候補だけが優れる列を max_candidates 1 で選ぶ", "2: 先頭の候補が選ばれることを確かめる"],
  "副作用": "なし",
  "エラー": "検査に失敗したら runtime_error"
}
*/
void test_candidate_cap() {
    const std::vector<TrajectoryCandidate> candidates = {
        candidate({"7g7f"}, 0.1),
        candidate({"2g2f"}, 9.0),
    };
    const auto result = select_best_trajectory(candidates, TrajectoryLimits{.max_candidates = 1, .max_length = 4});
    require(result.index == 0, "candidates beyond max_candidates must not be compared");
}

/*
{
  "責務": "不正な上限と非有限な score が拒否されることを検査する",
  "処理": ["1: 上限 0 を拒否することを確かめる", "2: NaN の score を拒否することを確かめる"],
  "副作用": "なし",
  "エラー": "検査に失敗したら runtime_error"
}
*/
void test_invalid_inputs() {
    const std::vector<TrajectoryCandidate> candidates = {candidate({"7g7f"}, 0.1)};
    bool rejected_zero = false;
    try {
        (void)select_best_trajectory(candidates, TrajectoryLimits{.max_candidates = 0, .max_length = 4});
    } catch (const std::invalid_argument&) {
        rejected_zero = true;
    }
    require(rejected_zero, "zero max_candidates must be rejected");

    const std::vector<TrajectoryCandidate> nan_candidates = {
        candidate({"7g7f"}, std::numeric_limits<double>::quiet_NaN())};
    bool rejected_nan = false;
    try {
        (void)select_best_trajectory(nan_candidates, TrajectoryLimits{});
    } catch (const std::invalid_argument&) {
        rejected_nan = true;
    }
    require(rejected_nan, "NaN score must be rejected");
}

} // namespace

int main() {
    const char* current = "start";
    try {
        current = "empty";
        test_empty_candidates();
        current = "highest";
        test_highest_score_wins();
        current = "tie_moves";
        test_tie_break_by_moves();
        current = "tie_position";
        test_tie_break_by_position();
        current = "length_cap";
        test_length_cap();
        current = "candidate_cap";
        test_candidate_cap();
        current = "invalid";
        test_invalid_inputs();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_trajectory_selection_test failed in " << current << ": " << error.what() << "\n";
        return 1;
    }
    std::cout << "kadoka_trajectory_selection_test passed\n";
    return 0;
}
