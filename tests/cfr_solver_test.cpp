/*
{
  "責務": "CFR・CFR+・DCFR の収束、regret と平均戦略の保存、保存形式の往復、不正な木の拒否を検証する（Issue #229）",
  "依存": ["kadoka_shogi_cfr"]
}
*/

#include "kadoka/cfr/cfr_solver.hpp"

#include <cmath>
#include <cstddef>
#include <functional>
#include <iostream>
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

} /* namespace */

int main() {
    try {
        kuhn_value_converges();
        regret_and_average_are_kept();
        dominant_action_is_learned();
        resume_matches_uninterrupted();
        bad_trees_are_rejected();
        three_players_keep_vector_utility();
    } catch (const std::exception& error) {
        std::cerr << "cfr_solver_test: 失敗: " << error.what() << "\n";
        return 1;
    }
    std::cout << "cfr_solver_test: 成功\n";
    return 0;
}
