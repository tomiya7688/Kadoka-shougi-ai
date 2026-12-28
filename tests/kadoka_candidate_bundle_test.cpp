#include "kadoka/relabel/candidate_bundle.hpp"
#include "kadoka/runtime/ai_backend.hpp"
#include "kadoka/runtime/player_api.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka;
using namespace kadoka::relabel;

// {
//   "責務": "check: 条件が偽ならテストを失敗させる",
//   "引数": {"condition": "検証条件", "message": "失敗理由"}
// }
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   "責務": "completed: 評価が得られた教師の入力を作る",
//   "引数": {"id": "教師 ID", "candidates": "候補手"},
//   "戻り値": "TeacherObservation"
// }
TeacherObservation completed(std::string id, std::vector<TeacherCandidate> candidates) {
    return {std::move(id), TeacherStatus::completed, std::move(candidates), std::nullopt};
}

// {
//   "責務": "expect_invalid: 契約違反の入力が拒否されることを確認する",
//   "引数": {"observations": "不正な入力"}
// }
void expect_invalid(const std::vector<TeacherObservation>& observations) {
    try {
        (void)build_candidate_bundle(observations);
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("invalid observations should be rejected");
}

// {
//   "責務": "test_mate_and_ties: 詰み評価の順序、尺度別 regret、同点の順位を検証する"
// }
void test_mate_and_ties() {
    const std::vector<TeacherObservation> input{completed("t", {{"a", CpScore{100}},
                                                                {"b", MateScore{5}},
                                                                {"c", MateScore{3}},
                                                                {"d", MateScore{-2}},
                                                                {"e", MateScore{-8}},
                                                                {"f", CpScore{100}},
                                                                {"g", CpScore{-50}}})};
    const auto bundle = build_candidate_bundle(input);
    const auto& ranked = bundle.teachers[0].candidates;
    const std::vector<std::string> order{"c", "b", "a", "f", "g", "e", "d"};
    const std::vector<std::size_t> ranks{1, 2, 3, 3, 5, 6, 7};
    for (std::size_t i = 0; i < order.size(); ++i)
        check(ranked[i].move_usi == order[i] && ranked[i].rank == ranks[i], "mate and tie ranking");
    check(ranked[0].mate_ply_regret == 0 && ranked[1].mate_ply_regret == 2, "winning mate regret");
    check(ranked[5].mate_ply_regret == 0 && ranked[6].mate_ply_regret == 6, "losing mate regret");
    check(ranked[2].cp_regret == 0 && ranked[4].cp_regret == 150, "cp regret");
    check(!ranked[0].cp_regret && !ranked[2].mate_ply_regret && !ranked[2].wdl_regret, "scales stay separate");
    check(!bundle.agreement.value(), "one teacher has no agreement");

    const auto wdl = build_candidate_bundle(std::vector<TeacherObservation>{
        completed("w", {{"a", WdlScore{500, 0, 500}}, {"b", WdlScore{0, 100, 0}}, {"c", WdlScore{600, 0, 400}}})});
    const auto& w = wdl.teachers[0].candidates;
    check(w[0].move_usi == "c" && w[1].rank == 2 && w[2].rank == 2, "equal expected scores tie across totals");
    check(std::abs(*w[1].wdl_regret - 0.1) < 1e-12, "wdl regret");
}

// {
//   "責務": "test_missing_and_failed: 欠損と失敗の区別、監査の数、合意度を検証する"
// }
void test_missing_and_failed() {
    const std::vector<TeacherObservation> input{
        completed("a", {{"7g7f", CpScore{30}}, {"2g2f", CpScore{10}}}),
        completed("b", {{"7g7f", WdlScore{600, 0, 400}}}),
        completed("c", {{"2g2f", MateScore{7}}}),
        {"d", TeacherStatus::missing, {}, std::nullopt},
        {"e", TeacherStatus::failed, {}, "timeout"},
        completed("f", {}),
    };
    const auto bundle = build_candidate_bundle(input);
    const auto& audit = bundle.audit;
    check(audit.teachers == 6 && audit.completed_teachers == 3 && audit.missing_teachers == 2 &&
              audit.failed_teachers == 1,
          "teacher audit");
    check(audit.rated_cells == 4 && audit.unrated_cells == 2 && audit.missing_cells == 4 && audit.failed_cells == 2,
          "cell audit");
    for (const auto& move : bundle.moves)
        check(move.rated + move.unrated + move.missing + move.failed == audit.teachers, "cells add up");
    check(bundle.agreement.ranking_teachers == 3 && bundle.agreement.supporters == 2 &&
              bundle.agreement.moves == std::vector<std::string>{"7g7f"},
          "missing and failed teachers are excluded from the agreement denominator");
    check(std::abs(*bundle.agreement.value() - 2.0 / 3.0) < 1e-12, "agreement value");

    const auto none = build_candidate_bundle(std::vector<TeacherObservation>{input[3], input[4]});
    check(none.moves.empty() && none.agreement.moves.empty() && !none.agreement.value(), "no ratings, no agreement");

    const auto tied =
        build_candidate_bundle(std::vector<TeacherObservation>{completed("a", {{"x", CpScore{1}}, {"y", CpScore{1}}}),
                                                               completed("b", {{"x", CpScore{9}}, {"y", CpScore{9}}})});
    check(tied.agreement.moves == std::vector<std::string>{"x", "y"} && tied.agreement.supporters == 2,
          "tied top moves are all reported");

    expect_invalid({});
    expect_invalid({input[3], input[3]});
    expect_invalid({completed("", {})});
    expect_invalid({completed("a", {{"x", CpScore{1}}, {"x", CpScore{2}}})});
    expect_invalid({completed("a", {{"", CpScore{1}}})});
    expect_invalid({completed("a", {{"x", MateScore{0}}})});
    expect_invalid({completed("a", {{"x", WdlScore{}}})});
    expect_invalid({completed("a", {{"x", WdlScore{1000001, 0, 0}}})});
    expect_invalid({completed("a", {{"x", WdlScore{1, 0, 0}}, {"y", CpScore{1}}})});
    expect_invalid({{"a", TeacherStatus::failed, {{"x", CpScore{1}}}, std::nullopt}});
}

// {
//   "責務": "describe: 集約結果の比較用の文字列を作る",
//   "引数": {"bundle": "集約結果"},
//   "戻り値": "順位と合意度を並べた文字列"
// }
std::string describe(const CandidateBundle& bundle) {
    std::string text;
    for (const auto& teacher : bundle.teachers) {
        text += teacher.teacher_id + ':';
        for (const auto& c : teacher.candidates)
            text += c.move_usi + '=' + std::to_string(c.rank) + ',';
    }
    for (const auto& move : bundle.agreement.moves)
        text += move + ';';
    return text + std::to_string(bundle.agreement.supporters) + '/' + std::to_string(bundle.agreement.ranking_teachers);
}

// {
//   "責務": "test_order_invariance: 教師と候補の入力順を入れ替えても結果が同じことを検証する"
// }
void test_order_invariance() {
    std::vector<TeacherObservation> input{completed("c", {{"x", CpScore{1}}, {"y", CpScore{2}}}),
                                          completed("a", {{"y", MateScore{3}}, {"x", CpScore{5}}}),
                                          {"b", TeacherStatus::failed, {}, "error"}};
    const std::string expected = describe(build_candidate_bundle(input));
    std::sort(input.begin(), input.end(), [](const auto& l, const auto& r) { return l.teacher_id < r.teacher_id; });
    do {
        auto reversed = input;
        for (auto& teacher : reversed)
            std::reverse(teacher.candidates.begin(), teacher.candidates.end());
        check(describe(build_candidate_bundle(input)) == expected, "teacher order");
        check(describe(build_candidate_bundle(reversed)) == expected, "candidate order");
    } while (std::next_permutation(input.begin(), input.end(),
                                   [](const auto& l, const auto& r) { return l.teacher_id < r.teacher_id; }));
}

// {
//   "責務": "test_record_adapter: 既存の RelabelRecord を変えずに状態と cp を引き継ぐことを検証する"
// }
void test_record_adapter() {
    const auto make = [](std::string move_usi, const std::int32_t score, const shogi::EngineAction action) {
        return shogi::runtime::FunctionAIBackend(shogi::runtime::AIBackendKind::Native, "fixture",
                                                 [=](const shogi::Position&, const shogi::SearchLimits&) {
                                                     shogi::SearchResult result;
                                                     result.best_move = shogi::runtime::move_from_usi(move_usi);
                                                     result.score_cp = score;
                                                     result.action = action;
                                                     return result;
                                                 });
    };
    auto normal = make("7g7f", 35, shogi::EngineAction::Move);
    auto illegal = make("5e5d", 0, shogi::EngineAction::Move);
    auto resign = make("7g7f", 0, shogi::EngineAction::Resign);
    const std::vector<RelabelEvaluator> evaluators{{{"p1"}, "v", "h", &normal, std::nullopt},
                                                   {{"p2"}, "v", "h", &illegal, std::nullopt},
                                                   {{"p3"}, "v", "h", &resign, std::nullopt}};
    RelabelSource source{"d", "r", "s", shogi::Position::startpos().to_sfen(), std::nullopt, std::nullopt};
    const auto record = evaluate_relabel_sample(source, evaluators);
    const auto observations = observations_from_record(record);
    check(observations.size() == 3 && observations[0].status == TeacherStatus::completed &&
              observations[0].candidates.at(0).move_usi == "7g7f" &&
              std::get<CpScore>(observations[0].candidates.at(0).score).cp == 35,
          "completed evaluation keeps move and cp");
    check(observations[1].status == TeacherStatus::failed && observations[1].error, "illegal move is a failure");
    check(observations[2].status == TeacherStatus::missing, "resignation is missing, not a failure");
    check(record.evaluations[0].search_result->score_cp == 35, "record is unchanged");

    source.position_sfen = "9/9/9/9/9/9/9/9/9 b - 1";
    for (const auto& item : observations_from_record(evaluate_relabel_sample(source, evaluators)))
        check(item.status == TeacherStatus::missing, "no legal moves is missing");
}

// {
//   "責務": "test_fixed_seed_comparison: 生 cp 平均と順位集約を固定 seed の入力で比べる",
//   "処理": [
//     "seed 563 で 3 教師 4 手の 200 局面を作る",
//     "3 人目の cp を 1 倍と 20 倍にして、生平均の選択と順位集約の支持最多手を比べる"
//   ],
//   "補足": "棋力の比較ではなく、尺度の変化に対する選択の安定性だけを測る"
// }
void test_fixed_seed_comparison() {
    std::mt19937 random(563);
    const std::vector<std::string> moves{"a", "b", "c", "d"};
    int raw_changed = 0;
    int bundle_changed = 0;
    int raw_differs_from_bundle = 0;
    constexpr int positions = 200;
    for (int position = 0; position < positions; ++position) {
        int scores[3][4];
        for (auto& teacher : scores)
            for (int& score : teacher)
                score = static_cast<int>(random() % 201U) - 100;
        std::string raw[2];
        std::string ranked[2];
        for (int variant = 0; variant < 2; ++variant) {
            std::vector<TeacherObservation> input;
            int sums[4]{};
            for (int t = 0; t < 3; ++t) {
                const int scale = (variant == 1 && t == 2) ? 20 : 1;
                std::vector<TeacherCandidate> candidates;
                for (int m = 0; m < 4; ++m) {
                    candidates.push_back({moves[m], CpScore{scores[t][m] * scale}});
                    sums[m] += scores[t][m] * scale;
                }
                input.push_back(completed(std::to_string(t), std::move(candidates)));
            }
            raw[variant] = moves[static_cast<std::size_t>(std::max_element(sums, sums + 4) - sums)];
            ranked[variant] = build_candidate_bundle(input).agreement.moves.front();
        }
        raw_changed += raw[0] != raw[1];
        bundle_changed += ranked[0] != ranked[1];
        raw_differs_from_bundle += raw[0] != ranked[0];
    }
    std::cout << "positions=" << positions << " raw_changed=" << raw_changed << " bundle_changed=" << bundle_changed
              << " raw_differs_from_bundle=" << raw_differs_from_bundle << '\n';
    check(bundle_changed == 0, "rank aggregation must be scale invariant");
    check(raw_changed > 0, "the fixture must expose scale sensitivity of the raw mean");
}

// {
//   "責務": "main: 全ての検査を実行する",
//   "戻り値": "0 は成功、1 は失敗"
// }
int main() {
    try {
        test_mate_and_ties();
        test_missing_and_failed();
        test_order_invariance();
        test_record_adapter();
        test_fixed_seed_comparison();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
