#include "kadoka/cfr/cfr.hpp"

#include <cmath>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::cfr::CfrOptions;
using kadoka::cfr::CfrSolver;
using kadoka::cfr::DcfrParams;
using kadoka::cfr::ExternalSamplingSolver;
using kadoka::cfr::GameTree;
using kadoka::cfr::Variant;
using kadoka::cfr::sample_index;

/* {"責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する", "処理": ["1: 条件が偽なら例外を送出する"], "引数": {"condition": "期待条件", "message": "失敗理由"}, "戻り値": {}, "副作用": "なし", "エラー": "期待条件が偽ならruntime_error"} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {"責務": "expect_throw: 関数が指定した例外を送出することを確かめる", "処理": ["1: 関数を呼び、例外が出なければ失敗にする", "2: 例外の型が違えば失敗にする"], "引数": {"action": "検査する処理", "message": "失敗理由"}, "戻り値": {}, "副作用": "なし", "エラー": "例外が出ない・型が違う時 runtime_error"} */
template <typename Exception, typename Action> void expect_throw(Action action, const std::string& message) {
    try {
        action();
    } catch (const Exception&) {
        return;
    } catch (const std::exception& error) {
        throw std::runtime_error(message + "（別の例外: " + error.what() + "）");
    }
    throw std::runtime_error(message + "（例外が出なかった）");
}

/* {"責務": "showdown: カードの大小で勝者を決め、勝者側の利得（敗者側は符号を反転）を返す", "処理": ["1: c1 が大きければ +stake、そうでなければ -stake を返す"], "引数": {"c1": "P1 のカード（0=J,1=Q,2=K）", "c2": "P2 のカード", "stake": "勝った時の利得"}, "戻り値": {"utility": "P1 の利得"}, "副作用": "なし", "エラー": "なし"} */
double showdown(const int c1, const int c2, const double stake) {
    return c1 > c2 ? stake : -stake;
}

/* {
  "責務": "Kuhn poker の1つの履歴（カード配り済み）の節を再帰的に作る。行動 0 はパス、1 はベット。情報集合は P1 の初手=c1、P1 の pb 後=3+c1、P2 の p 後=6+c2、P2 の b 後=9+c2",
  "処理": [
    "1: 終局の履歴（pp, pbp, pbb, bp, bb）は利得を入れた終局節にする",
    "2: 手番の履歴は、子を先に作ってから手番の節を作る"
  ],
  "引数": {
    "tree": "作成先のゲーム木",
    "history": "行動の履歴（p か b の列）",
    "c1": "P1 のカード",
    "c2": "P2 のカード"
  },
  "戻り値": {"node": "作った節の番号"},
  "副作用": "tree に節を追加する",
  "エラー": "未知の履歴は logic_error"
} */
int build_history(GameTree& tree, const std::string& history, const int c1, const int c2) {
    if (history == "pp")
        return tree.add_terminal({showdown(c1, c2, 1.0), -showdown(c1, c2, 1.0)});
    if (history == "bb")
        return tree.add_terminal({showdown(c1, c2, 2.0), -showdown(c1, c2, 2.0)});
    if (history == "pbb")
        return tree.add_terminal({showdown(c1, c2, 2.0), -showdown(c1, c2, 2.0)});
    if (history == "pbp")
        return tree.add_terminal({-1.0, 1.0});
    if (history == "bp")
        return tree.add_terminal({1.0, -1.0});
    if (history.empty()) {
        const int pass = build_history(tree, "p", c1, c2);
        const int bet = build_history(tree, "b", c1, c2);
        return tree.add_player_node(0, c1, {pass, bet});
    }
    if (history == "p") {
        const int check = build_history(tree, "pp", c1, c2);
        const int bet = build_history(tree, "pb", c1, c2);
        return tree.add_player_node(1, 6 + c2, {check, bet});
    }
    if (history == "b") {
        const int fold = build_history(tree, "bp", c1, c2);
        const int call = build_history(tree, "bb", c1, c2);
        return tree.add_player_node(1, 9 + c2, {fold, call});
    }
    if (history == "pb") {
        const int fold = build_history(tree, "pbp", c1, c2);
        const int call = build_history(tree, "pbb", c1, c2);
        return tree.add_player_node(0, 3 + c1, {fold, call});
    }
    throw std::logic_error("未知の履歴です: " + history);
}

/* {
  "責務": "Kuhn poker（3枚、各自1枚、2人零和）の展開型ゲーム木を作る。偶然の節が6通りのカード配りを確率 1/6 で選ぶ",
  "処理": [
    "1: 相異なるカードの組（6通り）ごとに履歴の木を作る",
    "2: 偶然の節を根にする"
  ],
  "引数": {},
  "戻り値": {"tree": "検査済みの前のゲーム木（根設定済み）"},
  "副作用": "なし",
  "エラー": "なし"
} */
GameTree build_kuhn() {
    GameTree tree(2);
    std::vector<int> children;
    std::vector<double> probabilities;
    for (int c1 = 0; c1 < 3; ++c1) {
        for (int c2 = 0; c2 < 3; ++c2) {
            if (c1 == c2)
                continue;
            children.push_back(build_history(tree, "", c1, c2));
            probabilities.push_back(1.0 / 6.0);
        }
    }
    tree.set_root(tree.add_chance(children, probabilities));
    tree.validate();
    return tree;
}

/* {
  "責務": "Kuhn poker の P1 の既知の均衡値（-1/18）に、3変種の平均戦略の期待利得が収束することを確かめる",
  "処理": ["1: 各変種を5000回反復する", "2: 両プレイヤーの平均戦略の期待利得が理論値から0.01以内かを検査する"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": "収束しなければ runtime_error"
} */
void test_kuhn_converges() {
    const GameTree tree = build_kuhn();
    const double expected = -1.0 / 18.0;
    const std::vector<Variant> variants{Variant::Cfr, Variant::CfrPlus, Variant::Dcfr};
    for (const Variant variant : variants) {
        CfrSolver solver(tree, CfrOptions{variant, DcfrParams{}});
        solver.run(5000);
        require(solver.iterations() == 5000, "反復数が一致しません");
        const double value0 = solver.average_value(0);
        const double value1 = solver.average_value(1);
        require(std::fabs(value0 - expected) < 0.01, "P1 の平均戦略の期待利得が理論値に収束していません");
        require(std::fabs(value1 + expected) < 0.01, "P2 の平均戦略の期待利得が零和の理論値に収束していません");
    }
}

/* {
  "責務": "情報集合ごとの平均戦略が確率分布であり、regret と平均戦略の和が保存され、CFR+ の regret が0以上であることを確かめる",
  "処理": [
    "1: 全情報集合について、行動数と regret・平均戦略の長さが一致することを確かめる",
    "2: 平均戦略が0以上で和が1であることを確かめる",
    "3: CFR+ の regret が0以上であることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": "違反があれば runtime_error"
} */
void test_regret_and_average_are_stored() {
    const GameTree tree = build_kuhn();
    CfrSolver solver(tree, CfrOptions{Variant::CfrPlus, DcfrParams{}});
    solver.run(300);
    require(tree.num_info_sets() == 12, "Kuhn poker の情報集合は12個です");
    for (int s = 0; s < tree.num_info_sets(); ++s) {
        const auto actions = static_cast<std::size_t>(tree.num_actions(s));
        require(solver.regret(s).size() == actions, "regret の長さが行動数と一致しません");
        require(solver.strategy_sum(s).size() == actions, "平均戦略の和の長さが行動数と一致しません");
        const std::vector<double> average = solver.average_strategy(s);
        const std::vector<double> current = solver.current_strategy(s);
        double total = 0.0;
        double total_current = 0.0;
        for (std::size_t a = 0; a < actions; ++a) {
            require(average[a] >= 0.0 && current[a] >= 0.0, "戦略が負の確率を含みます");
            require(solver.regret(s)[a] >= 0.0, "CFR+ の regret が負になりました");
            total += average[a];
            total_current += current[a];
        }
        require(std::fabs(total - 1.0) < 1e-12, "平均戦略の和が1になりません");
        require(std::fabs(total_current - 1.0) < 1e-12, "現在の戦略の和が1になりません");
    }
}

/* {
  "責務": "反復を分けて実行しても、一度にまとめて実行した時と同じ結果になることを確かめる（保存した状態からの再開）",
  "処理": ["1: 300回と200回に分けた解と500回の解を比べる", "2: 平均戦略の全要素が完全に一致するかを検査する"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": "不一致があれば runtime_error"
} */
void test_resume_matches_single_run() {
    const GameTree tree = build_kuhn();
    CfrSolver split(tree, CfrOptions{Variant::Dcfr, DcfrParams{}});
    split.run(300);
    split.run(200);
    CfrSolver whole(tree, CfrOptions{Variant::Dcfr, DcfrParams{}});
    whole.run(500);
    require(split.iterations() == 500 && whole.iterations() == 500, "反復数が一致しません");
    for (int s = 0; s < tree.num_info_sets(); ++s)
        require(split.average_strategy(s) == whole.average_strategy(s), "分割実行と一括実行で平均戦略が一致しません");
}

/* {
  "責務": "3人ゲームで、手番のプレイヤーの支配的な行動が平均戦略に現れることを確かめる（多人数の利得ベクトルとプレイヤー番号の扱い）",
  "処理": [
    "1: 0番の手番が行動0で利得 (1,0,0)、行動1で (0,0,0) を得る木を作る",
    "2: CFR と CFR+ で200回反復し、行動0の平均確率が0.99以上かを検査する",
    "3: 利得ベクトルの個数が違う終局は拒否されることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": "違反があれば runtime_error"
} */
void test_three_player_dominant_action() {
    GameTree tree(3);
    const int good = tree.add_terminal({1.0, 0.0, 0.0});
    const int bad = tree.add_terminal({0.0, 0.0, 0.0});
    tree.set_root(tree.add_player_node(0, 0, {good, bad}));
    tree.validate();
    require(tree.num_players() == 3, "プレイヤー数が一致しません");
    for (const Variant variant : {Variant::Cfr, Variant::CfrPlus}) {
        CfrSolver solver(tree, CfrOptions{variant, DcfrParams{}});
        solver.run(200);
        require(solver.average_strategy(0)[0] >= 0.99, "支配的な行動の平均確率が十分に高くなりません");
        require(std::fabs(solver.average_value(0) - 1.0) < 0.01, "3人ゲームの期待利得が一致しません");
    }
    expect_throw<std::invalid_argument>(
        [] {
            GameTree bad_tree(3);
            bad_tree.add_terminal({1.0, 0.0});
        },
        "利得ベクトルの個数の検査がありません");
}

/* {
  "責務": "不正なゲーム木と引数を拒否することを確かめる",
  "処理": [
    "1: プレイヤー数0、確率の和が1でない偶然の節、食い違う行動数の情報集合を拒否する",
    "2: 根が無い木、到達できない節を含む木を拒否する",
    "3: 負の反復回数、範囲外の情報集合、負の割引指数を拒否する"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": "拒否されない時 runtime_error"
} */
void test_invalid_inputs_are_rejected() {
    expect_throw<std::invalid_argument>([] { GameTree zero(0); }, "プレイヤー数0を拒否しません");
    expect_throw<std::invalid_argument>(
        [] {
            GameTree tree(2);
            const int a = tree.add_terminal({1.0, -1.0});
            const int b = tree.add_terminal({-1.0, 1.0});
            tree.add_chance({a, b}, {0.4, 0.4});
        },
        "確率の和が1でない偶然の節を拒否しません");
    expect_throw<std::invalid_argument>(
        [] {
            GameTree tree(2);
            const int a = tree.add_terminal({1.0, -1.0});
            const int b = tree.add_terminal({-1.0, 1.0});
            tree.add_player_node(0, 0, {a, b});
            tree.add_player_node(0, 0, {a});
        },
        "食い違う行動数の情報集合を拒否しません");
    expect_throw<std::invalid_argument>(
        [] {
            GameTree tree(2);
            tree.add_terminal({1.0, -1.0});
            tree.validate();
        },
        "根が無い木を拒否しません");
    expect_throw<std::invalid_argument>(
        [] {
            GameTree tree(2);
            const int a = tree.add_terminal({1.0, -1.0});
            tree.add_terminal({-1.0, 1.0});
            tree.set_root(a);
            tree.validate();
        },
        "到達できない節を含む木を拒否しません");
    const GameTree tree = build_kuhn();
    expect_throw<std::invalid_argument>(
        [&tree] { CfrSolver solver(tree, CfrOptions{Variant::Dcfr, DcfrParams{-1.0, 0.5, 2.0}}); },
        "負の割引指数を拒否しません");
    CfrSolver solver(tree, CfrOptions{});
    expect_throw<std::invalid_argument>([&solver] { solver.run(-1); }, "負の反復回数を拒否しません");
    expect_throw<std::out_of_range>([&solver] { solver.average_strategy(99); }, "範囲外の情報集合を拒否しません");
    expect_throw<std::out_of_range>([&solver] { solver.average_value(2); }, "範囲外のプレイヤーを拒否しません");
}

/* {
  "責務": "sample_index が累積確率で添字を選び、不正な入力を拒否することを確かめる",
  "処理": [
    "1: 確率 (0.2, 0.3, 0.5) で u=0.1, 0.25, 0.6 を与え、添字 0, 1, 2 が選ばれることを確かめる",
    "2: 確率0の添字は選ばれないことを確かめる",
    "3: 空の列、負の確率、範囲外の u、全て0の確率を拒否することを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": "違反があれば runtime_error"
} */
void test_sample_index_selects_by_cumulative() {
    const std::vector<double> probabilities{0.2, 0.3, 0.5};
    require(sample_index(probabilities, 0.1) == 0, "u=0.1 は添字0を選ぶべきです");
    require(sample_index(probabilities, 0.25) == 1, "u=0.25 は添字1を選ぶべきです");
    require(sample_index(probabilities, 0.6) == 2, "u=0.6 は添字2を選ぶべきです");
    require(sample_index({0.0, 1.0, 0.0}, 0.0) == 1, "確率0の添字が選ばれました");
    expect_throw<std::invalid_argument>([] { sample_index({}, 0.5); }, "空の確率列を拒否しません");
    expect_throw<std::invalid_argument>([] { sample_index({-0.5, 1.5}, 0.5); }, "負の確率を拒否しません");
    expect_throw<std::invalid_argument>([] { sample_index({0.5, 0.5}, 1.0); }, "u=1 を拒否しません");
    expect_throw<std::invalid_argument>([] { sample_index({0.0, 0.0}, 0.5); }, "全て0の確率を拒否しません");
}

/* {
  "責務": "外部サンプリング MCCFR が Kuhn poker の P1 の理論値（-1/18）に、十分な反復の後に近づくことを確かめる",
  "処理": [
    "1: シード 1 で 20000 回反復する（仮の値（#229））",
    "2: 両プレイヤーの平均戦略の期待利得が理論値から 0.02 以内かを検査する（仮の値（#229））"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": "収束しなければ runtime_error"
} */
void test_external_sampling_converges() {
    const GameTree tree = build_kuhn();
    ExternalSamplingSolver solver(tree, 1);
    solver.run(20000); // 仮の値（#229）
    require(solver.iterations() == 20000, "反復数が一致しません");
    const double expected = -1.0 / 18.0;
    require(std::fabs(solver.average_value(0) - expected) < 0.02, "P1 の平均戦略の期待利得が理論値に近づいていません"); // 仮の値（#229）
    require(std::fabs(solver.average_value(1) + expected) < 0.02, "P2 の平均戦略の期待利得が零和の理論値に近づいていません"); // 仮の値（#229）
    for (int s = 0; s < tree.num_info_sets(); ++s) {
        double total = 0.0;
        for (const double value : solver.average_strategy(s))
            total += value;
        require(std::fabs(total - 1.0) < 1e-12, "平均戦略の和が1になりません");
    }
}

/* {
  "責務": "同じシードでは結果が一致し、反復を分けて実行しても一括実行と一致する（乱数の状態を保存した再開）ことを確かめる",
  "処理": [
    "1: シード 7 で 300 回と 200 回に分けた解と、500 回の一括の解の平均戦略を比べる",
    "2: 同じシードの別の解と、regret と平均戦略の和が完全に一致するかを検査する"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": "不一致があれば runtime_error"
} */
void test_external_sampling_is_reproducible_and_resumable() {
    const GameTree tree = build_kuhn();
    ExternalSamplingSolver split(tree, 7);
    split.run(300);
    split.run(200);
    ExternalSamplingSolver whole(tree, 7);
    whole.run(500);
    require(split.iterations() == 500 && whole.iterations() == 500, "反復数が一致しません");
    for (int s = 0; s < tree.num_info_sets(); ++s) {
        require(split.average_strategy(s) == whole.average_strategy(s), "分割実行と一括実行で平均戦略が一致しません");
        require(split.regret(s) == whole.regret(s), "分割実行と一括実行で regret が一致しません");
        require(split.strategy_sum(s) == whole.strategy_sum(s), "分割実行と一括実行で平均戦略の和が一致しません");
    }
}

/* {
  "責務": "外部サンプリング MCCFR が不正な木と引数を拒否することを確かめる",
  "処理": [
    "1: 1人のゲーム木と負の反復回数を拒否する",
    "2: 範囲外の情報集合を拒否する"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": "拒否されない時 runtime_error"
} */
void test_external_sampling_rejects_invalid_inputs() {
    expect_throw<std::invalid_argument>(
        [] {
            GameTree tree(1);
            tree.set_root(tree.add_terminal({1.0}));
            ExternalSamplingSolver solver(tree, 1);
        },
        "1人のゲーム木を拒否しません");
    const GameTree tree = build_kuhn();
    ExternalSamplingSolver solver(tree, 1);
    expect_throw<std::invalid_argument>([&solver] { solver.run(-1); }, "負の反復回数を拒否しません");
    expect_throw<std::out_of_range>([&solver] { solver.average_strategy(99); }, "範囲外の情報集合を拒否しません");
}

} // namespace

int main() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests{
        {"kuhn_converges", test_kuhn_converges},
        {"regret_and_average_are_stored", test_regret_and_average_are_stored},
        {"resume_matches_single_run", test_resume_matches_single_run},
        {"three_player_dominant_action", test_three_player_dominant_action},
        {"invalid_inputs_are_rejected", test_invalid_inputs_are_rejected},
        {"sample_index_selects_by_cumulative", test_sample_index_selects_by_cumulative},
        {"external_sampling_converges", test_external_sampling_converges},
        {"external_sampling_is_reproducible_and_resumable", test_external_sampling_is_reproducible_and_resumable},
        {"external_sampling_rejects_invalid_inputs", test_external_sampling_rejects_invalid_inputs},
    };
    int failures = 0;
    for (const auto& [name, test] : tests) {
        try {
            test();
            std::cout << "OK " << name << '\n';
        } catch (const std::exception& error) {
            ++failures;
            std::cout << "FAIL " << name << ": " << error.what() << '\n';
        }
    }
    return failures == 0 ? 0 : 1;
}
