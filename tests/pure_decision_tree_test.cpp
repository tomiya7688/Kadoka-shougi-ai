#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/decision_tree/decision_tree.hpp"
#include "kadoka/decision_tree/decision_tree_league.hpp"
#include "kadoka/decision_tree/external_records.hpp"
#include "kadoka/decision_tree/features.hpp"
#include "kadoka/decision_tree/pure_decision_tree_engine.hpp"
#include "kadoka/decision_tree/split_rules.hpp"
#include "kadoka/decision_tree/training.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <numeric>
#include <optional>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::shogi::Position;
using namespace kadoka::shogi::decision_tree;

// {
//   責務: [expect: 失敗した契約検証を位置と共にテスト失敗へ変換する],
//   引数: [condition: 成立を期待する条件] [message: 失敗理由],
//   処理: [1: 条件が偽なら例外を送出する],
//   戻り値: [なし]
// }
void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [expect_throws: 関数が指定の例外を送出することを確かめる],
//   引数: [action: 呼び出す処理] [message: 失敗理由],
//   処理: [1: 処理を実行する] [2: 例外が出なければテスト失敗にする],
//   戻り値: [なし]
// }
template <typename Action> void expect_throws(Action action, const char* message) {
    try {
        action();
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [make_split_dataset: x0 が 50 未満なら -0.5、以上なら 0.5 となる 100 行の学習データを作る],
//   戻り値: [data: 1 特徴 + 1 雑音特徴の 100 行データ]
// }
Dataset make_split_dataset() {
    Dataset data;
    for (std::uint32_t i = 0; i < 100; ++i) {
        data.features.push_back({static_cast<double>(i), static_cast<double>(i % 3)});
        data.targets.push_back(i < 50 ? -0.5 : 0.5);
        data.groups.push_back(i);
    }
    return data;
}

// {
//   責務: [all_rows: 行数ぶんの index 列を作る],
//   引数: [count: 行数],
//   戻り値: [rows: 0 から count-1 の列]
// }
std::vector<std::size_t> all_rows(std::size_t count) {
    std::vector<std::size_t> rows(count);
    std::iota(rows.begin(), rows.end(), std::size_t{0});
    return rows;
}

// {
//   責務: [leaf_model: 特徴数 kFeatureCount の葉 1 つだけの木を作る],
//   引数: [value: 葉の値],
//   戻り値: [tree: 常に value を返す木]
// }
DecisionTree leaf_model(double value) {
    const std::string text =
        "decision_tree v1\n" + std::to_string(kFeatureCount) + "\n1\n-1 0 -1 -1 0 " + std::to_string(value) + "\n";
    return DecisionTree::parse(text);
}

// {
//   責務: [test_split_tree: 閾値で正しく分かれ、雑音特徴を使わず、木の形が 3 ノードになることを確かめる],
//   処理: [1: 100 行を学習する] [2: 両側の予測を確かめる] [3: ノード数と特徴数を確かめる]
// }
void test_split_tree() {
    const Dataset data = make_split_dataset();
    const auto rows = all_rows(data.targets.size());
    const DecisionTree tree = DecisionTree::fit(data, rows, TreeParams{1, 10});
    const std::vector<double> low{10.0, 2.0};
    const std::vector<double> high{80.0, 0.0};
    expect(tree.node_count() == 3, "one split must give three nodes");
    expect(tree.feature_count() == 2, "feature count must match the dataset");
    expect(tree.predict(low) == -0.5, "low side must predict the left leaf");
    expect(tree.predict(high) == 0.5, "high side must predict the right leaf");
}

// {
//   責務: [test_constant_feature: 全行が同じ特徴値なら分岐せず、平均の葉 1 つになることを確かめる],
//   処理: [1: 定数特徴だけのデータを学習する] [2: 葉が 1 つで平均値を返すか確かめる]
// }
void test_constant_feature() {
    Dataset data;
    for (std::uint32_t i = 0; i < 20; ++i) {
        data.features.push_back({1.0, 1.0});
        data.targets.push_back(i % 2 == 0 ? 0.25 : -0.75);
        data.groups.push_back(i);
    }
    const DecisionTree tree = DecisionTree::fit(data, all_rows(20), TreeParams{8, 1});
    expect(tree.node_count() == 1, "constant features must not be split");
    const std::vector<double> probe{1.0, 1.0};
    expect(std::abs(tree.predict(probe) - (-0.25)) < 1e-12, "leaf must hold the mean target");
}

// {
//   責務: [test_min_samples_leaf: 件数が 2 * min_samples_leaf 未満なら分岐しないことを確かめる],
//   処理: [1: 40 行で葉の最小件数 32 を指定して学習する] [2: 葉が 1 つか確かめる]
// }
void test_min_samples_leaf() {
    const Dataset data = make_split_dataset();
    const DecisionTree tree = DecisionTree::fit(data, all_rows(40), TreeParams{8, 32});
    expect(tree.node_count() == 1, "too few rows for two leaves must give one leaf");
}

// {
//   責務: [test_missing_values: 欠損は件数の多い側へ送られ、学習と予測で同じ向きになることを確かめる],
//   処理: [1: 既知の値の両側に 40 行ずつ、欠損に左と同じ目標値の 3 行を入れる] [2: 欠損の予測が左の葉と一致するか確かめる]
// }
void test_missing_values() {
    Dataset data;
    for (std::uint32_t i = 0; i < 83; ++i) {
        double x = 0.0;
        double y = -1.0;
        if (i >= 40 && i < 80) {
            x = 1.0;
            y = 1.0;
        } else if (i >= 80) {
            x = std::nan("");
            y = -1.0;
        }
        data.features.push_back({x});
        data.targets.push_back(y);
        data.groups.push_back(i);
    }
    const DecisionTree tree = DecisionTree::fit(data, all_rows(83), TreeParams{1, 10});
    expect(tree.node_count() == 3, "missing rows must not block the split");
    const std::vector<double> missing{std::nan("")};
    const std::vector<double> zero{0.0};
    const std::vector<double> one{1.0};
    expect(tree.predict(missing) == tree.predict(zero), "missing value must follow the larger known side");
    expect(tree.predict(one) == 1.0, "known high side must keep its leaf value");
}

// {
//   責務: [test_sign_flip: 目標値の符号を反転すると、予測値も符号だけ反転することを確かめる],
//   処理: [1: 通常の目標値と符号反転の目標値で学習する] [2: 同じ入力で予測が打ち消し合うか確かめる]
// }
void test_sign_flip() {
    Dataset data = make_split_dataset();
    Dataset flipped = data;
    for (double& target : flipped.targets) {
        target = -target;
    }
    const auto rows = all_rows(100);
    const DecisionTree tree = DecisionTree::fit(data, rows, TreeParams{3, 8});
    const DecisionTree mirrored = DecisionTree::fit(flipped, rows, TreeParams{3, 8});
    for (double x : {3.0, 20.0, 49.0, 51.0, 77.0, 99.0}) {
        const std::vector<double> probe{x, 1.0};
        expect(std::abs(tree.predict(probe) + mirrored.predict(probe)) < 1e-12,
               "sign flip of targets must flip the prediction");
    }
}

// {
//   責務: [test_serialize_round_trip: 保存と復元で木が同じになり、予測も一致することを確かめる],
//   処理: [1: 学習した木を保存する] [2: 復元して保存し直す] [3: 同じ入力の予測を比べる]
// }
void test_serialize_round_trip() {
    const Dataset data = make_split_dataset();
    const DecisionTree tree = DecisionTree::fit(data, all_rows(100), TreeParams{4, 4});
    const std::string text = tree.serialize();
    const DecisionTree restored = DecisionTree::parse(text);
    expect(restored.serialize() == text, "round trip must reproduce the same text");
    for (double x : {0.0, 10.5, 49.5, 73.0, 99.0}) {
        const std::vector<double> probe{x, 0.0};
        expect(restored.predict(probe) == tree.predict(probe), "round trip must keep predictions");
    }
}

// {
//   責務: [test_parse_rejects_invalid: 壊れた保存形式を拒否することを確かめる],
//   処理: [1: 形式名・葉の値・子の参照・余分な文字・親の数を壊した文を読む] [2: どれも例外になるか確かめる]
// }
void test_parse_rejects_invalid() {
    const std::string header = "decision_tree v1\n1\n3\n";
    const std::string valid_nodes = "0 0.5 1 2 0 0\n-1 0 -1 -1 0 -1\n-1 0 -1 -1 0 1\n";
    static_cast<void>(DecisionTree::parse(header + valid_nodes));
    expect_throws([] { static_cast<void>(DecisionTree::parse("decision_tree v2\n1\n1\n-1 0 -1 -1 0 0\n")); },
                  "unknown format name must be rejected");
    expect_throws(
        [&] { static_cast<void>(DecisionTree::parse(header + "0 0.5 1 2 0 0\n-1 0 -1 -1 0 2\n-1 0 -1 -1 0 1\n")); },
        "leaf value outside [-1, 1] must be rejected");
    expect_throws(
        [&] { static_cast<void>(DecisionTree::parse(header + "0 0.5 0 2 0 0\n-1 0 -1 -1 0 -1\n-1 0 -1 -1 0 1\n")); },
        "child index that is not after the parent must be rejected");
    expect_throws(
        [&] { static_cast<void>(DecisionTree::parse(header + "0 0.5 1 1 0 0\n-1 0 -1 -1 0 -1\n-1 0 -1 -1 0 1\n")); },
        "node with two parents must be rejected");
    expect_throws([&] { static_cast<void>(DecisionTree::parse(header + valid_nodes + "extra\n")); },
                  "trailing data must be rejected");
    expect_throws([&] { static_cast<void>(DecisionTree::parse(header + "0 0.5 1 2 0 0\n-1 0 -1 -1 0 -1\n")); },
                  "missing node lines must be rejected");
}

// {
//   責務: [test_fit_rejects_invalid: 学習データと上限の不正を拒否することを確かめる],
//   処理: [1: 空の行・範囲外の行・重複行・範囲外の目標値・負の深さを与える] [2: どれも例外になるか確かめる]
// }
void test_fit_rejects_invalid() {
    const Dataset data = make_split_dataset();
    const std::vector<std::size_t> empty_rows;
    expect_throws([&] { static_cast<void>(DecisionTree::fit(data, empty_rows, TreeParams{})); },
                  "empty rows must be rejected");
    const std::vector<std::size_t> out_of_range{100};
    expect_throws([&] { static_cast<void>(DecisionTree::fit(data, out_of_range, TreeParams{})); },
                  "row index out of range must be rejected");
    const std::vector<std::size_t> duplicated{1, 1};
    expect_throws([&] { static_cast<void>(DecisionTree::fit(data, duplicated, TreeParams{})); },
                  "duplicated rows must be rejected");
    Dataset bad = data;
    bad.targets[0] = 1.5;
    expect_throws([&] { static_cast<void>(DecisionTree::fit(bad, all_rows(100), TreeParams{})); },
                  "target outside [-1, 1] must be rejected");
    expect_throws([&] { static_cast<void>(DecisionTree::fit(data, all_rows(100), TreeParams{-1, 8})); },
                  "negative max_depth must be rejected");
    expect_throws([&] { static_cast<void>(DecisionTree::fit(data, all_rows(100), TreeParams{8, 0})); },
                  "min_samples_leaf below one must be rejected");
}

// {
//   責務: [test_validation_selection: 検証誤差が最小の候補を選び、同点では並びの先を選ぶことを確かめる],
//   処理: [1: 葉だけの候補と分岐のある候補で学習する] [2: 分岐のある候補が選ばれるか確かめる] [3: 同じ候補の並びでは先が残るか確かめる]
// }
void test_validation_selection() {
    const Dataset train = make_split_dataset();
    Dataset heldout = make_split_dataset();
    const std::vector<TreeParams> grid{TreeParams{0, 8}, TreeParams{1, 8}};
    const ValidationResult chosen = fit_with_validation(train, heldout, grid);
    expect(chosen.params.max_depth == 1, "split candidate must beat the leaf-only candidate");
    expect(chosen.heldout_mse == 0.0, "perfect split must have zero heldout error");

    const std::vector<TreeParams> tied{TreeParams{1, 8}, TreeParams{1, 8}};
    expect(fit_with_validation(train, heldout, tied).params.min_samples_leaf == 8, "tie must keep the first");
    expect_throws([&] { static_cast<void>(fit_with_validation(train, heldout, std::span<const TreeParams>{})); },
                  "empty grid must be rejected");
}

// {
//   責務: [test_features: 初期局面の特徴が手番視点で、両側の駒数と手番の表現が正しいことを確かめる],
//   処理: [1: 初期局面の特徴を作る] [2: 両側の盤上の駒数が 20 ずつか確かめる] [3: 両側の値が同じで手番が先手なら 0 か確かめる] [4: 1 手指した後の手番表示が 1 になるか確かめる]
// }
void test_features() {
    const Position start = Position::startpos();
    const auto features = extract_features(start);
    expect(features.size() == kFeatureCount, "feature count must match the schema");
    double own = 0.0;
    double opponent = 0.0;
    for (std::size_t i = 0; i < 14; ++i) {
        own += features[i];
        opponent += features[14 + i];
        expect(features[i] == features[14 + i], "start position must be symmetric for both sides");
    }
    expect(own == 20.0 && opponent == 20.0, "each side must have twenty pieces on the start board");
    expect(features[42] == 0.0, "black to move must be encoded as 0");
    for (double value : features) {
        expect(std::isfinite(value), "features must be finite");
    }
    const auto legal = kadoka::shogi::generate_legal_moves(start);
    const Position after = start.after_move(legal.front());
    expect(extract_features(after)[42] == 1.0, "white to move must be encoded as 1");
}

// {
//   責務: [test_selfplay_dataset: 自己生成データが決定的で、対局単位に分かれ、目標値が範囲内か確かめる],
//   処理: [1: 同じ設定で 2 回作る] [2: 行が同じか確かめる] [3: 検証の対局番号が倍数だけか、学習と重ならないか確かめる] [4: 目標値の範囲を確かめる]
// }
void test_selfplay_dataset() {
    SelfPlayOptions options;
    options.seed = 7;
    options.games = 8;
    options.max_plies = 60;
    options.heldout_modulo = 4;
    const SplitDataset first = generate_selfplay_dataset(options);
    const SplitDataset second = generate_selfplay_dataset(options);
    expect(first.train.targets == second.train.targets && first.train.groups == second.train.groups,
           "same seed must give the same training rows");
    expect(first.heldout.features == second.heldout.features, "same seed must give the same heldout rows");
    for (std::uint32_t group : first.heldout.groups) {
        expect(group % 4 == 0, "heldout rows must come from games that are multiples of the modulo");
    }
    for (std::uint32_t group : first.train.groups) {
        expect(group % 4 != 0, "training rows must not come from heldout games");
    }
    for (double target : first.train.targets) {
        expect(target >= -1.0 && target <= 1.0, "self-play targets must be within [-1, 1]");
    }
    SelfPlayOptions bad = options;
    bad.games = 0;
    expect_throws([&] { static_cast<void>(generate_selfplay_dataset(bad)); }, "zero games must be rejected");
}

// {
//   責務: [test_seed_reproduction: 同じ seed の自己生成から学習まで通すと、木の保存テキストと検証誤差が同じになるか確かめる（#476 の固定 seed 再現）],
//   処理: [1: 同じ設定で 2 回、生成と検証付き学習を行う] [2: 保存テキストと検証誤差が一致するか確かめる] [3: 別の seed では保存テキストが変わるか確かめる]
// }
void test_seed_reproduction() {
    SelfPlayOptions options;
    options.seed = 5;
    options.games = 8;
    options.max_plies = 60;
    options.heldout_modulo = 4;
    const auto run = [&](std::uint64_t seed) {
        SelfPlayOptions chosen_options = options;
        chosen_options.seed = seed;
        const SplitDataset split = generate_selfplay_dataset(chosen_options);
        return fit_with_validation(split.train, split.heldout, default_tree_grid());
    };
    const ValidationResult first = run(5);
    const ValidationResult second = run(5);
    expect(first.tree.serialize() == second.tree.serialize(), "same seed must give the same tree text");
    expect(first.heldout_mse == second.heldout_mse, "same seed must give the same heldout error");
    const ValidationResult other = run(6);
    expect(first.tree.serialize() != other.tree.serialize(), "another seed should change the tree text");
}

// {
//   責務: [trained_model: 自己生成データで決定木を学習して返す],
//   戻り値: [tree: 既定の検証候補から選んだ木]
// }
DecisionTree trained_model() {
    SelfPlayOptions options;
    options.seed = 11;
    options.games = 24;
    options.max_plies = 80;
    const SplitDataset split = generate_selfplay_dataset(options);
    return fit_with_validation(split.train, split.heldout, default_tree_grid()).tree;
}

// {
//   責務: [test_engine_choices: 合法手・決定性・node 上限・中断が守られることを確かめる],
//   処理: [1: 初期局面で探索し、合法手で、評価数が合法手数と一致するか確かめる] [2: 同じ入力で同じ手か確かめる] [3: node 上限で止まるか確かめる] [4: 中断で評価せず合法手を返すか確かめる]
// }
void test_engine_choices() {
    const DecisionTree model = trained_model();
    PureDecisionTreeEngine engine(model);
    const Position start = Position::startpos();
    const auto legal = kadoka::shogi::generate_legal_moves(start);

    const auto first = engine.search(start, {});
    const auto second = engine.search(start, {});
    expect(first.nodes == legal.size(), "default budget must evaluate every legal move");
    expect(first.info == second.info && first.score_cp == second.score_cp, "same input must give the same result");
    expect(first.best_move.from == second.best_move.from && first.best_move.to == second.best_move.to,
           "same input must give the same move");
    expect(first.info.find("stop=all_moves") != std::string::npos, "full search must report all_moves");

    kadoka::shogi::SearchLimits limited;
    limited.node_limit = 3;
    const auto capped = engine.search(start, limited);
    expect(capped.nodes == 3, "node limit must stop the search after three evaluations");
    expect(capped.info.find("stop=node_limit") != std::string::npos, "node limit must be reported");

    engine.request_cancel();
    const auto cancelled = engine.search(start, {});
    expect(cancelled.nodes == 0, "cancel must stop before any evaluation");
    expect(cancelled.info.find("stop=cancel") != std::string::npos, "cancel must be reported");
    expect(cancelled.best_move.from == legal.front().from && cancelled.best_move.to == legal.front().to,
           "cancel must return the first legal move");
    engine.clear_cancel();
    expect(!engine.cancel_requested(), "clear_cancel must reset the flag");
}

// {
//   責務: [test_mate_priority: 詰ませる手が木の予測より優先されることを確かめる],
//   処理: [1: 3 三の金を 2 二へ動かすと詰む局面を作る] [2: 探索が詰みの点を返すか確かめる] [3: 選んだ手の後が詰みか確かめる]
// }
void test_mate_priority() {
    const DecisionTree model = leaf_model(0.3);
    PureDecisionTreeEngine engine(model);
    const Position position = Position::from_sfen("8k/6G2/7L1/9/9/9/9/9/K8 b - 1");
    const auto result = engine.search(position, {});
    expect(result.score_cp == static_cast<std::int32_t>(kadoka::alpha_beta::kMateScore),
           "mating move must score the mate value");
    const Position after = position.after_move(result.best_move);
    expect(kadoka::shogi::adjudicate_terminal_position(after).status ==
               kadoka::shogi::TerminalPositionStatus::Checkmate,
           "the chosen move must mate");
}

// {
//   責務: [test_terminal_root: 根が終局の局面では指さずに理由を返すことを確かめる],
//   処理: [1: 詰んでいる局面で探索する] [2: 理由が terminal か確かめる] [3: 評価数が 0 か確かめる]
// }
void test_terminal_root() {
    PureDecisionTreeEngine engine(leaf_model(0.0));
    const Position mated = Position::from_sfen("8k/7G1/7L1/9/9/9/9/9/K8 w - 1");
    const auto result = engine.search(mated, {});
    expect(result.info.find("stop=terminal") != std::string::npos, "mated root must report terminal");
    expect(result.nodes == 0, "terminal root must not evaluate moves");
}

// {
//   責務: [test_history_request: 履歴つきの要求で末尾の不一致を拒否し、一致すれば探索することを確かめる],
//   処理: [1: 履歴の末尾が局面と一致する要求で探索する] [2: 末尾が違う要求が例外になるか確かめる]
// }
void test_history_request() {
    PureDecisionTreeEngine engine(leaf_model(0.1));
    const Position start = Position::startpos();
    const auto legal = kadoka::shogi::generate_legal_moves(start);
    const Position after = start.after_move(legal.front());
    const std::vector<Position> history{start, after};
    expect(engine.history_aware(), "engine must report history awareness");

    const kadoka::shogi::SearchRequest good{after, {}, kadoka::shogi::SearchHistoryView{history}};
    const auto result = engine.search(good);
    expect(result.nodes > 0, "matching history must allow the search");

    const std::vector<Position> wrong{start};
    const kadoka::shogi::SearchRequest bad{after, {}, kadoka::shogi::SearchHistoryView{wrong}};
    expect_throws([&] { static_cast<void>(engine.search(bad)); },
                  "history that does not end at the position must be rejected");
}

// {
//   責務: [test_engine_construction: 木の不正と Registry 登録を拒否し、個体 ID が設定で決まることを確かめる],
//   処理: [1: 空の木と特徴数の違う木を拒否するか確かめる] [2: 同じ設定で同じ ID か確かめる] [3: 同じ ID の二重登録を拒否するか確かめる]
// }
void test_engine_construction() {
    expect_throws([] { const PureDecisionTreeEngine engine(DecisionTree{}); }, "empty model must be rejected");
    const Dataset narrow{{{1.0, 2.0}, {3.0, 4.0}}, {0.5, -0.5}, {0, 1}};
    const DecisionTree narrow_tree = DecisionTree::fit(narrow, all_rows(2), TreeParams{0, 1});
    expect_throws([&] { const PureDecisionTreeEngine engine(narrow_tree); }, "feature count mismatch must be rejected");

    const DecisionTree model = leaf_model(0.2);
    const auto first = make_pure_decision_tree_participant(model);
    const auto second = make_pure_decision_tree_participant(model);
    expect(first.id.value == second.id.value, "same model and config must give the same id");
    expect(first.family == kPureDecisionTreeId, "family must be the registry id");
    PureDecisionTreeConfig other;
    other.seed = 2;
    expect(make_pure_decision_tree_participant(model, other).id.value != first.id.value,
           "changed config must change the id");

    kadoka::best::ParticipantRegistry registry;
    register_pure_decision_tree_participant(registry, model);
    expect_throws([&] { static_cast<void>(register_pure_decision_tree_participant(registry, model)); },
                  "duplicate participant must be rejected");
}

// {
//   責務: [test_repetition_path: 同じ局面が 4 回出る履歴で Core の千日手判定が結果を返し、木の探索がその結果で手を選ぶかを確かめる],
//   処理: [1: 4 手の往復を 3 回指して 13 局面の履歴を作る] [2: adjudicate_repetition が引分と 1 回目・4 回目の位置を返すか確かめる] [3: 4 回目を作る手を探索が選ぶか確かめる]
// }
void test_repetition_path() {
    const std::vector<std::string> cycle{"5i4h", "5a4b", "4h5i", "4b5a"};
    std::vector<Position> path{Position::startpos()};
    for (int round = 0; round < 3; ++round) {
        for (const std::string& usi : cycle) {
            const auto move = kadoka::shogi::move_from_usi(path.back(), usi);
            expect(move.has_value(), "cycle move must be legal");
            path.push_back(path.back().after_move(*move));
        }
    }
    expect(path.size() == 13, "history must hold 13 positions");
    const kadoka::shogi::RepetitionResult repetition = kadoka::shogi::adjudicate_repetition(path);
    expect(repetition.status == kadoka::shogi::RepetitionStatus::Draw, "fourth occurrence must be a draw");
    expect(repetition.first_occurrence == 0 && repetition.fourth_occurrence == 12,
           "bounds must be the first and the fourth occurrence");

    // 根の 11 手目（後手番）から 4b5a を指すと、開始局面が 4 回目に出る
    const Position root = path[11];
    const auto drawing = kadoka::shogi::move_from_usi(root, "4b5a");
    expect(drawing.has_value(), "drawing move must be legal at the root");
    const std::vector<Position> history(path.begin(), path.begin() + 12);
    PureDecisionTreeEngine engine(leaf_model(0.3));
    const kadoka::shogi::SearchRequest request{root, {}, kadoka::shogi::SearchHistoryView{history}};
    const auto result = engine.search(request);
    expect(result.best_move.from == drawing->from && result.best_move.to == drawing->to,
           "the draw by repetition must beat the moves valued by the tree");
}

// {
//   責務: [test_league_harness: ai_league の計画どおりに 2 個体が対局し、不正手が 0 であることを確かめる],
//   処理: [1: seed の違う 2 個体を登録する] [2: 往復 2 局を短い上限で対局する] [3: 登録 ID・対局ログ・不正手 0 を確かめる] [4: 個体が 1 件なら拒否するか確かめる]
// }
void test_league_harness() {
    const DecisionTree model = leaf_model(0.2);
    PureDecisionTreeConfig first_config;
    PureDecisionTreeConfig second_config;
    second_config.seed = 7;
    PureDecisionTreeEngine first(model, first_config);
    PureDecisionTreeEngine second(model, second_config);
    const std::vector<LeagueEntrant> entrants{{make_pure_decision_tree_participant(model, first_config), &first},
                                              {make_pure_decision_tree_participant(model, second_config), &second}};
    kadoka::shogi::runtime::MatchLimits limits;
    limits.black_search.node_limit = 6;
    limits.white_search.node_limit = 6;
    limits.max_plies = 12;
    const LeagueRun run =
        run_decision_tree_league(entrants, kadoka::league::SchedulerOptions{}, limits, Position::startpos());
    expect(run.games.size() == 2, "the schedule must play two games for two entrants");
    expect(run.registry_text.find(std::string(kPureDecisionTreeId)) != std::string::npos,
           "the registry text must hold the pure_decision_tree id");
    for (const LeagueGameLog& game : run.games) {
        expect(game.black_illegal == 0 && game.white_illegal == 0, "league games must not output illegal moves");
        expect(game.plies > 0, "league games must play at least one ply");
    }
    expect_throws(
        [&] { static_cast<void>(run_decision_tree_league({entrants.front()}, {}, limits, Position::startpos())); },
        "one entrant must be rejected");
}

// {
//   責務: [external_board_jsonl: 外部棋譜の盤面記録（Core の kadoka.board_state）を 1 局分作る],
//   戻り値: [開始局面と 1 手後の局面の 2 行の JSONL],
//   処理: [1: 開始局面の SFEN を書く] [2: 1 手後の SFEN を書く]
// }
std::string external_board_jsonl(bool with_second_ply) {
    std::string text =
        R"({"schema":"kadoka.board_state","version":1,"game_id":"00000000000000000000000001","ply":0,"sfen":"lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1","side_to_move":"black","clock":{"black_main_ms":60000,"white_main_ms":60000,"black_byoyomi_ms":0,"white_byoyomi_ms":0,"black_increment_ms":0,"white_increment_ms":0,"per_move_limit_ms":null}})"
        "\n";
    if (with_second_ply) {
        text +=
            R"({"schema":"kadoka.board_state","version":1,"game_id":"00000000000000000000000001","ply":1,"sfen":"lnsgkgsnl/1r5b1/ppppppppp/9/9/2P6/PP1PPPPPP/1B5R1/LNSGKGSNL w - 2","side_to_move":"white","clock":{"black_main_ms":59000,"white_main_ms":60000,"black_byoyomi_ms":0,"white_byoyomi_ms":0,"black_increment_ms":0,"white_increment_ms":0,"per_move_limit_ms":null}})"
            "\n";
    }
    return text;
}

// {
//   責務: [test_external_import: 外部棋譜を読み、対局単位で行にし、結果の目標値と分け方と除外を確かめる],
//   処理: [1: 投了で終わる 1 手の対局を読み、勝者の目標値 +1 が検証データに入るか確かめる] [2: 結果が無い対局は探索の目標値になるか確かめる] [3: 合法でない手の対局を除外するか確かめる] [4: 壊れた入力を拒否するか確かめる]
// }
void test_external_import() {
    const std::string resign_aux =
        R"({"schema":"kadoka.game_aux","version":1,"game_id":"00000000000000000000000001","ply":0,"event_index":0,"event_type":"action","actor":"black","action":{"type":"move","move":"7g7f"},"result":{"status":"accepted","reason":null},"terminal":null})"
        "\n"
        R"({"schema":"kadoka.game_aux","version":1,"game_id":"00000000000000000000000001","ply":1,"event_index":1,"event_type":"action","actor":"white","action":{"type":"resign"},"result":{"status":"accepted","reason":null},"terminal":null})"
        "\n"
        R"({"schema":"kadoka.game_aux","version":1,"game_id":"00000000000000000000000001","ply":1,"event_index":2,"event_type":"terminal","actor":null,"action":null,"result":null,"terminal":{"result":"black_win","reason":"resignation"}})"
        "\n";
    {
        std::istringstream board(external_board_jsonl(true));
        std::istringstream aux(resign_aux);
        const auto records = read_core_history(board, aux);
        SplitDataset split;
        // 対局番号 0 は heldout_modulo の倍数なので検証データへ入る
        const ExternalImportReport report = append_external_records(split, records, 2, 100);
        expect(report.games_imported == 1 && report.games_skipped == 0 && report.rows == 1,
               "resigned game must give one row");
        expect(split.train.targets.empty() && split.heldout.targets.size() == 1, "game 0 must go to the heldout split");
        expect(split.heldout.targets[0] == 1.0, "the winner's row must hold +1");
        expect(split.heldout.groups[0] == 100, "the group must start at first_group");
        const auto start = extract_features(Position::startpos());
        expect(split.heldout.features[0].size() == kFeatureCount && split.heldout.features[0][0] == start[0],
               "the row must hold the features of the start position");
    }
    {
        // 結果が無い対局は、学習と同じ探索の目標値を付ける
        const std::string open_aux =
            R"({"schema":"kadoka.game_aux","version":1,"game_id":"00000000000000000000000001","ply":0,"event_index":0,"event_type":"action","actor":"black","action":{"type":"move","move":"7g7f"},"result":{"status":"accepted","reason":null},"terminal":null})"
            "\n";
        std::istringstream board(external_board_jsonl(false));
        std::istringstream aux(open_aux);
        const auto records = read_core_history(board, aux);
        SplitDataset split;
        const ExternalImportReport report = append_external_records(split, records, 2, 0);
        expect(report.rows == 1, "an unresolved game must still give its rows");
        const double target = search_value_of(Position::startpos());
        expect(split.heldout.targets.size() == 1 && split.heldout.targets[0] == target,
               "an unresolved row must use the search target");
        expect(target >= -1.0 && target <= 1.0, "the search target must be in [-1, 1]");
    }
    {
        // 合法でない手（ここでは 7g7e を Accepted と書いた棋譜）を含む対局は除外する
        const std::string illegal_aux =
            R"({"schema":"kadoka.game_aux","version":1,"game_id":"00000000000000000000000001","ply":0,"event_index":0,"event_type":"action","actor":"black","action":{"type":"move","move":"7g7e"},"result":{"status":"accepted","reason":null},"terminal":null})"
            "\n";
        std::istringstream board(external_board_jsonl(false));
        std::istringstream aux(illegal_aux);
        const auto records = read_core_history(board, aux);
        SplitDataset split;
        const ExternalImportReport report = append_external_records(split, records, 2, 0);
        expect(report.games_skipped == 1 && report.games_imported == 0 && report.rows == 0,
               "a game with an illegal move must be skipped");
        expect(split.train.targets.empty() && split.heldout.targets.empty(), "skipped games must add no rows");
    }
    expect_throws(
        [] {
            std::istringstream board("not json\n");
            std::istringstream aux("");
            static_cast<void>(read_core_history(board, aux));
        },
        "malformed external records must be rejected");
    expect_throws(
        [] {
            SplitDataset split;
            static_cast<void>(append_external_records(split, {}, 1, 0));
        },
        "heldout_modulo below 2 must be rejected");
}

} // namespace

// {
//   責務: [test_split_rules: 不純度の減少・閾値の中点・欠損の向き・停止条件・葉の平均・候補の列挙を個別に確かめる],
//   処理: [1: 平方和の基準と利得を確かめる] [2: 閾値の中点とオーバーフロー時の戻りを確かめる] [3: 欠損の向きと停止条件を確かめる] [4: 候補の列挙と定数特徴の除外を確かめる]
// }
void test_split_rules() {
    using namespace kadoka::shogi::decision_tree::split_rules;
    expect(node_sum_of_squares(2.0, 4) == 1.0, "node base must be sum squared over count");
    expect(node_sum_of_squares(0.0, 0) == 0.0, "empty node base must be zero");
    expect(split_gain(-2.0, 2, 2.0, 2, 0.0, 4) == 4.0, "perfect split must give the full squared-sum gain");
    expect(split_gain(0.0, 2, 0.0, 2, 0.0, 4) == 0.0, "split with equal means must give zero gain");
    expect_throws([] { static_cast<void>(split_gain(0.0, 0, 1.0, 1, 1.0, 1)); }, "empty side must be rejected");
    expect(candidate_threshold(1.0, 2.0) == 1.5, "threshold must be the midpoint");
    const double largest = std::numeric_limits<double>::max();
    expect(candidate_threshold(-largest, largest) == -largest, "overflowing midpoint must fall back to low");
    expect(missing_goes_left(3, 2), "missing values must go to the larger side");
    expect(!missing_goes_left(2, 3), "missing values must go to the larger side on the right");
    expect(missing_goes_left(2, 2), "a tie must send missing values left");
    expect(must_stop(8, 100, 8, 1), "reaching max depth must stop splitting");
    expect(must_stop(0, 63, 8, 32), "fewer than two minimum leaves must stop splitting");
    expect(!must_stop(0, 64, 8, 32), "two minimum leaves must allow splitting");
    expect(leaf_mean(1.0, 4) == 0.25, "leaf value must be the mean target");
    const std::vector<KnownRow> known{{1.0, 0.5, 0}, {1.0, -0.5, 1}, {2.0, 0.5, 2}, {3.0, 1.0, 3}};
    const auto two = enumerate_candidates(known, 0.0, 0, 1.5, 4, 1);
    expect(two.size() == 2, "two distinct boundaries must give two candidates");
    expect(two[0].threshold == 1.5 && two[0].left_count == 2 && two[0].right_count == 2,
           "first candidate must split the equal values as a block");
    expect(two[1].threshold == 2.5 && two[1].left_count == 3 && two[1].right_count == 1,
           "second candidate must be the next boundary");
    const auto strict = enumerate_candidates(known, 0.0, 0, 1.5, 4, 2);
    expect(strict.size() == 1 && strict[0].threshold == 1.5, "minimum leaf must drop the small side");
    const std::vector<KnownRow> constant{{5.0, 0.1, 0}, {5.0, 0.2, 1}, {5.0, 0.3, 2}};
    expect(enumerate_candidates(constant, 0.0, 0, 0.6, 3, 1).empty(), "constant feature must give no candidate");
    const std::vector<KnownRow> sided{{0.0, 1.0, 0}, {0.0, 1.0, 1}, {0.0, 1.0, 2}, {1.0, -1.0, 3}};
    const auto missing = enumerate_candidates(sided, 2.0, 2, 4.0, 6, 1);
    expect(missing.size() == 1 && missing[0].missing_left, "missing values must follow the larger known side");
    expect(missing[0].left_count == 5 && missing[0].right_count == 1, "missing counts must follow the chosen side");
    expect_throws([&] { static_cast<void>(enumerate_candidates(known, 0.0, 0, 1.5, 4, 0)); },
                  "minimum leaf below one must be rejected");
}

// {
//   責務: [test_depth_limit: 深さ 0 は葉 1 つ、上限 30 は受け付け、31 は拒否することを確かめる],
//   処理: [1: 深さ 0 で葉 1 つになるか確かめる] [2: 深さ 30 を受け付けるか確かめる] [3: 深さ 31 を拒否するか確かめる]
// }
void test_depth_limit() {
    const Dataset data = make_split_dataset();
    const auto rows = all_rows(data.targets.size());
    expect(DecisionTree::fit(data, rows, TreeParams{0, 1}).node_count() == 1, "depth zero must give one leaf");
    expect(DecisionTree::fit(data, rows, TreeParams{30, 1}).feature_count() == 2, "depth 30 must be accepted");
    expect_throws([&] { static_cast<void>(DecisionTree::fit(data, rows, TreeParams{31, 1})); },
                  "depth 31 must be rejected");
}

int main() {
    // {
    //   責務: [main: 決定木の純粋アルゴリズム・特徴・学習・Engine・Registry の契約を順に検証する],
    //   処理: [1: 各検証を実行する] [2: 失敗があれば理由を表示して 1 を返す] [3: 全て通れば件数を表示して 0 を返す]
    // }
    const std::vector<std::pair<const char*, void (*)()>> tests{
        {"split_tree", test_split_tree},
        {"constant_feature", test_constant_feature},
        {"min_samples_leaf", test_min_samples_leaf},
        {"missing_values", test_missing_values},
        {"sign_flip", test_sign_flip},
        {"serialize_round_trip", test_serialize_round_trip},
        {"parse_rejects_invalid", test_parse_rejects_invalid},
        {"fit_rejects_invalid", test_fit_rejects_invalid},
        {"validation_selection", test_validation_selection},
        {"features", test_features},
        {"selfplay_dataset", test_selfplay_dataset},
        {"seed_reproduction", test_seed_reproduction},
        {"engine_choices", test_engine_choices},
        {"mate_priority", test_mate_priority},
        {"terminal_root", test_terminal_root},
        {"history_request", test_history_request},
        {"engine_construction", test_engine_construction},
        {"repetition_path", test_repetition_path},
        {"league_harness", test_league_harness},
        {"external_import", test_external_import},
        {"split_rules", test_split_rules},
        {"depth_limit", test_depth_limit},
    };
    int passed = 0;
    for (const auto& [name, test] : tests) {
        try {
            test();
            ++passed;
        } catch (const std::exception& error) {
            std::cerr << "FAILED " << name << ": " << error.what() << "\n";
            return 1;
        }
    }
    std::cout << "pure_decision_tree_test passed " << passed << "/" << tests.size() << "\n";
    return 0;
}
