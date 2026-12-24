/* {
  "責務": {"latent_jepa_root_choice_test": "根手の選択（平均最大・同点・合法fallback・不正入力）と探索の停止判定（取消・ノード数・時間）を検証する"},
  "依存": ["kadoka_shogi_latent_jepa_root_choice"]
} */

#include "kadoka/latent_jepa/jepa_root_choice.hpp"

#include <cstddef>
#include <cstdio>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::latent_jepa::choose_root_move;
using kadoka::latent_jepa::decide_stop;
using kadoka::latent_jepa::RootMoveTally;
using kadoka::latent_jepa::StopReason;

int failures = 0;

/* 条件が偽なら失敗を数えて表示する */
void expect(bool condition, const std::string& message) {
    if (!condition) {
        ++failures;
        std::printf("FAIL: %s\n", message.c_str());
    }
}

/* 例外を投げることを検査する（投げなければ失敗） */
template <typename Fn> void expect_invalid(Fn fn, const std::string& message) {
    try {
        fn();
        expect(false, message + "（例外が投げられなかった）");
    } catch (const std::invalid_argument&) {
    }
}

/* 試験用の集計を作る */
RootMoveTally tally(std::size_t completed, double reward_sum) {
    RootMoveTally t;
    t.completed = completed;
    t.reward_sum = reward_sum;
    return t;
}

/* 平均が最大の手を選ぶ（件数が多くても平均で比べる） */
void check_best_mean() {
    // 手1は平均 0.5（2件）、手2は平均 0.9（1件）、手0は平均 0.1（10件）
    const std::vector<RootMoveTally> tallies = {tally(10, 1.0), tally(2, 1.0), tally(1, 0.9)};
    expect(choose_root_move(tallies) == 2, "平均最大の手（件数の多い手ではない）を選ぶ");
}

/* 未完了の手（completed = 0）は選ばない */
void check_skips_untried() {
    const std::vector<RootMoveTally> tallies = {tally(0, 0.0), tally(1, -0.2), tally(0, 0.0)};
    expect(choose_root_move(tallies) == 1, "未完了の手を選ばず、完了した手から選ぶ");
}

/* 同点は添字の小さい手を選ぶ */
void check_tie_first() {
    const std::vector<RootMoveTally> tallies = {tally(0, 0.0), tally(2, 1.0), tally(4, 2.0), tally(1, 0.5)};
    expect(choose_root_move(tallies) == 1, "同点は合法手列の先頭側を選ぶ");
}

/* 評価が1つも完了しなければ合法手の先頭（添字 0）を返す */
void check_legal_fallback() {
    const std::vector<RootMoveTally> tallies = {tally(0, 0.0), tally(0, 0.0)};
    expect(choose_root_move(tallies) == 0, "完了が無ければ合法手の先頭を返す（合法fallback）");
    const std::vector<RootMoveTally> single = {tally(0, 0.0)};
    expect(choose_root_move(single) == 0, "合法手が1つでも先頭を返す");
}

/* 不正入力（空・有限でない報酬）は例外 */
void check_invalid_inputs() {
    expect_invalid([] { (void)choose_root_move({}); }, "空の集計を拒否する");
    expect_invalid([] { (void)choose_root_move({tally(1, std::numeric_limits<double>::quiet_NaN())}); },
                   "NaN の報酬を拒否する");
    expect_invalid([] { (void)choose_root_move({tally(1, std::numeric_limits<double>::infinity())}); },
                   "無限大の報酬を拒否する");
}

/* 取消は他の条件より優先する */
void check_cancel_priority() {
    expect(decide_stop(10, 5, 1000, 10, true) == StopReason::cancel, "取消は最優先で cancel を返す");
    expect(decide_stop(0, 5, 0, std::nullopt, true) == StopReason::cancel, "取消は時間が無くても cancel");
}

/* ノード数の上限に達したら止める（上限ちょうどで止まる） */
void check_node_budget() {
    expect(decide_stop(255, 256, 0, std::nullopt, false) == StopReason::none, "上限未満は続行");
    expect(decide_stop(256, 256, 0, std::nullopt, false) == StopReason::node_budget, "上限ちょうどで node_budget");
    expect(decide_stop(300, 256, 0, std::nullopt, false) == StopReason::node_budget, "上限超過で node_budget");
}

/* 時間の上限は指定された時だけ効く */
void check_time_limit() {
    expect(decide_stop(0, 100, 99, 100, false) == StopReason::none, "時間上限未満は続行");
    expect(decide_stop(0, 100, 100, 100, false) == StopReason::time_limit, "時間上限ちょうどで time_limit");
    expect(decide_stop(0, 100, 1000000, std::nullopt, false) == StopReason::none,
           "時間上限が未指定なら時間では止めない");
}

/* ノード数と時間が同時に満たされたらノード数を優先する */
void check_order_node_before_time() {
    expect(decide_stop(100, 100, 100, 100, false) == StopReason::node_budget,
           "ノード数と時間が同時ならノード数の理由を返す");
}

/* node_budget が 0 は例外 */
void check_zero_budget() {
    expect_invalid([] { (void)decide_stop(0, 0, 0, std::nullopt, false); }, "node_budget = 0 を拒否する");
}

} // namespace

int main() {
    check_best_mean();
    check_skips_untried();
    check_tie_first();
    check_legal_fallback();
    check_invalid_inputs();
    check_cancel_priority();
    check_node_budget();
    check_time_limit();
    check_order_node_before_time();
    check_zero_budget();

    if (failures != 0) {
        std::printf("latent_jepa_root_choice_test: %d 件失敗\n", failures);
        return 1;
    }
    std::printf("latent_jepa_root_choice_test: すべて成功\n");
    return 0;
}
