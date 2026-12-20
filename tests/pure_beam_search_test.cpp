#include "kadoka/beam/beam_search.hpp"

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <vector>

namespace {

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

/*
{
  "責務": "SyntheticGame: 節番号で決まる固定の完全 b 分木を、Beam Search の境界として与える",
  "フィールド": {
    "branching": "各節の子の数 b",
    "height": "根から葉までの段数（この段の節は子を持たない）",
    "children_calls": "children を呼んだ回数",
    "probe_calls": "probe を呼んだ回数",
    "terminal_expansions": "終局の節に children を呼んだ回数（0であるべき）"
  },
  "補足": ["節 id の並びは b 進木の番号（根は0、子は id*b+1..id*b+b）", "終局の節は id が 7 の倍数で、子を持たない"]
}
*/
class SyntheticGame final : public kadoka::beam::BeamGame {
  public:
    SyntheticGame(std::size_t branching, int height) : branching_(branching), height_(height) {}

    // {
    //   責務: [children: 節の子を列挙する（葉と終局の節は子を持たない）],
    //   引数: [node: 節の id],
    //   戻り値: [children: 子の id の列],
    //   副作用: [呼び出し回数を数える],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::vector<kadoka::beam::NodeHandle> children(kadoka::beam::NodeHandle node) override {
        ++children_calls;
        if (is_terminal(node)) {
            ++terminal_expansions;
            return {};
        }
        if (level(node) >= height_) {
            return {};
        }
        std::vector<kadoka::beam::NodeHandle> out;
        for (std::size_t k = 1; k <= branching_; ++k) {
            out.push_back(node * branching_ + k);
        }
        return out;
    }

    // {
    //   責務: [probe: 節の終局の有無と手番側の値を返す],
    //   引数: [node: 節の id] [ply: 根からの手数（未使用）],
    //   戻り値: [probe: 終局の有無と値],
    //   副作用: [呼び出し回数を数える],
    //   エラー: [なし]
    // }
    [[nodiscard]] kadoka::beam::BeamProbe probe(kadoka::beam::NodeHandle node, int /*ply*/) override {
        ++probe_calls;
        if (is_terminal(node)) {
            return kadoka::beam::BeamProbe{true, node % 2 == 0 ? 500 : -500};
        }
        return kadoka::beam::BeamProbe{false, static_cast<int>((node * 2654435761ULL) % 201) - 100};
    }

    std::uint64_t children_calls = 0;
    std::uint64_t probe_calls = 0;
    std::uint64_t terminal_expansions = 0;

  private:
    // {
    //   責務: [is_terminal: 節が終局かを返す],
    //   引数: [node: 節の id],
    //   戻り値: [終局なら true],
    //   副作用: [なし],
    //   エラー: [根は終局にしない]
    // }
    [[nodiscard]] bool is_terminal(kadoka::beam::NodeHandle node) const {
        return node != 0 && node % 7 == 0;
    }

    // {
    //   責務: [level: 節の段（根は0）を返す],
    //   引数: [node: 節の id],
    //   戻り値: [段の番号],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] int level(kadoka::beam::NodeHandle node) const {
        std::size_t first = 0;
        std::size_t count = 1;
        int depth = 0;
        while (node >= first + count) {
            first += count;
            count *= branching_;
            ++depth;
        }
        return depth;
    }

    std::size_t branching_;
    int height_;
};

// {
//   責務: [EmptyGame: 根に合法手が無い境界を与える],
//   戻り値: [children は常に空]
// }
class EmptyGame final : public kadoka::beam::BeamGame {
  public:
    // {
    //   責務: [children: 子を持たない],
    //   戻り値: [空],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::vector<kadoka::beam::NodeHandle> children(kadoka::beam::NodeHandle) override {
        return {};
    }

    // {
    //   責務: [probe: 静的な0を返す],
    //   戻り値: [0の非終局],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] kadoka::beam::BeamProbe probe(kadoka::beam::NodeHandle, int) override {
        return {};
    }
};

// {
//   責務: [full_width: 全幅を表す幅（子の数より十分大きい）を返す],
//   戻り値: [幅]
// }
kadoka::beam::BeamConfig full_config(int depth) {
    kadoka::beam::BeamConfig config;
    config.width = 100000;
    config.max_depth = depth;
    config.node_limit = 100000000;
    return config;
}

// {
//   責務: [test_full_width_matches_reference: 全幅の Beam Search が参照 minimax と根手ごとに一致し、枝刈りの記録が無いことを確かめる],
//   処理: [1: 根手ごとに参照 negamax の値の符号を反転して比べる] [2: 最良の根手が参照の最大と一致するかを比べる] [3: approx と未展開数が0であることを確かめる]
// }
void test_full_width_matches_reference() {
    const int depth = 4;
    SyntheticGame game(3, depth);
    const kadoka::beam::BeamResult result =
        kadoka::beam::run_beam_search(game, full_config(depth), kadoka::beam::StopCheck{});
    expect(result.stop == kadoka::beam::BeamStopReason::Completed, "full width must complete");
    expect(result.roots.size() == 3, "root count must match the branching");

    SyntheticGame reference_game(3, depth);
    std::optional<std::size_t> best;
    int best_value = 0;
    for (std::size_t r = 0; r < result.roots.size(); ++r) {
        const kadoka::beam::BeamRootReport& report = result.roots[r];
        expect(report.complete, "every root must complete at full width");
        expect(!report.approx, "full width must not prune");
        expect(report.unexpanded == 0, "full width must have no unexpanded nodes");
        const int expected = -kadoka::beam::reference_negamax(reference_game, report.handle, 1, depth - 1);
        expect(report.value == expected, "full width value must equal the reference minimax");
        if (!best || report.value > best_value) {
            best = r;
            best_value = report.value;
        }
    }
    expect(result.best_index && *result.best_index == *best, "best root must be the reference maximum");
    expect(result.best_score == best_value, "best score must equal the best root value");
}

// {
//   責務: [test_max_depth_one: 深さ1では根手の値が子の静的評価の符号反転になることを確かめる（符号の単体試験）],
//   処理: [1: 根手ごとに probe の値の符号を反転した値と比べる] [2: 子を展開しないことを確かめる]
// }
void test_sign_convention() {
    SyntheticGame game(3, 2);
    const kadoka::beam::BeamResult result =
        kadoka::beam::run_beam_search(game, full_config(1), kadoka::beam::StopCheck{});
    SyntheticGame probes(3, 2);
    for (const kadoka::beam::BeamRootReport& report : result.roots) {
        expect(report.complete, "depth 1 root must complete");
        expect(report.value == -probes.probe(report.handle, 1).score,
               "depth 1 root value must be the negated score of the child");
    }
    expect(game.children_calls == 1, "depth 1 must expand only the root");
}

// {
//   責務: [test_terminal_priority: 終局の節は子を展開せず、終局の値をそのまま使うことを確かめる],
//   処理: [1: 全幅の探索の後で、終局の節に children が呼ばれていないことを確かめる]
// }
void test_terminal_priority() {
    SyntheticGame game(3, 5);
    (void)kadoka::beam::run_beam_search(game, full_config(5), kadoka::beam::StopCheck{});
    expect(game.terminal_expansions == 0, "terminal nodes must not be expanded");
}

// {
//   責務: [test_width_one_prunes: 幅1では枝刈りが起き、未展開数と近似の記録が立つことを確かめる],
//   処理: [1: 幅1で根手の approx が立つことを確かめる] [2: 未展開数が正であることを確かめる] [3: 全幅より評価回数が少ないことを確かめる]
// }
void test_width_one_prunes() {
    SyntheticGame full_game(3, 4);
    const kadoka::beam::BeamResult full =
        kadoka::beam::run_beam_search(full_game, full_config(4), kadoka::beam::StopCheck{});

    kadoka::beam::BeamConfig narrow = full_config(4);
    narrow.width = 1;
    SyntheticGame narrow_game(3, 4);
    const kadoka::beam::BeamResult result =
        kadoka::beam::run_beam_search(narrow_game, narrow, kadoka::beam::StopCheck{});
    expect(result.stop == kadoka::beam::BeamStopReason::Completed, "width 1 must complete");
    for (const kadoka::beam::BeamRootReport& report : result.roots) {
        expect(report.complete, "width 1 root must complete");
        expect(report.approx, "width 1 must mark the root as approximate");
        expect(report.unexpanded > 0, "width 1 must leave unexpanded nodes");
    }
    expect(result.nodes < full.nodes, "width 1 must use fewer evaluations than full width");
}

// {
//   責務: [test_node_limit: 評価回数の上限で止まり、完了した根手だけを比較に使うことを確かめる],
//   処理: [1: 上限1では完了する根手が無く、手が空になることを確かめる] [2: 1つ目の根手の必要回数だけなら1つ目だけ完了することを確かめる]
// }
void test_node_limit() {
    SyntheticGame full_game(3, 3);
    const kadoka::beam::BeamResult full =
        kadoka::beam::run_beam_search(full_game, full_config(3), kadoka::beam::StopCheck{});

    kadoka::beam::BeamConfig tiny = full_config(3);
    tiny.node_limit = 1;
    SyntheticGame tiny_game(3, 3);
    const kadoka::beam::BeamResult none = kadoka::beam::run_beam_search(tiny_game, tiny, kadoka::beam::StopCheck{});
    expect(none.stop == kadoka::beam::BeamStopReason::NodeLimit, "tiny limit must stop with NodeLimit");
    expect(!none.best_index.has_value(), "no complete root must give no best move");
    expect(none.nodes <= 1, "nodes must not exceed the limit");

    kadoka::beam::BeamConfig exact = full_config(3);
    exact.node_limit = full.roots[0].nodes;
    SyntheticGame exact_game(3, 3);
    const kadoka::beam::BeamResult first = kadoka::beam::run_beam_search(exact_game, exact, kadoka::beam::StopCheck{});
    expect(first.roots[0].complete, "the first root must complete with its own node count");
    expect(first.roots[0].value == full.roots[0].value, "the first root value must match the full run");
    expect(!first.roots[1].complete, "the second root must not complete within the limit");
    expect(first.best_index && *first.best_index == 0, "only the completed root may be the best");
    expect(first.stop == kadoka::beam::BeamStopReason::NodeLimit, "the stop reason must be NodeLimit");
}

// {
//   責務: [test_cancel: 中断要求で止まり、完了していない根手を使わないことを確かめる],
//   処理: [1: 最初から中断を要求すると評価せずに止まることを確かめる] [2: 途中から中断すると Cancelled になることを確かめる]
// }
void test_cancel() {
    SyntheticGame game(3, 4);
    const kadoka::beam::BeamResult immediate = kadoka::beam::run_beam_search(game, full_config(4), [] { return true; });
    expect(immediate.stop == kadoka::beam::BeamStopReason::Cancelled, "immediate cancel must stop with Cancelled");
    expect(immediate.nodes == 0 && !immediate.best_index.has_value(), "immediate cancel must not evaluate");

    SyntheticGame later_game(3, 4);
    int checks = 0;
    const kadoka::beam::BeamResult later = kadoka::beam::run_beam_search(later_game, full_config(4), [&checks] {
        ++checks;
        return checks > 20;
    });
    expect(later.stop == kadoka::beam::BeamStopReason::Cancelled, "late cancel must stop with Cancelled");
    expect(later.nodes <= 20, "late cancel must stop soon after the request");
}

// {
//   責務: [test_determinism: 同じ入力と上限なら、根手ごとの記録と合計が同じになることを確かめる],
//   処理: [1: 同じ幅と深さで2回走らせて記録を比べる]
// }
void test_determinism() {
    kadoka::beam::BeamConfig config = full_config(4);
    config.width = 2;
    SyntheticGame first_game(3, 4);
    SyntheticGame second_game(3, 4);
    const kadoka::beam::BeamResult first = kadoka::beam::run_beam_search(first_game, config, kadoka::beam::StopCheck{});
    const kadoka::beam::BeamResult second =
        kadoka::beam::run_beam_search(second_game, config, kadoka::beam::StopCheck{});
    expect(first.nodes == second.nodes && first.best_score == second.best_score &&
               first.best_index == second.best_index,
           "same input must give the same totals");
    expect(first.roots.size() == second.roots.size(), "same input must give the same root count");
    for (std::size_t i = 0; i < first.roots.size(); ++i) {
        expect(first.roots[i].value == second.roots[i].value && first.roots[i].nodes == second.roots[i].nodes &&
                   first.roots[i].unexpanded == second.roots[i].unexpanded,
               "same input must give the same root records");
    }
}

// {
//   責務: [test_invalid_and_empty: 不正な設定の拒否と、根に子が無い時の停止理由を確かめる],
//   処理: [1: 幅0と深さ0が例外になることを確かめる] [2: 子が無い根は NoMoves になることを確かめる]
// }
void test_invalid_and_empty() {
    bool rejected_width = false;
    bool rejected_depth = false;
    SyntheticGame game(2, 2);
    try {
        kadoka::beam::BeamConfig bad;
        bad.width = 0;
        (void)kadoka::beam::run_beam_search(game, bad, kadoka::beam::StopCheck{});
    } catch (const std::invalid_argument&) {
        rejected_width = true;
    }
    try {
        kadoka::beam::BeamConfig bad;
        bad.max_depth = 0;
        (void)kadoka::beam::run_beam_search(game, bad, kadoka::beam::StopCheck{});
    } catch (const std::invalid_argument&) {
        rejected_depth = true;
    }
    expect(rejected_width, "width 0 must be rejected");
    expect(rejected_depth, "max_depth 0 must be rejected");

    EmptyGame empty;
    const kadoka::beam::BeamResult none =
        kadoka::beam::run_beam_search(empty, full_config(3), kadoka::beam::StopCheck{});
    expect(none.stop == kadoka::beam::BeamStopReason::NoMoves, "no children must stop with NoMoves");
    expect(!none.best_index.has_value(), "no children must give no best move");
}

} // namespace

// {
//   責務: [main: Beam Searchの純粋アルゴリズムの契約を検証する],
//   戻り値: [全検証成功時0、失敗時1],
//   処理: [1: 全幅と参照 minimax の一致を検証する] [2: 符号の約束を検証する] [3: 終局の優先を検証する] [4: 幅1の近似の記録を検証する]
//   [5: 評価回数の上限と中断を検証する] [6: 決定性と不正入力を検証する],
//   引数: [なし]
// }
int main() {
    try {
        test_full_width_matches_reference();
        test_sign_convention();
        test_terminal_priority();
        test_width_one_prunes();
        test_node_limit();
        test_cancel();
        test_determinism();
        test_invalid_and_empty();
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
    std::cout << "pure_beam_search_test: 8 passed\n";
    return 0;
}
