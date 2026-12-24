#include "kadoka/ai_package/path_history.hpp"
#include "kadoka/path_aware/candidate_evaluator.hpp"

#include <cstddef>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

using kadoka::path_aware::CandidateScore;
using kadoka::path_aware::extract_path_features;
using kadoka::path_aware::LinearWeights;
using kadoka::path_aware::PathAwareEvaluator;
using kadoka::path_aware::PathFeatures;
using kadoka::path_aware::rank_candidates;
using kadoka::shogi::ai_package::FullMovePathHistory;

namespace {

constexpr const char* kStartSfen = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";
constexpr const char* kFinalSfen = "final-position";

/*
{
  "責務": {
    "check": "Release buildでも検証を省略せず失敗を報告する"
  },
  "引数": {
    "condition": "検証結果"
  },
  "エラー": "falseならstd::runtime_error"
}
*/
void check(bool condition) {
    if (!condition) {
        throw std::runtime_error("path-aware evaluator check failed");
    }
}

/*
{
  "責務": {
    "assert_invalid": "不正な入力がinvalid_argumentで拒否されることを確認する"
  },
  "引数": {
    "callback": "不正入力を実行する関数"
  },
  "エラー": "拒否されなければstd::runtime_error"
}
*/
template <class Callback> void assert_invalid(Callback&& callback) {
    bool rejected = false;
    try {
        callback();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected);
}

/*
{
  "責務": {
    "make_history": "指定した着手列を持つ全手履歴を作る"
  },
  "引数": {
    "moves": "記録するUSI着手列"
  },
  "戻り値": "現在局面が kFinalSfen の全手履歴",
  "副作用": "なし"
}
*/
FullMovePathHistory make_history(const std::vector<std::string>& moves) {
    FullMovePathHistory history{kStartSfen};
    for (const std::string& move : moves) {
        history.record(move, kFinalSfen);
    }
    return history;
}

/*
{
  "責務": {
    "test_fallback_without_model": "空モデルでは中立値を返し、入力順で順位付けする"
  },
  "処理": [
    "係数なしの評価器を作る",
    "全候補が0.0・from_model=falseであることを確認する",
    "順位が入力順のままであることを確認する"
  ],
  "戻り値": [],
  "副作用": "なし"
}
*/
void test_fallback_without_model() {
    const FullMovePathHistory history = make_history({"7g7f", "3c3d"});
    const PathAwareEvaluator evaluator{};
    check(!evaluator.has_model());

    const std::vector<std::string> candidates{"2g2f", "7g7f", "3c3d"};
    const std::vector<CandidateScore> scores = evaluator.evaluate(history, candidates);
    check(scores.size() == candidates.size());
    for (std::size_t index = 0; index < scores.size(); ++index) {
        check(scores[index].move_usi == candidates[index]);
        check(scores[index].score == 0.0);
        check(!scores[index].from_model);
    }

    const std::vector<CandidateScore> ranked = rank_candidates(evaluator, history, candidates);
    for (std::size_t index = 0; index < ranked.size(); ++index) {
        check(ranked[index].move_usi == candidates[index]);
    }
}

/*
{
  "責務": {
    "test_history_feature_hook": "経路から候補手の出現回数と直前着手を取り出す"
  },
  "処理": [
    "7g7fを2回指した経路を作る",
    "出現回数と直前着手を確認する",
    "空経路では0・falseになることを確認する"
  ],
  "戻り値": [],
  "副作用": "なし"
}
*/
void test_history_feature_hook() {
    const FullMovePathHistory history = make_history({"7g7f", "3c3d", "7g7f"});
    const PathFeatures repeated = extract_path_features(history, "7g7f");
    check(repeated.repeat_count == 2);
    check(repeated.is_last_move);

    const PathFeatures other = extract_path_features(history, "3c3d");
    check(other.repeat_count == 1);
    check(!other.is_last_move);

    const FullMovePathHistory empty = make_history({});
    const PathFeatures none = extract_path_features(empty, "7g7f");
    check(none.repeat_count == 0);
    check(!none.is_last_move);
}

/*
{
  "責務": {
    "test_path_input_changes_score": "同じ現在局面でも経路が違えば評価値が変わる"
  },
  "処理": [
    "同じ現在局面で経路だけ違う2つの履歴を作る",
    "同じ候補手の評価値が異なることを確認する"
  ],
  "戻り値": [],
  "副作用": "なし"
}
*/
void test_path_input_changes_score() {
    const LinearWeights weights{0.0, 1.0, 0.0};
    const PathAwareEvaluator evaluator{weights};
    check(evaluator.has_model());

    const FullMovePathHistory repeated = make_history({"7g7f", "3c3d", "7g7f"});
    const FullMovePathHistory direct = make_history({"2g2f"});
    check(repeated.current_position_sfen() == direct.current_position_sfen());

    const std::vector<std::string> candidates{"7g7f"};
    const double repeated_score = evaluator.evaluate(repeated, candidates)[0].score;
    const double direct_score = evaluator.evaluate(direct, candidates)[0].score;
    check(repeated_score == 2.0);
    check(direct_score == 0.0);
    check(evaluator.evaluate(repeated, candidates)[0].from_model);
}

/*
{
  "責務": {
    "test_model_ranking": "線形モデルの評価値で候補を降順に並べ、同点は入力順を保つ"
  },
  "処理": [
    "直前着手7g7fの経路を作る",
    "係数で候補を評価する",
    "降順と同点の入力順を確認する",
    "同じ入力で結果が変わらないことを確認する"
  ],
  "戻り値": [],
  "副作用": "なし"
}
*/
void test_model_ranking() {
    const FullMovePathHistory history = make_history({"7g7f", "3c3d", "7g7f"});
    const PathAwareEvaluator evaluator{LinearWeights{0.5, 1.0, -2.0}};

    /* 7g7f: 0.5 + 2*1.0 - 2.0 = 0.5, 3c3d: 0.5 + 1*1.0 = 1.5, 2g2f: 0.5 */
    const std::vector<std::string> candidates{"7g7f", "3c3d", "2g2f"};
    const std::vector<CandidateScore> ranked = rank_candidates(evaluator, history, candidates);
    check(ranked.size() == 3);
    check(ranked[0].move_usi == "3c3d" && ranked[0].score == 1.5);
    check(ranked[1].move_usi == "7g7f" && ranked[1].score == 0.5);
    check(ranked[2].move_usi == "2g2f" && ranked[2].score == 0.5);
    check(ranked[0].from_model && ranked[1].from_model && ranked[2].from_model);

    const std::vector<CandidateScore> again = rank_candidates(evaluator, history, candidates);
    check(again == ranked);
}

/*
{
  "責務": {
    "test_invalid_inputs": "空の候補手・空の特徴量要求・非有限の係数を拒否する"
  },
  "処理": [
    "空の候補手を評価すると拒否される",
    "空の候補手で特徴量を取ると拒否される",
    "NaNの係数を拒否する"
  ],
  "戻り値": [],
  "副作用": "なし"
}
*/
void test_invalid_inputs() {
    const FullMovePathHistory history = make_history({"7g7f"});
    const PathAwareEvaluator evaluator{LinearWeights{0.0, 1.0, 0.0}};

    assert_invalid([&] { (void)evaluator.evaluate(history, {"7g7f", ""}); });
    assert_invalid([&] { (void)extract_path_features(history, ""); });
    assert_invalid(
        [&] { (void)PathAwareEvaluator{LinearWeights{std::numeric_limits<double>::quiet_NaN(), 0.0, 0.0}}; });
    assert_invalid([&] { (void)PathAwareEvaluator{LinearWeights{0.0, std::numeric_limits<double>::infinity(), 0.0}}; });
}

/*
{
  "責務": {
    "test_overflow_rejected": "有限な係数でも和が無限大になる評価を拒否する"
  },
  "処理": [
    "係数が有限だが2倍すると無限大になる評価器を作る",
    "出現回数2の候補手を評価すると拒否されることを確認する",
    "順位付けでも同じ例外が送出されることを確認する"
  ],
  "戻り値": [],
  "副作用": "なし"
}
*/
void test_overflow_rejected() {
    const FullMovePathHistory history = make_history({"7g7f", "7g7f"});
    const PathAwareEvaluator evaluator{LinearWeights{0.0, std::numeric_limits<double>::max(), 0.0}};
    const std::vector<std::string> candidates{"7g7f"};

    assert_invalid([&] { (void)evaluator.evaluate(history, candidates); });
    assert_invalid([&] { (void)rank_candidates(evaluator, history, candidates); });
}

} // namespace

int main() {
    try {
        test_fallback_without_model();
        test_history_feature_hook();
        test_path_input_changes_score();
        test_model_ranking();
        test_invalid_inputs();
        test_overflow_rejected();
    } catch (const std::exception&) {
        return 1;
    }
    return 0;
}
