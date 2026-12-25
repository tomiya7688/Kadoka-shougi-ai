/*
{
  "責務": "CFR・CFR+・DCFR の収束、regret と平均戦略の保存、保存形式の往復、不正な木の拒否、2つの標本の方式を検証する（Issue #229）",
  "依存": ["kadoka_shogi_cfr"]
}
*/

#include "kadoka/cfr/cfr_solver.hpp"

#include <cmath>
#include <cstddef>
#include <functional>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::cfr::CfrConfig;
using kadoka::cfr::CfrSolver;
using kadoka::cfr::CfrVariant;
using kadoka::cfr::GameNode;
using kadoka::cfr::GameNodeKind;
using kadoka::cfr::GameTree;

/*
{
  "責務": { "require": "条件が偽なら回帰検証の失敗として例外を投げる" },
  "処理": ["条件が偽なら runtime_error を投げる"],
  "引数": { "condition": "期待する条件", "message": "失敗理由" },
  "エラー": { "std::runtime_error": "条件が偽のとき" }
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/*
{
  "責務": { "expect_invalid": "関数が std::invalid_argument を投げることを確かめる" },
  "処理": ["関数を呼ぶ", "invalid_argument が出なければ失敗にする"],
  "引数": { "action": "呼び出す処理", "message": "失敗理由" },
  "エラー": { "std::runtime_error": "例外が出なかったとき" }
}
*/
void expect_invalid(const std::function<void()>& action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/*
{
  "責務": { "add_terminal": "終端の節を木に追加して番号を返す" },
  "引数": { "tree": "追加先の木", "utilities": "各プレイヤーの効用" },
  "戻り値": { "index": "追加した節の番号" }
}
*/
std::size_t add_terminal(GameTree& tree, const std::vector<double>& utilities) {
    GameNode node;
    node.kind = GameNodeKind::Terminal;
    node.utilities = utilities;
    tree.nodes.push_back(node);
    return tree.nodes.size() - 1;
}

/*
{
  "責務": { "tiny_tree": "先手1人が2つの行動から選ぶ、検査用の最小の木を作る" },
  "処理": [
    "根は情報集合 x の先手の節で、行動0は先手に1、行動1は先手に0を与える終端へ進む",
    "どちらの行動も後手の効用は0"
  ],
  "戻り値": { "tree": "2人の最小の木" }
}
*/
GameTree tiny_tree() {
    GameTree tree;
    tree.player_count = 2;
    GameNode root;
    root.kind = GameNodeKind::Decision;
    root.player = 0;
    root.info_set = "x";
    tree.nodes.push_back(root);
    const std::size_t win = add_terminal(tree, {1.0, 0.0});
    const std::size_t lose = add_terminal(tree, {0.0, 0.0});
    tree.nodes[0].children = {win, lose};
    return tree;
}

/*
{
  "責務": { "build_kuhn": "Kuhn poker の木（機会の配札と2人の交互の行動）を作る" },
  "処理": [
    "根は6通りの配札の機会の節（確率は各 1/6）",
    "履歴は p（パス・降り）と b（ベット・コール）で表し、終局は pp・bb・pbb（ショーダウン）と bp・pbp（降り）",
    "情報集合は手番・自分の札・履歴の組"
  ],
  "戻り値": { "tree": "Kuhn poker の木。プレイヤー数は2" }
}
*/
std::size_t build_history(GameTree& tree, const std::string& history, int card0, int card1);

GameTree build_kuhn() {
    GameTree tree;
    tree.player_count = 2;
    GameNode root;
    root.kind = GameNodeKind::Chance;
    tree.nodes.push_back(root);
    std::vector<std::size_t> deals;
    for (int card0 = 0; card0 < 3; ++card0) {
        for (int card1 = 0; card1 < 3; ++card1) {
            if (card0 != card1) {
                deals.push_back(build_history(tree, "", card0, card1));
            }
        }
    }
    tree.nodes[0].children = deals;
    tree.nodes[0].probabilities.assign(deals.size(), 1.0 / static_cast<double>(deals.size()));
    return tree;
}

/*
{
  "責務": { "build_history": "Kuhn poker の履歴1つ分の節（終局または手番の節）を木に追加し、番号を返す" },
  "処理": [
    "終局の履歴なら効用を計算した終端を追加する",
    "そうでなければ手番の節を追加し、子（p と b）を再帰で作って番号を入れる"
  ],
  "引数": {
    "tree": "追加先の木",
    "history": "これまでの行動の履歴",
    "card0": "先手の札（0 が最弱）",
    "card1": "後手の札"
  },
  "戻り値": { "index": "追加した節の番号" }
}
*/
std::size_t build_history(GameTree& tree, const std::string& history, const int card0, const int card1) {
    const bool terminal = history == "pp" || history == "bb" || history == "pbb" || history == "bp" || history == "pbp";
    if (terminal) {
        double stake = 1.0;
        if (history == "bb" || history == "pbb") {
            stake = 2.0;
        }
        double first = card0 > card1 ? stake : -stake;
        if (history == "bp") {
            first = 1.0;
        } else if (history == "pbp") {
            first = -1.0;
        }
        return add_terminal(tree, {first, -first});
    }

    const std::size_t player = history.size() % 2;
    const int card = player == 0 ? card0 : card1;
    GameNode node;
    node.kind = GameNodeKind::Decision;
    node.player = player;
    node.info_set = "P" + std::to_string(player) + "|" + std::to_string(card) + "|" + history;
    tree.nodes.push_back(node);
    const std::size_t index = tree.nodes.size() - 1;

    std::vector<std::size_t> children;
    children.push_back(build_history(tree, history + "p", card0, card1));
    children.push_back(build_history(tree, history + "b", card0, card1));
    tree.nodes[index].children = children;
    return index;
}

/*
{
  "責務": { "kuhn_info_set_count": "Kuhn poker の情報集合数の期待値（札3通り×履歴の手番ごとの2通り×2人）を返す" },
  "戻り値": { "count": "12" }
}
*/
constexpr std::size_t kKuhnInfoSetCount = 12;

/*
{
  "責務": { "kuhn_value_converges": "Kuhn poker の先手の期待効用が既知の値 -1/18 に近づくことを確かめる" },
  "処理": [
    "CFR・CFR+・DCFR のそれぞれで反復し、平均戦略の組での先手の期待効用を求める",
    "既知の値 -1/18 との差が許容範囲内かを確かめる"
  ],
  "エラー": { "std::runtime_error": "収束が確かめられなかったとき" }
}
*/
void kuhn_value_converges() {
    const double known = -1.0 / 18.0;
    const std::vector<CfrVariant> variants = {CfrVariant::Vanilla, CfrVariant::Plus, CfrVariant::Discounted};
    for (const CfrVariant variant : variants) {
        CfrConfig config;
        config.variant = variant;
        CfrSolver solver(build_kuhn(), config);
        require(solver.info_set_count() == kKuhnInfoSetCount, "Kuhn poker の情報集合の数が 12 ではありません");
        solver.run(5000);
        const double value = solver.average_expected_utility()[0];
        require(std::fabs(value - known) < 0.005, "Kuhn poker の先手の期待効用が -1/18 に近づきません");
    }
}

/*
{
  "責務": { "regret_and_average_are_kept": "CFR+ の累積 regret が0以上で、平均戦略が確率の列になることを確かめる" },
  "処理": [
    "Kuhn poker を CFR+ で反復する",
    "全情報集合で累積 regret が0以上、平均戦略の合計が1、行動数が木と一致することを確かめる"
  ],
  "エラー": { "std::runtime_error": "保存された値が規則に合わないとき" }
}
*/
void regret_and_average_are_kept() {
    CfrConfig config;
    config.variant = CfrVariant::Plus;
    CfrSolver solver(build_kuhn(), config);
    solver.run(300);
    require(solver.iterations() == 300, "反復数が一致しません");
    const std::vector<std::string> names = {"P0|0|",  "P0|1|",  "P0|2|",  "P0|0|pb", "P0|1|pb", "P0|2|pb",
                                            "P1|0|p", "P1|1|p", "P1|2|p", "P1|0|b",  "P1|1|b",  "P1|2|b"};
    for (const std::string& name : names) {
        const std::vector<double> regret = solver.regret_sums(name);
        require(regret.size() == 2, "行動数が 2 ではありません: " + name);
        for (const double value : regret) {
            require(value >= 0.0, "CFR+ の累積 regret が負です: " + name);
        }
        const std::vector<double> average = solver.average_strategy(name);
        require(std::fabs(average[0] + average[1] - 1.0) < 1e-12, "平均戦略の合計が 1 ではありません: " + name);
        const std::vector<double> current = solver.current_strategy(name);
        require(std::fabs(current[0] + current[1] - 1.0) < 1e-12, "現在の戦略の合計が 1 ではありません: " + name);
    }
    expect_invalid([&solver]() { static_cast<void>(solver.average_strategy("存在しない情報集合")); },
                   "木に無い情報集合の名前を拒否しませんでした");
}

/*
{
  "責務": { "dominant_action_is_learned": "一方の行動だけが良い単純な木で、全ての variant が良い行動を選ぶことを確かめる" },
  "処理": [
    "行動0で先手は1、行動1で0を得る木を100反復する",
    "平均戦略の行動0の確率が 0.99 を超えることを確かめる"
  ],
  "エラー": { "std::runtime_error": "良い行動が選ばれなかったとき" }
}
*/
void dominant_action_is_learned() {
    const std::vector<CfrVariant> variants = {CfrVariant::Vanilla, CfrVariant::Plus, CfrVariant::Discounted};
    for (const CfrVariant variant : variants) {
        CfrConfig config;
        config.variant = variant;
        CfrSolver solver(tiny_tree(), config);
        solver.run(100);
        require(solver.average_strategy("x")[0] > 0.99, "良い行動の平均戦略の確率が小さすぎます");
    }
}

/*
{
  "責務": { "resume_matches_uninterrupted": "保存して復元した後の続きが、中断しなかった場合と bit 単位で一致することを確かめる" },
  "処理": [
    "中断しない場合は100反復を一度に行う",
    "50反復の後に保存し、新しいソルバーへ復元して50反復を続ける",
    "平均戦略の全要素が一致することを確かめる"
  ],
  "エラー": { "std::runtime_error": "結果が一致しないとき" }
}
*/
void resume_matches_uninterrupted() {
    CfrConfig config;
    config.variant = CfrVariant::Discounted;
    CfrSolver whole(build_kuhn(), config);
    whole.run(100);

    CfrSolver first(build_kuhn(), config);
    first.run(50);
    const std::string saved = first.serialize();

    CfrSolver resumed(build_kuhn(), config);
    resumed.deserialize(saved);
    require(resumed.iterations() == 50, "復元後の反復数が一致しません");
    resumed.run(50);

    require(resumed.iterations() == whole.iterations(), "続きの反復数が一致しません");
    const std::vector<double> expected = whole.average_expected_utility();
    const std::vector<double> actual = resumed.average_expected_utility();
    require(expected == actual, "復元後の続きが中断しない場合と一致しません");
    require(whole.average_strategy("P0|1|") == resumed.average_strategy("P0|1|"), "復元後の平均戦略が一致しません");
}

/*
{
  "責務": { "bad_trees_are_rejected": "不正な木と設定と保存形式を std::invalid_argument で拒否することを確かめる" },
  "処理": [
    "機会の確率の合計が1でない木",
    "子の番号が親以下の木",
    "根を除く節が親を複数持つ木",
    "同じ名前の情報集合で行動数が異なる木",
    "効用の長さがプレイヤー数と違う木",
    "範囲外の alpha と、保存形式の設定の不一致"
  ],
  "エラー": { "std::runtime_error": "拒否されなかったとき" }
}
*/
void bad_trees_are_rejected() {
    GameTree wrong_sum = build_kuhn();
    wrong_sum.nodes[0].probabilities[0] = 0.5;
    expect_invalid([&wrong_sum]() { CfrSolver solver(wrong_sum); }, "確率の合計が 1 でない木を拒否しませんでした");

    GameTree backward = tiny_tree();
    backward.nodes[0].children = {0, 2};
    expect_invalid([&backward]() { CfrSolver solver(backward); }, "子の番号が親以下の木を拒否しませんでした");

    GameTree orphan = tiny_tree();
    orphan.nodes[0].children = {1, 1};
    expect_invalid([&orphan]() { CfrSolver solver(orphan); }, "親を持たない節のある木を拒否しませんでした");

    GameTree conflict = tiny_tree();
    GameNode extra;
    extra.kind = GameNodeKind::Decision;
    extra.player = 0;
    extra.info_set = "x";
    conflict.nodes.push_back(extra);
    const std::size_t extra_first = add_terminal(conflict, {0.0, 0.0});
    const std::size_t extra_second = add_terminal(conflict, {0.0, 0.0});
    conflict.nodes[3].children = {extra_first, extra_second};
    conflict.nodes[0].children = {1, 2, 3};
    expect_invalid([&conflict]() { CfrSolver solver(conflict); }, "同じ情報集合で行動数が異なる木を拒否しませんでした");

    GameTree utility = tiny_tree();
    utility.nodes[1].utilities = {1.0};
    expect_invalid([&utility]() { CfrSolver solver(utility); }, "効用の長さが違う木を拒否しませんでした");

    CfrConfig negative;
    negative.alpha = -1.0;
    expect_invalid([&negative]() { CfrSolver solver(tiny_tree(), negative); }, "範囲外の alpha を拒否しませんでした");

    CfrSolver source(tiny_tree());
    source.run(3);
    const std::string saved = source.serialize();
    CfrConfig other;
    other.variant = CfrVariant::Plus;
    CfrSolver mismatch(tiny_tree(), other);
    expect_invalid([&mismatch, &saved]() { mismatch.deserialize(saved); }, "設定の違う保存形式を拒否しませんでした");
}

/*
{
  "責務": { "three_players_keep_vector_utility": "3人の木でも期待効用がプレイヤー数の長さで返ることを確かめる" },
  "処理": [
    "先手の1人の決定と、3人分の効用を持つ終端からなる木を50反復する",
    "期待効用の長さが3で、全て有限値であることを確かめる"
  ],
  "エラー": { "std::runtime_error": "長さや値が規則に合わないとき" }
}
*/
void three_players_keep_vector_utility() {
    GameTree tree;
    tree.player_count = 3;
    GameNode root;
    root.kind = GameNodeKind::Decision;
    root.player = 0;
    root.info_set = "three";
    tree.nodes.push_back(root);
    const std::size_t first = add_terminal(tree, {1.0, -1.0, 0.0});
    const std::size_t second = add_terminal(tree, {0.0, 0.0, 0.0});
    tree.nodes[0].children = {first, second};

    CfrSolver solver(tree);
    solver.run(50);
    const std::vector<double> utility = solver.average_expected_utility();
    require(utility.size() == 3, "3人の期待効用の長さが 3 ではありません");
    for (const double value : utility) {
        require(std::isfinite(value), "3人の期待効用が有限ではありません");
    }
}

/*
{
  "責務": { "push_decision": "手番の節を木に追加して番号を返す（子は後から足す）" },
  "引数": { "tree": "追加先の木", "player": "手番のプレイヤー", "info_set": "情報集合の名前" },
  "戻り値": { "index": "追加した節の番号" }
}
*/
std::size_t push_decision(GameTree& tree, const std::size_t player, const std::string& info_set) {
    GameNode node;
    node.kind = GameNodeKind::Decision;
    node.player = player;
    node.info_set = info_set;
    tree.nodes.push_back(node);
    return tree.nodes.size() - 1;
}

/*
{
  "責務": { "build_simultaneous": "2人が同時に2つの行動から選ぶ2x2の木を作る（後手は先手の行動を知らない）" },
  "処理": [
    "先手の節は情報集合 p0、後手の節は情報集合 p1 とし、後手の節は先手の行動ごとに1つずつ置く",
    "with_chance が真なら、根は確率 0.3 と 0.7 の機会の節で、その先に先手の節が2つ並ぶ（先手は機会の結果を知らない）"
  ],
  "引数": {
    "first_payoff": "先手の効用 [先手の行動][後手の行動]",
    "second_payoff": "後手の効用 [先手の行動][後手の行動]",
    "with_chance": "根に機会の節を置くか"
  },
  "戻り値": { "tree": "2人の木" }
}
*/
GameTree build_simultaneous(const std::vector<std::vector<double>>& first_payoff,
                            const std::vector<std::vector<double>>& second_payoff, const bool with_chance) {
    GameTree tree;
    tree.player_count = 2;
    std::vector<std::size_t> first_nodes;
    if (with_chance) {
        GameNode root;
        root.kind = GameNodeKind::Chance;
        root.probabilities = {0.3, 0.7};
        tree.nodes.push_back(root);
        first_nodes.push_back(push_decision(tree, 0, "p0"));
        first_nodes.push_back(push_decision(tree, 0, "p0"));
        tree.nodes[0].children = first_nodes;
    } else {
        first_nodes.push_back(push_decision(tree, 0, "p0"));
    }

    for (const std::size_t first : first_nodes) {
        for (std::size_t first_action = 0; first_action < 2; ++first_action) {
            const std::size_t second = push_decision(tree, 1, "p1");
            tree.nodes[first].children.push_back(second);
            for (std::size_t second_action = 0; second_action < 2; ++second_action) {
                const std::size_t terminal = add_terminal(
                    tree, {first_payoff[first_action][second_action], second_payoff[first_action][second_action]});
                tree.nodes[second].children.push_back(terminal);
            }
        }
    }
    return tree;
}

/*
{
  "責務": { "sampled_matching_pennies_is_mixed": "外部サンプリングの MCCFR が、マッチング・ペニーの混合均衡（各 1/2、期待効用 0）へ近づくことを確かめる" },
  "処理": [
    "機会の節の有無と3種類の variant で、同じシードの乱数から20000反復を行う",
    "平均戦略が両者とも 1/2 の近く（許容差 0.03）、先手の期待効用が 0 の近くであることを確かめる",
    "Plus では累積 regret が 0 以上であることを確かめる"
  ],
  "エラー": { "std::runtime_error": "収束しない、または regret が負のとき" }
}
*/
void sampled_matching_pennies_is_mixed() {
    const std::vector<std::vector<double>> first = {{1.0, -1.0}, {-1.0, 1.0}};
    const std::vector<std::vector<double>> second = {{-1.0, 1.0}, {1.0, -1.0}};
    const std::vector<CfrVariant> variants = {CfrVariant::Vanilla, CfrVariant::Plus, CfrVariant::Discounted};
    for (const bool with_chance : {false, true}) {
        for (const CfrVariant variant : variants) {
            CfrConfig config;
            config.variant = variant;
            CfrSolver solver(build_simultaneous(first, second, with_chance), config);
            std::mt19937_64 rng(20261225);
            solver.run_external_sampling(20000, rng);
            require(solver.iterations() == 20000, "反復数が 20000 ではありません");

            const std::vector<double> p0 = solver.average_strategy("p0");
            const std::vector<double> p1 = solver.average_strategy("p1");
            require(std::fabs(p0[0] - 0.5) < 0.03 && std::fabs(p0[1] - 0.5) < 0.03,
                    "先手の平均戦略が 1/2 の近くにありません");
            require(std::fabs(p1[0] - 0.5) < 0.03 && std::fabs(p1[1] - 0.5) < 0.03,
                    "後手の平均戦略が 1/2 の近くにありません");
            const std::vector<double> utility = solver.average_expected_utility();
            require(std::fabs(utility[0]) < 0.03, "先手の期待効用が 0 の近くにありません");

            if (variant == CfrVariant::Plus) {
                for (const double regret : solver.regret_sums("p0")) {
                    require(regret >= 0.0, "CFR+ の累積 regret が負です（先手）");
                }
                for (const double regret : solver.regret_sums("p1")) {
                    require(regret >= 0.0, "CFR+ の累積 regret が負です（後手）");
                }
            }
        }
    }
}

/*
{
  "責務": { "sampled_dominant_strategy_is_learned": "外部サンプリングの MCCFR が、2人とも支配行動（囚人のジレンマ型）を選ぶことを確かめる" },
  "処理": [
    "先手と後手の効用は、行動1が両方の相手の行動に対して行動0より良い対称な2x2の利得",
    "5000反復の後、両者の平均戦略で行動1の確率が 0.95 より大きいことを確かめる"
  ],
  "エラー": { "std::runtime_error": "支配行動が学習されないとき" }
}
*/
void sampled_dominant_strategy_is_learned() {
    const std::vector<std::vector<double>> first = {{3.0, 0.0}, {5.0, 1.0}};
    const std::vector<std::vector<double>> second = {{3.0, 5.0}, {0.0, 1.0}};
    CfrSolver solver(build_simultaneous(first, second, false));
    std::mt19937_64 rng(7);
    solver.run_external_sampling(5000, rng);
    require(solver.average_strategy("p0")[1] > 0.95, "先手が支配行動を学習できていません");
    require(solver.average_strategy("p1")[1] > 0.95, "後手が支配行動を学習できていません");
}

/*
{
  "責務": { "sampling_is_reproducible": "同じ木・同じ設定・同じシードなら、標本の結果が保存形式まで bit 単位で一致することを確かめる" },
  "処理": [
    "同じ木と設定の2つのソルバーに、同じシードの乱数で200反復を行う",
    "保存形式の文字列が一致し、反復数が 0 のままの生成器は状態を変えないことも確かめる"
  ],
  "エラー": { "std::runtime_error": "保存形式が一致しないとき" }
}
*/
void sampling_is_reproducible() {
    const std::vector<std::vector<double>> first = {{1.0, -1.0}, {-1.0, 1.0}};
    const std::vector<std::vector<double>> second = {{-1.0, 1.0}, {1.0, -1.0}};
    CfrSolver left(build_simultaneous(first, second, true));
    CfrSolver right(build_simultaneous(first, second, true));
    std::mt19937_64 left_rng(99);
    std::mt19937_64 right_rng(99);
    left.run_external_sampling(200, left_rng);
    right.run_external_sampling(200, right_rng);
    require(left.serialize() == right.serialize(), "同じシードの標本の結果が一致しません");

    std::mt19937_64 untouched(99);
    std::mt19937_64 reference(99);
    left.run_external_sampling(0, untouched);
    require(untouched == reference, "反復数が 0 のとき乱数の状態が進みました");
}

/*
{
  "責務": "結果サンプリングの試験で使う探索の割合。Lanctot らの MCCFR の実験と OpenSpiel の実装が使う 0.6 をそのまま使う"
}
*/
constexpr double kOutcomeEpsilon = 0.6;

/*
{
  "責務": { "outcome_matching_pennies_is_mixed": "結果サンプリングの MCCFR が、マッチング・ペニーの混合均衡（各 1/2、期待効用 0）へ近づくことを確かめる" },
  "処理": [
    "機会の節の有無と3種類の variant で、外部サンプリングの試験と同じシード・反復数・許容差を使う",
    "両者の平均戦略が 1/2 の近く、先手の期待効用が 0 の近くであることを確かめる",
    "Plus では累積 regret が 0 以上であることを確かめる"
  ],
  "エラー": { "std::runtime_error": "収束しない、または regret が負のとき" }
}
*/
void outcome_matching_pennies_is_mixed() {
    const std::vector<std::vector<double>> first = {{1.0, -1.0}, {-1.0, 1.0}};
    const std::vector<std::vector<double>> second = {{-1.0, 1.0}, {1.0, -1.0}};
    const std::vector<CfrVariant> variants = {CfrVariant::Vanilla, CfrVariant::Plus, CfrVariant::Discounted};
    for (const bool with_chance : {false, true}) {
        for (const CfrVariant variant : variants) {
            CfrConfig config;
            config.variant = variant;
            CfrSolver solver(build_simultaneous(first, second, with_chance), config);
            std::mt19937_64 rng(20261225);
            solver.run_outcome_sampling(20000, kOutcomeEpsilon, rng);
            require(solver.iterations() == 20000, "反復数が 20000 ではありません");

            for (const char* name : {"p0", "p1"}) {
                const std::vector<double> strategy = solver.average_strategy(name);
                require(std::fabs(strategy[0] - 0.5) < 0.03 && std::fabs(strategy[1] - 0.5) < 0.03,
                        "結果サンプリングの平均戦略が 1/2 の近くにありません");
                if (variant == CfrVariant::Plus) {
                    for (const double regret : solver.regret_sums(name)) {
                        require(regret >= 0.0, "結果サンプリングの CFR+ の累積 regret が負です");
                    }
                }
            }
            require(std::fabs(solver.average_expected_utility()[0]) < 0.03,
                    "結果サンプリングの先手の期待効用が 0 の近くにありません");
        }
    }
}

/*
{
  "責務": { "outcome_dominant_strategy_is_learned": "結果サンプリングの MCCFR が、2人とも支配行動（囚人のジレンマ型）を選ぶことを確かめる" },
  "処理": ["外部サンプリングの試験と同じ利得・シード・反復数で、両者の行動1の確率が 0.95 より大きいことを確かめる"],
  "エラー": { "std::runtime_error": "支配行動が学習されないとき" }
}
*/
void outcome_dominant_strategy_is_learned() {
    const std::vector<std::vector<double>> first = {{3.0, 0.0}, {5.0, 1.0}};
    const std::vector<std::vector<double>> second = {{3.0, 5.0}, {0.0, 1.0}};
    CfrSolver solver(build_simultaneous(first, second, false));
    std::mt19937_64 rng(7);
    solver.run_outcome_sampling(5000, kOutcomeEpsilon, rng);
    require(solver.average_strategy("p0")[1] > 0.95, "結果サンプリングで先手が支配行動を学習できていません");
    require(solver.average_strategy("p1")[1] > 0.95, "結果サンプリングで後手が支配行動を学習できていません");
}

/*
{
  "責務": { "outcome_sampling_is_reproducible_and_checked": "結果サンプリングが同じシードで一致し、範囲外の epsilon を状態を変えずに拒否することを確かめる" },
  "処理": [
    "同じ木の2つのソルバーに同じシードで200反復を行い、保存形式の一致を確かめる",
    "epsilon が 0・1 超・NaN のとき invalid_argument になり、保存形式と乱数の状態が変わらないことを確かめる"
  ],
  "エラー": { "std::runtime_error": "一致しない、または拒否しないとき" }
}
*/
void outcome_sampling_is_reproducible_and_checked() {
    const std::vector<std::vector<double>> first = {{1.0, -1.0}, {-1.0, 1.0}};
    const std::vector<std::vector<double>> second = {{-1.0, 1.0}, {1.0, -1.0}};
    CfrSolver left(build_simultaneous(first, second, true));
    CfrSolver right(build_simultaneous(first, second, true));
    std::mt19937_64 left_rng(99);
    std::mt19937_64 right_rng(99);
    left.run_outcome_sampling(200, kOutcomeEpsilon, left_rng);
    right.run_outcome_sampling(200, kOutcomeEpsilon, right_rng);
    require(left.serialize() == right.serialize(), "同じシードの結果サンプリングが一致しません");

    const std::string saved = left.serialize();
    const std::mt19937_64 before = left_rng;
    for (const double epsilon : {0.0, 1.5, std::nan("")}) {
        expect_invalid([&left, &left_rng, epsilon]() { left.run_outcome_sampling(1, epsilon, left_rng); },
                       "範囲外の epsilon を拒否しませんでした");
    }
    require(left.serialize() == saved && left_rng == before, "拒否した呼び出しで状態が変わりました");
}

/*
{
  "責務": { "sampled_three_players_learn_single_decision": "3人の木（決定は先手の1回だけ）で、2つの標本の方式が先手の良い行動を学ぶことを確かめる" },
  "処理": [
    "先手の行動0だけが先手に効用1を与える3人の木で、5000反復を行う",
    "期待効用の長さが3で、先手の行動0の確率が 0.95 より大きいことを確かめる"
  ],
  "エラー": { "std::runtime_error": "長さや戦略が規則に合わないとき" },
  "補足": ["複数の手番がある3人以上の一般和は、目標の均衡概念が未定のため確かめない（#229）"]
}
*/
void sampled_three_players_learn_single_decision() {
    GameTree tree;
    tree.player_count = 3;
    push_decision(tree, 0, "three");
    const std::size_t first = add_terminal(tree, {1.0, -1.0, 0.0});
    const std::size_t second = add_terminal(tree, {0.0, 0.0, 0.0});
    tree.nodes[0].children = {first, second};

    CfrSolver external(tree);
    CfrSolver outcome(tree);
    std::mt19937_64 external_rng(7);
    std::mt19937_64 outcome_rng(7);
    external.run_external_sampling(5000, external_rng);
    outcome.run_outcome_sampling(5000, kOutcomeEpsilon, outcome_rng);
    for (const CfrSolver* solver : {&external, &outcome}) {
        require(solver->average_expected_utility().size() == 3, "3人の期待効用の長さが 3 ではありません");
        require(solver->average_strategy("three")[0] > 0.95, "3人の木で先手の良い行動を学習できていません");
    }
}

} /* namespace */

int main() {
    try {
        kuhn_value_converges();
        regret_and_average_are_kept();
        dominant_action_is_learned();
        resume_matches_uninterrupted();
        bad_trees_are_rejected();
        three_players_keep_vector_utility();
        sampled_matching_pennies_is_mixed();
        sampled_dominant_strategy_is_learned();
        sampling_is_reproducible();
        outcome_matching_pennies_is_mixed();
        outcome_dominant_strategy_is_learned();
        outcome_sampling_is_reproducible_and_checked();
        sampled_three_players_learn_single_decision();
    } catch (const std::exception& error) {
        std::cerr << "cfr_solver_test: 失敗: " << error.what() << "\n";
        return 1;
    }
    std::cout << "cfr_solver_test: 成功\n";
    return 0;
}
