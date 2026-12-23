#include "kadoka/pure_decision_transformer/decision_transformer.hpp"

#include <cmath>
#include <cstddef>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::pure_decision_transformer::ActionCandidate;
using kadoka::pure_decision_transformer::build_conditioned_context;
using kadoka::pure_decision_transformer::compute_return_to_go;
using kadoka::pure_decision_transformer::ContextToken;
using kadoka::pure_decision_transformer::DecisionStep;
using kadoka::pure_decision_transformer::DecisionTransformerConfig;
using kadoka::pure_decision_transformer::GameResult;
using kadoka::pure_decision_transformer::kUnknownAction;
using kadoka::pure_decision_transformer::select_conditioned_action;

// 条件が偽なら例外を投げる。
void check(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// 近似比較。
bool near(double a, double b) {
    return std::fabs(a - b) < 1e-12;
}

// 手番と指し手だけを持つ手を作る。
DecisionStep make_step(int side, int action) {
    DecisionStep step;
    step.side = side;
    step.action = action;
    step.state = {static_cast<double>(action)};
    return step;
}

// 手番が 0,1,0,1 と交互の4手対局。
std::vector<DecisionStep> alternating_game() {
    return {make_step(0, 10), make_step(1, 11), make_step(0, 12), make_step(1, 13)};
}

// 勝ち・負け・引き分けの終局報酬が手番の視点で正しく入り、割引が掛かる。
void test_return_to_go_discounts_terminal_reward() {
    const auto steps = alternating_game();
    const double gamma = 0.5;
    // 手番 1 の最後の手で手番 0 が勝つ場合: 最後の手は負け（-1）。
    const auto returns = compute_return_to_go(steps, GameResult::kSide0Win, gamma);
    check(returns.size() == 4, "長さが手列と一致すること");
    check(near(returns[3], -1.0), "最後の手は手番1の視点で負け -1 であること");
    check(near(returns[2], gamma * 1.0), "手番0の視点へ符号反転して割引されること");
    check(near(returns[1], gamma * gamma * -1.0), "2手前は手番1の視点で負けになること");
    check(near(returns[0], gamma * gamma * gamma * 1.0), "最初の手は手番0の視点で勝ちになること");
}

// 引き分けは全て 0、同じ手番が続く場合は符号を変えない。
void test_return_to_go_draw_and_same_side() {
    const std::vector<DecisionStep> steps = {make_step(0, 1), make_step(0, 2), make_step(0, 3)};
    const auto returns = compute_return_to_go(steps, GameResult::kSide1Win, 0.9);
    // 手番 0 が3手続けて指す。最後の手は手番0の負け。同じ手番なので符号は変わらない。
    check(near(returns[2], -1.0), "最後の手の報酬は -1 であること");
    check(near(returns[1], 0.9 * -1.0), "同じ手番では符号を変えずに割引すること");
    check(near(returns[0], 0.81 * -1.0), "同じ手番が続いても割引が2乗されること");

    const auto draw = compute_return_to_go(alternating_game(), GameResult::kDraw, 0.9);
    for (double value : draw) {
        check(near(value, 0.0), "引き分けは全ての手が 0 であること");
    }
}

// 割引率 1 の場合は終局の符号だけが伝わる。
void test_return_to_go_gamma_one() {
    const auto returns = compute_return_to_go(alternating_game(), GameResult::kSide1Win, 1.0);
    check(near(returns[3], 1.0), "手番1の勝ちなので最後の手は +1 であること");
    check(near(returns[2], -1.0), "手番0の視点は -1 であること");
    check(near(returns[0], -1.0), "符号が交互に反転すること");
}

// 不正な入力は例外になる。
void test_return_to_go_rejects_invalid_input() {
    bool thrown = false;
    try {
        compute_return_to_go({}, GameResult::kDraw, 0.9);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    check(thrown, "空の手列は拒否すること");

    thrown = false;
    try {
        compute_return_to_go(alternating_game(), GameResult::kDraw, 1.5);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    check(thrown, "割引率が1を超えたら拒否すること");

    thrown = false;
    try {
        compute_return_to_go({make_step(2, 0)}, GameResult::kDraw, 0.9);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    check(thrown, "手番が 0 と 1 以外なら拒否すること");
}

// 文脈は末尾 context_length - 1 個の過去手と、未確定の現在手で構成される。
void test_context_keeps_recent_history_and_current_token() {
    const auto history = alternating_game();
    DecisionTransformerConfig config;
    config.context_length = 3;
    config.target_return = 1.0;
    const std::vector<double> current = {99.0};

    const std::vector<ContextToken> tokens = build_conditioned_context(history, current, config);
    check(tokens.size() == 3, "末尾2手と現在手の3 token になること");
    check(tokens[0].action == 12 && tokens[1].action == 13, "過去手は末尾から取ること");
    check(tokens[2].action == kUnknownAction, "現在手の指し手は未確定であること");
    check(tokens[2].state == current, "現在手の局面は与えた特徴量であること");
    for (const ContextToken& token : tokens) {
        check(near(token.return_to_go, 1.0), "全ての token の return-to-go は目標値であること");
    }
}

// 履歴が空でも現在手 1 個になり、文脈長 0 や次元不一致は拒否する。
void test_context_edge_cases() {
    DecisionTransformerConfig config;
    const auto tokens = build_conditioned_context({}, {0.5}, config);
    check(tokens.size() == 1, "履歴が空なら現在手だけになること");

    bool thrown = false;
    DecisionTransformerConfig zero = config;
    zero.context_length = 0;
    try {
        build_conditioned_context({}, {0.5}, zero);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    check(thrown, "文脈長 0 は拒否すること");

    thrown = false;
    try {
        build_conditioned_context(alternating_game(), {0.1, 0.2}, config);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    check(thrown, "特徴量の次元が一致しなければ拒否すること");
}

// 合法な候補のうち評価値が最大の手を選び、非合法手は選ばない。
void test_select_picks_best_legal_action() {
    const std::vector<ActionCandidate> candidates = {
        {1, 5.0, false}, // 非合法なので選ばれない
        {2, 1.0, true},
        {3, 2.5, true},
        {4, -0.5, true},
    };
    check(select_conditioned_action(candidates) == 3, "合法な最大評価の手を選ぶこと");
}

// 同点は並びで先の候補を選ぶ。
void test_select_tie_breaks_by_order() {
    const std::vector<ActionCandidate> candidates = {
        {7, 1.0, true},
        {8, 1.0, true},
    };
    check(select_conditioned_action(candidates) == 7, "同点は先の候補を選ぶこと");
}

// 合法な候補がない・評価値が非有限・ID が負なら拒否する。
void test_select_rejects_invalid_candidates() {
    bool thrown = false;
    try {
        select_conditioned_action({{1, 0.0, false}});
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    check(thrown, "合法な候補がなければ拒否すること");

    thrown = false;
    try {
        select_conditioned_action({{1, std::nan(""), true}});
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    check(thrown, "評価値が非有限なら拒否すること");

    thrown = false;
    try {
        select_conditioned_action({{-1, 0.0, true}});
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    check(thrown, "合法な指し手 ID が負なら拒否すること");
}

} // namespace

int main() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests = {
        {"return_to_go_discounts_terminal_reward", test_return_to_go_discounts_terminal_reward},
        {"return_to_go_draw_and_same_side", test_return_to_go_draw_and_same_side},
        {"return_to_go_gamma_one", test_return_to_go_gamma_one},
        {"return_to_go_rejects_invalid_input", test_return_to_go_rejects_invalid_input},
        {"context_keeps_recent_history_and_current_token", test_context_keeps_recent_history_and_current_token},
        {"context_edge_cases", test_context_edge_cases},
        {"select_picks_best_legal_action", test_select_picks_best_legal_action},
        {"select_tie_breaks_by_order", test_select_tie_breaks_by_order},
        {"select_rejects_invalid_candidates", test_select_rejects_invalid_candidates},
    };

    int failures = 0;
    for (const auto& [name, test] : tests) {
        try {
            test();
            std::cout << "ok " << name << '\n';
        } catch (const std::exception& error) {
            ++failures;
            std::cout << "FAILED " << name << ": " << error.what() << '\n';
        }
    }
    return failures == 0 ? 0 : 1;
}
