#include "kadoka/ai_package/path_history.hpp"
#include "kadoka/path_evaluator/path_evaluator.hpp"
#include "kadoka/trainer_v1/trainer_v1.hpp"
#include "kadoka/training_sample/training_sample.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::path_evaluator;
using kadoka::shogi::ai_package::FullMovePathHistory;
using kadoka::shogi::ai_package::LastNMovePathHistory;
using kadoka::trainer_v1::KeyMode;
using kadoka::trainer_v1::TrainerV1;
using kadoka::training_sample::TrainingSample;

namespace {

constexpr const char* kStartSfen = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";
constexpr const char* kAfterFirstMove = "lnsgkgsnl/1r5b1/ppppppppp/9/9/2P6/PP1PPPPPP/1B5R1/LNSGKGSNL w - 2";

/*
{
  "責務": { "check": "検証結果を Release build でも省略せず、失敗を報告する" },
  "引数": { "condition": "検証結果", "message": "失敗時に表示する検証名" },
  "エラー": { "std::runtime_error": "condition が false の場合" }
}
*/
void check(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error("path-evaluator check failed: " + message);
    }
}

/*
{
  "責務": { "assert_invalid": "不正な入力が invalid_argument で拒否されることを確認する" },
  "引数": { "callback": "不正入力を実行する関数", "message": "失敗時に表示する検証名" },
  "エラー": { "std::runtime_error": "拒否されなかった場合" }
}
*/
template <class Callback> void assert_invalid(Callback&& callback, const std::string& message) {
    bool rejected = false;
    try {
        callback();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, message);
}

/*
{
  "責務": { "make_sample": "指定した局面・経路・選択を持つ検査済みの学習sampleを作る" },
  "引数": {
    "position_sfen": "現在局面",
    "moves_usi": "初期局面からの着手列",
    "side_to_move": "現在の手番",
    "chosen_move": "選んだ手"
  },
  "戻り値": { "sample": "候補 3c3d と 7c7d を持つ sample" }
}
*/
TrainingSample make_sample(const std::string& position_sfen, const std::vector<std::string>& moves_usi,
                           const std::string& side_to_move, const std::string& chosen_move) {
    TrainingSample sample;
    sample.format_id = "kadoka.path_history.full";
    sample.position_sfen = position_sfen;
    sample.moves_usi = moves_usi;
    sample.initial_position_sfen = moves_usi.empty() ? position_sfen : kStartSfen;
    sample.side_to_move = side_to_move;
    sample.candidates = {{"3c3d", 0.5}, {"7c7d", 0.5}};
    sample.chosen_move = chosen_move;
    sample.result = 1;
    sample.model_id = "test-model";
    sample.model_version = "1";
    return sample;
}

/*
{
  "責務": { "make_evaluator": "履歴付きと局面のみの学習器を sample で作り、評価器を組み立てる" },
  "処理": ["履歴付きの学習器に sample を入れる", "局面のみの学習器に sample を入れる", "情報源の順（履歴→局面）で評価器を作る"],
  "引数": { "samples": "学習に使う sample の一覧" },
  "戻り値": { "evaluator": "評価器" }
}
*/
PathAwareEvaluator make_evaluator(const std::vector<TrainingSample>& samples) {
    TrainerV1 by_history(KeyMode::history_aware);
    TrainerV1 by_position(KeyMode::position_only);
    for (const TrainingSample& sample : samples) {
        by_history.add(sample);
        by_position.add(sample);
    }
    std::vector<std::unique_ptr<PathFeatureSource>> sources;
    sources.push_back(std::make_unique<TrainerModelSource>(std::move(by_history)));
    sources.push_back(std::make_unique<TrainerModelSource>(std::move(by_position)));
    return PathAwareEvaluator(std::move(sources));
}

/*
{
  "責務": { "test_empty_model_falls_back_to_input_order": "空モデルでは全候補が同点になり入力順に残ることを確認する" },
  "処理": ["空の評価器で評価する", "情報源が empty で評価値が全て0、順が入力順であることを確かめる"]
}
*/
void test_empty_model_falls_back_to_input_order() {
    PathAwareEvaluator evaluator({});
    FullMovePathHistory history(kStartSfen);
    const std::vector<std::string> candidates = {"7g7f", "2g2f", "5g5f"};
    const EvaluationResult result = evaluator.evaluate(history, candidates);
    check(result.source == "empty", "empty model source");
    check(result.ranked.size() == 3, "empty model size");
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        check(result.ranked[i].move_usi == candidates[i], "empty model keeps input order");
        check(result.ranked[i].score == 0.0, "empty model score is zero");
    }
}

/*
{
  "責務": { "test_learned_history_ranks_chosen_move_first": "経路つきで学習した手が、同じ経路の評価で上位になることを確認する" },
  "処理": ["経路 7g7f を持つ sample で学習する", "同じ経路で評価する", "3c3d が先頭で、情報源が trainer_history、評価値が 2/3 と 1/3 であることを確かめる"]
}
*/
void test_learned_history_ranks_chosen_move_first() {
    const TrainingSample sample = make_sample(kAfterFirstMove, {"7g7f"}, "w", "3c3d");
    PathAwareEvaluator evaluator = make_evaluator({sample});
    FullMovePathHistory history(kStartSfen);
    history.record("7g7f", kAfterFirstMove);
    const std::vector<std::string> candidates = {"7c7d", "3c3d"};
    const EvaluationResult result = evaluator.evaluate(history, candidates);
    check(result.source == "trainer_history", "history source");
    check(result.ranked[0].move_usi == "3c3d", "chosen move first");
    check(result.ranked[1].move_usi == "7c7d", "other move second");
    // 件数1、k=2、平滑化の係数1のとき、選ばれた手は 2/3、選ばれなかった手は 1/3
    check(std::abs(result.ranked[0].score - 2.0 / 3.0) < 1e-12, "chosen score");
    check(std::abs(result.ranked[1].score - 1.0 / 3.0) < 1e-12, "unchosen score");
}

/*
{
  "責務": { "test_path_input_selects_source": "同じ局面でも経路が違えば履歴の統計が使われず、局面のみの統計へ退くことを確認する" },
  "処理": ["経路 7g7f で学習する", "保持着手列を0手にした履歴（同じ局面）で評価する", "情報源が trainer_position になることを確かめる"]
}
*/
void test_path_input_selects_source() {
    const TrainingSample sample = make_sample(kAfterFirstMove, {"7g7f"}, "w", "3c3d");
    PathAwareEvaluator evaluator = make_evaluator({sample});
    LastNMovePathHistory history(0, kAfterFirstMove);
    const EvaluationResult result = evaluator.evaluate(history, std::vector<std::string>{"7c7d", "3c3d"});
    check(result.source == "trainer_position", "position fallback source");
    check(result.ranked[0].move_usi == "3c3d", "position statistics rank chosen first");
}

/*
{
  "責務": { "test_unknown_position_is_empty": "学習していない局面では空モデルとして入力順になることを確認する" },
  "処理": ["別の局面の sample だけで学習する", "学習していない局面で評価する", "情報源が empty になることを確かめる"]
}
*/
void test_unknown_position_is_empty() {
    const TrainingSample sample = make_sample(kAfterFirstMove, {"7g7f"}, "w", "3c3d");
    PathAwareEvaluator evaluator = make_evaluator({sample});
    FullMovePathHistory history(kStartSfen);
    const EvaluationResult result = evaluator.evaluate(history, std::vector<std::string>{"2g2f", "7g7f"});
    check(result.source == "empty", "unknown position source");
    check(result.ranked[0].move_usi == "2g2f", "unknown position keeps order");
}

/*
{
  "責務": { "test_rejects_invalid_candidates": "空・重複・非合法な候補と不正な係数を拒否することを確認する" },
  "処理": ["空文字の候補を拒否する", "重複を拒否する", "合法でない手を拒否する", "係数が0・負・NaN の評価器を拒否する"]
}
*/
void test_rejects_invalid_candidates() {
    PathAwareEvaluator evaluator({});
    FullMovePathHistory history(kStartSfen);
    assert_invalid([&] { static_cast<void>(evaluator.evaluate(history, std::vector<std::string>{""})); },
                   "empty candidate");
    assert_invalid([&] { static_cast<void>(evaluator.evaluate(history, std::vector<std::string>{"7g7f", "7g7f"})); },
                   "duplicate candidate");
    // 先手の歩は7gから7hへ戻れないので、この局面では合法でない
    assert_invalid([&] { static_cast<void>(evaluator.evaluate(history, std::vector<std::string>{"7g7h"})); },
                   "illegal candidate");
    assert_invalid([] { PathAwareEvaluator bad({}, 0.0); }, "zero smoothing");
    assert_invalid([] { PathAwareEvaluator bad({}, -1.0); }, "negative smoothing");
    assert_invalid([] { PathAwareEvaluator bad({}, std::nan("")); }, "nan smoothing");
}

/*
{
  "責務": { "test_empty_candidates_return_empty_ranking": "候補が空なら空の順位と empty を返すことを確認する" },
  "処理": ["候補を空にして評価する", "順位が空で source が empty であることを確かめる"]
}
*/
void test_empty_candidates_return_empty_ranking() {
    PathAwareEvaluator evaluator({});
    FullMovePathHistory history(kStartSfen);
    const EvaluationResult result = evaluator.evaluate(history, std::vector<std::string>{});
    check(result.ranked.empty(), "empty candidates ranking");
    check(result.source == "empty", "empty candidates source");
}

/*
{
  "責務": { "test_tie_keeps_input_order": "同点の候補が入力順を保つことを確認する" },
  "処理": ["3c3d を選んだ sample で学習する", "残りの候補を入力順に並べて評価する", "同点の候補が入力順のままであることを確かめる"]
}
*/
void test_tie_keeps_input_order() {
    const TrainingSample sample = make_sample(kAfterFirstMove, {"7g7f"}, "w", "3c3d");
    PathAwareEvaluator evaluator = make_evaluator({sample});
    FullMovePathHistory history(kStartSfen);
    history.record("7g7f", kAfterFirstMove);
    // 白番の局面なので、選ばれていない 8c8d と 2c2d は同じ評価値（同点）になる
    const EvaluationResult result = evaluator.evaluate(history, std::vector<std::string>{"8c8d", "2c2d", "3c3d"});
    check(result.ranked[0].move_usi == "3c3d", "chosen move first in three candidates");
    check(result.ranked[1].move_usi == "8c8d", "tie keeps input order for second");
    check(result.ranked[2].move_usi == "2c2d", "tie keeps input order for third");
}

} // namespace

int main() {
    try {
        test_empty_model_falls_back_to_input_order();
        test_learned_history_ranks_chosen_move_first();
        test_path_input_selects_source();
        test_unknown_position_is_empty();
        test_rejects_invalid_candidates();
        test_empty_candidates_return_empty_ranking();
        test_tie_keeps_input_order();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "path_evaluator_test: all checks passed\n";
    return 0;
}
