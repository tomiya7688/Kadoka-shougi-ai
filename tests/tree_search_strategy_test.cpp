#include "kadoka/tree_strategy/tree_search_strategy.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::tree_strategy::backup;
using kadoka::tree_strategy::ChildStats;
using kadoka::tree_strategy::PuctStrategy;
using kadoka::tree_strategy::UctStrategy;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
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
//   責務: [test_backup_updates_visits_and_value: visit/value updateが訪問数と合計を更新することを確かめる],
//   処理: [1: 2回backupする] [2: 訪問数・合計・平均を確かめる] [3: 非有限値が拒否されるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_backup_updates_visits_and_value() {
    ChildStats child;
    require(child.mean_value() == 0.0, "unvisited mean must be 0");
    backup(child, 1.0);
    backup(child, 0.0);
    require(child.visits == 2, "backup must count visits");
    require(child.value_sum == 1.0, "backup must add value");
    require(child.mean_value() == 0.5, "mean must be value_sum / visits");
    bool thrown = false;
    try {
        backup(child, std::numeric_limits<double>::quiet_NaN());
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "non-finite backup value must be rejected");
    require(child.visits == 2, "rejected backup must not change visits");
}

// {
//   責務: [test_uct_tries_unvisited_first: UCTが未訪問の子を最優先することを確かめる],
//   処理: [1: 訪問済みの子と未訪問の子を並べる] [2: 未訪問の添字が返るか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_uct_tries_unvisited_first() {
    UctStrategy uct(1.0);
    std::vector<ChildStats> children{{10, 9.0, 0.0}, {0, 0.0, 0.0}, {5, 4.5, 0.0}};
    const auto index = uct.select_child(children);
    require(index.has_value() && *index == 1, "UCT must pick the unvisited child first");
    require(uct.name() == "uct", "uct name");
}

// {
//   責務: [test_uct_prefers_higher_mean_when_equal_visits: 訪問数が同じなら平均価値が高い子を選ぶことを確かめる],
//   処理: [1: 訪問数を同じにして平均を変える] [2: 平均の高い添字が返るか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_uct_prefers_higher_mean_when_equal_visits() {
    UctStrategy uct(0.0);
    std::vector<ChildStats> children{{4, 1.0, 0.0}, {4, 3.0, 0.0}, {4, 2.0, 0.0}};
    const auto index = uct.select_child(children);
    require(index.has_value() && *index == 1, "UCT with no exploration must pick the highest mean");
}

// {
//   責務: [test_uct_tie_keeps_first: 同点では先の添字を選ぶことを確かめる],
//   処理: [1: 完全に同じ統計の子を並べる] [2: 先頭が返るか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_uct_tie_keeps_first() {
    UctStrategy uct(1.0);
    std::vector<ChildStats> children{{3, 1.5, 0.0}, {3, 1.5, 0.0}};
    const auto index = uct.select_child(children);
    require(index.has_value() && *index == 0, "UCT tie must keep the first index");
}

// {
//   責務: [test_puct_uses_prior: PUCTが事前確率の高い子を優先することを確かめる],
//   処理: [1: 平均と訪問数が同じで事前確率だけ違う子を並べる] [2: 事前確率の高い添字が返るか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_puct_uses_prior() {
    PuctStrategy puct(1.0);
    std::vector<ChildStats> children{{2, 1.0, 0.1}, {2, 1.0, 0.7}, {2, 1.0, 0.2}};
    const auto index = puct.select_child(children);
    require(index.has_value() && *index == 1, "PUCT must prefer the larger prior");
    require(puct.name() == "puct", "puct name");
}

// {
//   責務: [test_empty_and_bad_inputs: 子が無い場合と不正な入力を確かめる],
//   処理: [1: 空の子でnulloptを返すか確かめる] [2: 負の事前確率・負の係数を拒否するか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_empty_and_bad_inputs() {
    UctStrategy uct(1.0);
    PuctStrategy puct(1.0);
    const std::vector<ChildStats> empty;
    require(!uct.select_child(empty).has_value(), "UCT empty must be nullopt");
    require(!puct.select_child(empty).has_value(), "PUCT empty must be nullopt");

    bool thrown = false;
    try {
        const std::vector<ChildStats> bad{{0, 0.0, -0.1}};
        (void)puct.select_child(bad);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "negative prior must be rejected");

    thrown = false;
    try {
        UctStrategy invalid(-1.0);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "negative exploration must be rejected");
}

// {
//   責務: [test_search_loop_concentrates_visits: 更新を繰り返すと良い子に訪問が集まることを確かめる],
//   処理: [1: 3つの子を用意し、子ごとに固定の価値を返す仮の探索を200回回す] [2: 最良の子の訪問が最多になるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_search_loop_concentrates_visits() {
    UctStrategy uct(1.4);
    const std::vector<double> truth{0.2, 0.8, 0.5};
    std::vector<ChildStats> children(3);
    for (int step = 0; step < 200; ++step) {
        const auto index = uct.select_child(children);
        require(index.has_value(), "search loop must always select a child");
        backup(children[*index], truth[*index]);
    }
    require(children[1].visits > children[0].visits && children[1].visits > children[2].visits,
            "the best child must receive the most visits");
}

// {
//   責務: [test_non_finite_exploration_rejected: 非有限の探索係数を拒否することを確かめる],
//   処理: [1: NaNと無限大を両戦略の係数に渡し、拒否を確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [拒否されなければruntime_error]
// }
void test_non_finite_exploration_rejected() {
    for (const double value : {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()}) {
        bool uct_thrown = false;
        try {
            UctStrategy invalid(value);
        } catch (const std::invalid_argument&) {
            uct_thrown = true;
        }
        require(uct_thrown, "non-finite UCT exploration must be rejected");

        bool puct_thrown = false;
        try {
            PuctStrategy invalid(value);
        } catch (const std::invalid_argument&) {
            puct_thrown = true;
        }
        require(puct_thrown, "non-finite PUCT exploration must be rejected");
    }
}

// {
//   責務: [test_puct_zero_prior_scores_mean_only: 事前確率0の子は平均価値だけで比べることを確かめる],
//   処理: [1: 全ての子の事前確率を0にする] [2: 訪問が多くても平均の高い子が選ばれるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_puct_zero_prior_scores_mean_only() {
    PuctStrategy puct(10.0);
    const std::vector<ChildStats> children{{1, 0.1, 0.0}, {100, 20.0, 0.0}};
    const auto index = puct.select_child(children);
    require(index.has_value() && *index == 1, "zero prior must leave only the mean value");
}

} // namespace

int main() {
    try {
        test_backup_updates_visits_and_value();
        test_uct_tries_unvisited_first();
        test_uct_prefers_higher_mean_when_equal_visits();
        test_uct_tie_keeps_first();
        test_puct_uses_prior();
        test_empty_and_bad_inputs();
        test_search_loop_concentrates_visits();
        test_non_finite_exploration_rejected();
        test_puct_zero_prior_scores_mean_only();
    } catch (const std::exception& error) {
        std::cerr << "tree_search_strategy_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
