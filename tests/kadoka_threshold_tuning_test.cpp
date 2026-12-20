#include "kadoka/tuning/threshold_tuning.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::shogi::training::BadMoveCandidateInput;
using kadoka::shogi::training::BadMoveThresholds;
using kadoka::tuning::bad_move_f1;
using kadoka::tuning::CandidateSelection;
using kadoka::tuning::GameSplit;
using kadoka::tuning::GridSearchStrategy;
using kadoka::tuning::LabeledPosition;
using kadoka::tuning::ParameterSpace;
using kadoka::tuning::ParameterValue;
using kadoka::tuning::RandomSearchStrategy;
using kadoka::tuning::ThresholdSpaceOptions;
using kadoka::tuning::ThresholdTuningInput;
using kadoka::tuning::ThresholdTuningRecord;

// {
//   責務: [require: Releaseでも条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [expect_invalid: 処理が不正入力として拒否されることを確認する],
//   処理: [1: 処理を実行する] [2: invalid_argumentが送出されることを確認する],
//   引数: [action: 検査する処理] [message: 失敗理由],
//   戻り値: [],
//   エラー: [拒否されない場合はruntime_error]
// }
template <typename Action> void expect_invalid(const Action& action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [make_synthetic: 既知の閾値 300cp で正解が決まる合成データを作る],
//   処理: [1: 8対局×8手を作る] [2: 評価の急落量を 0,100,...,500 の周期で与える] [3: 急落量300以上を正解にする] [4: 駒損と玉の安全度は0にする],
//   引数: [inputs: 入力の出力先] [truth: 正解の出力先],
//   戻り値: []
// }
void make_synthetic(std::vector<BadMoveCandidateInput>& inputs, std::vector<LabeledPosition>& truth) {
    for (int game = 0; game < 8; ++game) {
        for (std::uint64_t ply = 1; ply <= 8; ++ply) {
            const double drop = 100.0 * static_cast<double>((ply + static_cast<std::uint64_t>(game)) % 6);
            BadMoveCandidateInput input;
            input.game_id = "g" + std::to_string(game);
            input.ply = ply;
            input.eval_before_cp = 1000.0;
            input.eval_after_cp = 1000.0 - drop;
            input.material_loss = 0.0;
            input.king_safety_drop_cp = 0.0;
            input.confidence = 0.9;
            input.provenance = "synthetic";
            inputs.push_back(input);
            if (drop >= 300.0)
                truth.push_back(LabeledPosition{input.game_id, ply});
        }
    }
}

// {
//   責務: [make_tuning_input: 合成データから閾値調整の入力を作る],
//   処理: [1: 合成データを入れる] [2: 既定閾値の周りの探索空間を作る] [3: seed と件数を与える],
//   引数: [seed: seed] [count: 候補の最大件数],
//   戻り値: [ThresholdTuningInput: 調整の入力]
// }
ThresholdTuningInput make_tuning_input(const std::uint64_t seed, const std::size_t count) {
    ThresholdTuningInput input;
    input.strategy_name = "grid";
    make_synthetic(input.inputs, input.truth);
    input.space = kadoka::tuning::make_bad_move_threshold_space(BadMoveThresholds{}, ThresholdSpaceOptions{});
    input.candidate_count = count;
    input.seed = seed;
    input.train_ratio = 0.625;
    return input;
}

// {
//   責務: [test_space: 既定閾値の周りの探索空間と、その不正入力の拒否を確認する],
//   処理: [1: 既定値の周りの範囲と分割数を確認する] [2: 相対幅・分割数・負の閾値を拒否する],
//   引数: [],
//   戻り値: [],
//   エラー: [期待と違う場合はruntime_error]
// }
void test_space() {
    const ParameterSpace space =
        kadoka::tuning::make_bad_move_threshold_space(BadMoveThresholds{}, ThresholdSpaceOptions{});
    require(space.parameters.size() == 3, "threshold space must have three parameters");
    require(space.parameters[0].name == "eval_drop_threshold_cp", "first parameter must be eval drop");
    require(std::abs(space.parameters[0].min - 150.0) < 1e-9 && std::abs(space.parameters[0].max - 450.0) < 1e-9,
            "eval drop range must be default * [0.5, 1.5]");
    require(space.parameters[1].name == "material_loss_threshold", "second parameter must be material loss");
    require(space.parameters[2].name == "king_safety_drop_threshold_cp", "third parameter must be king safety");
    require(space.parameters[2].steps == 5, "default steps must be 5");
    kadoka::tuning::validate_threshold_space(space);

    expect_invalid(
        [] { kadoka::tuning::make_bad_move_threshold_space(BadMoveThresholds{}, ThresholdSpaceOptions{1.0, 5}); },
        "relative width 1 must be rejected");
    expect_invalid(
        [] { kadoka::tuning::make_bad_move_threshold_space(BadMoveThresholds{}, ThresholdSpaceOptions{0.5, 0}); },
        "zero steps must be rejected");
    expect_invalid(
        [] {
            BadMoveThresholds negative;
            negative.material_loss_threshold = -1.0;
            kadoka::tuning::make_bad_move_threshold_space(negative, ThresholdSpaceOptions{});
        },
        "negative center must be rejected");
}

// {
//   責務: [test_thresholds_from_values: 候補の値から閾値を作る処理の不正入力の拒否を確認する],
//   処理: [1: 正しい3つの値から閾値を作る] [2: 不足・重複・未知の名前を拒否する],
//   引数: [],
//   戻り値: [],
//   エラー: [期待と違う場合はruntime_error]
// }
void test_thresholds_from_values() {
    const std::vector<ParameterValue> values{
        {"eval_drop_threshold_cp", 250.0}, {"material_loss_threshold", 2.0}, {"king_safety_drop_threshold_cp", 120.0}};
    const BadMoveThresholds thresholds = kadoka::tuning::thresholds_from_values(values);
    require(thresholds.eval_drop_threshold_cp == 250.0, "eval threshold must be copied");
    require(thresholds.material_loss_threshold == 2.0, "material threshold must be copied");
    require(thresholds.king_safety_drop_threshold_cp == 120.0, "king threshold must be copied");

    expect_invalid(
        [] {
            kadoka::tuning::thresholds_from_values(
                std::vector<ParameterValue>{{"eval_drop_threshold_cp", 1.0}, {"material_loss_threshold", 1.0}});
        },
        "missing name must be rejected");
    expect_invalid(
        [] {
            kadoka::tuning::thresholds_from_values(std::vector<ParameterValue>{{"eval_drop_threshold_cp", 1.0},
                                                                               {"eval_drop_threshold_cp", 2.0},
                                                                               {"king_safety_drop_threshold_cp", 1.0}});
        },
        "duplicate name must be rejected");
    expect_invalid(
        [] {
            kadoka::tuning::thresholds_from_values(std::vector<ParameterValue>{
                {"unknown", 1.0}, {"material_loss_threshold", 1.0}, {"king_safety_drop_threshold_cp", 1.0}});
        },
        "unknown name must be rejected");
}

// {
//   責務: [test_split: 対局単位の分割が決定的で、両側が空でないことを確認する],
//   処理: [1: 同じ seed で同じ分割になること] [2: 学習用と検証用が重なりなく全対局を覆うこと] [3: 対局2件未満と不正な割合を拒否する],
//   引数: [],
//   戻り値: [],
//   エラー: [期待と違う場合はruntime_error]
// }
void test_split() {
    std::vector<std::string> games;
    for (int i = 0; i < 8; ++i)
        games.push_back("g" + std::to_string(i));

    const GameSplit first = kadoka::tuning::split_games(games, 11, 0.625);
    const GameSplit second = kadoka::tuning::split_games(games, 11, 0.625);
    require(first.train_games == second.train_games, "same seed must give the same train games");
    require(first.validation_games == second.validation_games, "same seed must give the same validation games");
    require(first.train_games.size() == 5 && first.validation_games.size() == 3, "8 games at 0.625 must split 5/3");

    std::vector<std::string> all = first.train_games;
    all.insert(all.end(), first.validation_games.begin(), first.validation_games.end());
    std::sort(all.begin(), all.end());
    require(all == games, "split must cover every game exactly once");

    // 割合が小さくても両側が1件以上になるよう丸める
    const GameSplit clamped = kadoka::tuning::split_games(games, 3, 0.01);
    require(clamped.train_games.size() == 1 && clamped.validation_games.size() == 7, "train side must keep one game");

    expect_invalid([&games] { kadoka::tuning::split_games(games, 1, 0.0); }, "ratio 0 must be rejected");
    expect_invalid([&games] { kadoka::tuning::split_games(games, 1, 1.0); }, "ratio 1 must be rejected");
    expect_invalid([] { kadoka::tuning::split_games(std::vector<std::string>{"only"}, 1, 0.5); },
                   "one game must be rejected");
}

// {
//   責務: [test_f1: 正解に対する F1 の計算を確認する],
//   処理: [1: 一部一致の既知の値を確認する] [2: 完全一致で1になることを確認する] [3: 正解も予測もなければ0になることを確認する],
//   引数: [],
//   戻り値: [],
//   エラー: [期待と違う場合はruntime_error]
// }
void test_f1() {
    std::vector<BadMoveCandidateInput> inputs;
    BadMoveCandidateInput a;
    a.game_id = "a";
    a.ply = 1;
    a.eval_before_cp = 500.0;
    a.eval_after_cp = 0.0;
    a.confidence = 1.0;
    inputs.push_back(a);
    // 予測は {a1, a2}（急落 500 と 400 は閾値 300 以上）、正解は {a1, a3}（a3 の急落 100 は閾値未満）。
    // 一致は a1 の1件なので F1 = 2*1/(2+2) = 0.5
    BadMoveCandidateInput b = a;
    b.ply = 2;
    b.eval_after_cp = 100.0;
    inputs.push_back(b);
    BadMoveCandidateInput c = a;
    c.ply = 3;
    c.eval_before_cp = 400.0;
    c.eval_after_cp = 300.0;
    inputs.push_back(c);
    const std::vector<LabeledPosition> truth{{"a", 1}, {"a", 3}};
    const BadMoveThresholds thresholds{300.0, 1.0, 200.0};
    require(std::abs(bad_move_f1(inputs, truth, thresholds) - 0.5) < 1e-12, "partial overlap must give F1 0.5");
    require(bad_move_f1({}, {}, thresholds) == 0.0, "no positives must give F1 0");
}

// {
//   責務: [test_selection: 目的関数の有限性による失格と同点の選択を確認する],
//   処理: [1: 有限でない候補を失格にし数えること] [2: 同点は index が小さい方を選ぶこと] [3: 有限な候補が無ければ選ばないこと],
//   引数: [],
//   戻り値: [],
//   エラー: [期待と違う場合はruntime_error]
// }
void test_selection() {
    std::vector<kadoka::tuning::CandidateConfig> candidates;
    for (std::size_t i = 0; i < 4; ++i) {
        kadoka::tuning::CandidateConfig candidate;
        candidate.index = i;
        candidate.values = {{"eval_drop_threshold_cp", 100.0 + static_cast<double>(i)},
                            {"material_loss_threshold", 1.0},
                            {"king_safety_drop_threshold_cp", 100.0}};
        candidates.push_back(candidate);
    }
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    const CandidateSelection selection =
        kadoka::tuning::select_candidate(candidates, [&](const BadMoveThresholds& thresholds) {
            if (thresholds.eval_drop_threshold_cp == 100.0)
                return nan;
            if (thresholds.eval_drop_threshold_cp == 102.0)
                return inf;
            return 0.5; // 候補1と3は同点
        });
    require(selection.disqualified_count == 2, "NaN and infinity candidates must be disqualified");
    require(selection.best_index.has_value() && *selection.best_index == 1, "tie must choose the smaller index");
    require(selection.best_score == 0.5, "best score must be recorded");

    const CandidateSelection none =
        kadoka::tuning::select_candidate(candidates, [&](const BadMoveThresholds&) { return nan; });
    require(!none.best_index.has_value(), "all disqualified must give no best index");
    require(none.disqualified_count == candidates.size(), "all candidates must be counted as disqualified");
}

// {
//   責務: [test_tuning: 既知の閾値付近が選ばれ、検証用スコアが記録されることを確認する],
//   処理: [1: 格子で調整し、選んだ急落閾値が正解の閾値 300 付近（225 か 300）であることを確認する]
//        [2: 学習用の最良が1.0であること] [3: 検証用スコアが記録されること] [4: 件数と空間が記録されること],
//   引数: [],
//   戻り値: [],
//   エラー: [期待と違う場合はruntime_error]
// }
void test_tuning_grid() {
    const ThresholdTuningInput input = make_tuning_input(5, 1000);
    const ThresholdTuningRecord record = kadoka::tuning::tune_bad_move_thresholds(input, GridSearchStrategy{});
    require(record.candidate_count == 125, "5 steps for 3 parameters must give 125 candidates");
    require(record.disqualified_count == 0, "F1 candidates must not be disqualified");
    require(record.train_best_score == 1.0, "a known threshold must reach F1 1.0 on the training games");
    require(record.selected_values.size() == 3, "selected values must cover all three thresholds");
    require(record.selected_values[0].name == "eval_drop_threshold_cp", "selected values must keep space order");
    const double eval = record.selected_values[0].value;
    require(eval == 225.0 || eval == 300.0, "selected eval threshold must be near the known 300 cp");
    require(record.validation_score == 1.0, "validation score must be recorded for the selected values");
    require(record.validation_game_count == 3 && record.train_game_count == 5, "split sizes must be recorded");
    require(record.seed == 5, "seed must be recorded");
}

// {
//   責務: [test_reproducibility: 同じ seed と同じ入力から同じ記録が再現されることを確認する],
//   処理: [1: 乱数戦略で2回調整して JSON が一致すること] [2: 格子でも一致すること] [3: 記録の JSON に出所の項目が含まれること],
//   引数: [],
//   戻り値: [],
//   エラー: [期待と違う場合はruntime_error]
// }
void test_reproducibility() {
    const ThresholdTuningInput input = make_tuning_input(42, 64);
    const std::string first =
        kadoka::tuning::to_json(kadoka::tuning::tune_bad_move_thresholds(input, RandomSearchStrategy{}));
    const std::string second =
        kadoka::tuning::to_json(kadoka::tuning::tune_bad_move_thresholds(input, RandomSearchStrategy{}));
    require(first == second, "same seed must reproduce the same random record");

    const std::string grid_first =
        kadoka::tuning::to_json(kadoka::tuning::tune_bad_move_thresholds(input, GridSearchStrategy{}));
    const std::string grid_second =
        kadoka::tuning::to_json(kadoka::tuning::tune_bad_move_thresholds(input, GridSearchStrategy{}));
    require(grid_first == grid_second, "same input must reproduce the same grid record");

    require(first.find("\"objective\": \"bad_move_f1\"") != std::string::npos, "objective must be written");
    require(first.find("\"seed\": 42") != std::string::npos, "seed must be written");
    require(first.find("\"validation_score\"") != std::string::npos, "validation score must be written");
    require(first.find("\"search_space\"") != std::string::npos, "search space must be written");
}

// {
//   責務: [test_invalid_input: 不正な調整入力の拒否を確認する],
//   処理: [1: 候補件数0を拒否する] [2: 閾値以外のパラメータを含む空間を拒否する],
//   引数: [],
//   戻り値: [],
//   エラー: [拒否されない場合はruntime_error]
// }
void test_invalid_input() {
    ThresholdTuningInput zero = make_tuning_input(1, 0);
    expect_invalid([&zero] { kadoka::tuning::tune_bad_move_thresholds(zero, GridSearchStrategy{}); },
                   "zero candidates must be rejected");

    ThresholdTuningInput other = make_tuning_input(1, 10);
    other.space.parameters[0].name = "unknown_threshold";
    expect_invalid([&other] { kadoka::tuning::tune_bad_move_thresholds(other, GridSearchStrategy{}); },
                   "unknown parameter name must be rejected");
}

// {
//   責務: [test_json_escape: 記録の文字列がJSONとして正しくエスケープされることを確認する],
//   処理: [1: 引用符を含む戦略名を書く] [2: エスケープされた形で出ることを確認する],
//   引数: [],
//   戻り値: [],
//   エラー: [期待と違う場合はruntime_error]
// }
void test_json_escape() {
    ThresholdTuningInput input = make_tuning_input(2, 8);
    input.strategy_name = "a\"b";
    const std::string json =
        kadoka::tuning::to_json(kadoka::tuning::tune_bad_move_thresholds(input, GridSearchStrategy{}));
    require(json.find("\"strategy\": \"a\\\"b\"") != std::string::npos, "quote in strategy name must be escaped");
}

} // namespace

// {
//   責務: [main: 閾値調整の各検証を順に実行し、結果を返す],
//   処理: [1: 各検証を実行する] [2: 失敗があれば理由を出して非0を返す],
//   引数: [],
//   戻り値: [int: 全て成功なら0]
// }
int main() {
    try {
        test_space();
        test_thresholds_from_values();
        test_split();
        test_f1();
        test_selection();
        test_tuning_grid();
        test_reproducibility();
        test_invalid_input();
        test_json_escape();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_threshold_tuning_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_threshold_tuning_test passed\n";
    return 0;
}
