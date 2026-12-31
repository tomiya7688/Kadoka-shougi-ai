#include "kadoka/ai_package/experience_store.hpp"
#include "kadoka/ai_package/exploration_policy.hpp"
#include "kadoka/ai_package/position_key.hpp"
#include "kadoka/ai_package/position_learner.hpp"

#include <cmath>
#include <cstddef>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi::ai_package;

namespace {

constexpr const char* kStartSfen = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";
constexpr const char* kAfterFirstMove = "lnsgkgsnl/1r5b1/ppppppppp/9/9/2P6/PP1PPPPPP/1B5R1/LNSGKGSNL w - 2";

/*
{
  "責務": { "check": "検証条件が偽なら失敗として報告する" },
  "処理": [ "条件がfalseならstd::runtime_errorを送出する" ],
  "引数": { "condition": "検証結果" },
  "戻り値": {},
  "エラー": { "std::runtime_error": "conditionがfalse" }
}
*/
void check(bool condition) {
    if (!condition) {
        throw std::runtime_error("position-mine-learning check failed");
    }
}

/*
{
  "責務": { "expect_invalid_sfen": "不正なSFENが局面キー生成で拒否されることを確認する" },
  "処理": [ "from_sfenを呼び、std::invalid_argumentが出ることを確認する" ],
  "引数": { "sfen": "不正なSFEN" },
  "戻り値": {}
}
*/
void expect_invalid_sfen(const std::string& sfen) {
    bool rejected = false;
    try {
        (void)PositionKey::from_sfen(sfen);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected);
}

/*
{
  "責務": { "test_position_key": "持駒の正準化・手数の除外・成りや手番の差による識別を確認する" },
  "処理": [
    "手数だけが違う局面が同じキーになることを確認する",
    "持駒の並び順が違っても同じキーになることを確認する",
    "持駒差・手番差・成り差は別キーになることを確認する",
    "不正なSFENを拒否することを確認する"
  ]
}
*/
void test_position_key() {
    const PositionKey start = PositionKey::from_sfen(kStartSfen);
    check(start == PositionKey::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 99"));
    check(start.side_to_move_is_black());
    check(!PositionKey::from_sfen(kAfterFirstMove).side_to_move_is_black());

    // 持駒は先後・駒種の固定順へ並べ替えられる
    const PositionKey hands_a = PositionKey::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b 2P3pG 1");
    const PositionKey hands_b = PositionKey::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b 3pG2P 1");
    check(hands_a == hands_b);
    check(hands_a.value() == "4k4/9/9/9/9/9/9/9/4K4 b G2P3p");

    // 持駒差・手番差・成り差は別の局面
    check(hands_a != PositionKey::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b 2P3p 1"));
    check(hands_a != PositionKey::from_sfen("4k4/9/9/9/9/9/9/9/4K4 w 2P3pG 1"));
    check(PositionKey::from_sfen("4k4/9/9/9/9/9/9/9/4K+P3 b - 1") !=
          PositionKey::from_sfen("4k4/9/9/9/9/9/9/9/4KP3 b - 1"));

    // 不正なSFENは拒否する
    expect_invalid_sfen("4k4/9/9/9/9/9/9/9 b - 1");
    expect_invalid_sfen("4k4/9/9/9/9/9/9/9/4K4 x - 1");
    expect_invalid_sfen("4k4/9/9/9/9/9/9/9/4K4 b 3 1");
    expect_invalid_sfen("4k4/9/9/9/9/9/9/9/4K4 b 2");
    expect_invalid_sfen("4k4/9/9/9/9/9/9/9/4K+G3 b - 1");
    expect_invalid_sfen("4k4/9/9/9/9/9/9/9/4K4 b - x");
    expect_invalid_sfen("4k4/9/9/9/9/9/9/9/4K4 b K 1");
}

/*
{
  "責務": { "test_store_and_learner": "同一局面への到達集約・終局学習・合法手の検証・チェックポイント往復を確認する" },
  "処理": [
    "異なる経路から同じ局面へ到達した経験が1つの局面へ集約されることを確認する",
    "先手勝ちの1局で先後別の符号が付くことを確認する",
    "不正な手で統計が変わらないことを確認する",
    "保存・復元の往復と破損データの拒否を確認する"
  ]
}
*/
void test_store_and_learner() {
    ExperienceStore store;
    TabularMonteCarloLearner learner(1.0);
    check(learner.learner_id() == "tabular_monte_carlo");

    const PositionKey start = PositionKey::from_sfen(kStartSfen);
    const PositionKey after = PositionKey::from_sfen(kAfterFirstMove);
    const std::vector<std::string> start_actions{"7g7f", "2g2f"};
    const std::vector<std::string> after_actions{"2c2d", "8c8d"};

    // 先手勝ちの2手局。先手が指した局面は +1、後手番の局面は -1 になる
    Episode episode;
    episode.steps.push_back(EpisodeStep{start, start_actions, "7g7f"});
    episode.steps.push_back(EpisodeStep{after, after_actions, "2c2d"});
    episode.outcome = GameOutcome::black_win;
    learner.learn_episode(store, episode, ExperienceSource::self_play);

    check(store.learning_version() == 1);
    check(store.size() == 2);
    check(learner.value(store, start) == 1.0);
    check(learner.action_value(store, start, "7g7f") == 1.0);
    check(learner.action_value(store, start, "2g2f") == 0.0);
    check(learner.value(store, after) == -1.0);
    check(learner.action_value(store, after, "2c2d") == -1.0);

    // 同じ局面へ別の経路から到達した経験は同じ局面統計へ集約される
    const PositionKey transposed =
        PositionKey::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 9");
    Episode second;
    second.steps.push_back(EpisodeStep{transposed, start_actions, "2g2f"});
    second.outcome = GameOutcome::white_win;
    learner.learn_episode(store, second, ExperienceSource::external);
    const PositionStats* merged = store.find(start);
    check(merged != nullptr);
    check(merged->visit_count == 2);
    check(merged->self_play_visits == 1);
    check(merged->external_visits == 1);
    // 先手番の局面で後手勝ち: 2回目の到達は -1 で、平均は 0 になる
    check(learner.value(store, start) == 0.0);
    check(learner.action_value(store, start, "2g2f") == -1.0);

    // 不正な手（合法手に無い）を含む局面は統計を変えずに拒否する
    const std::string before = store.serialize();
    Episode invalid;
    invalid.steps.push_back(EpisodeStep{start, start_actions, "9z9z"});
    bool rejected = false;
    try {
        learner.learn_episode(store, invalid, ExperienceSource::self_play);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected);
    check(store.serialize() == before);

    // 未知局面は0を返す
    check(learner.value(store, PositionKey::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1")) == 0.0);

    // 保存と復元は同じバイト列を再現し、破損データは拒否する
    const std::string bytes = store.serialize();
    const ExperienceStore restored = deserialize_experience_store(bytes);
    check(restored.serialize() == bytes);
    check(restored.learning_version() == store.learning_version());

    bool truncated_rejected = false;
    try {
        (void)deserialize_experience_store(bytes.substr(0, bytes.size() - 1));
    } catch (const std::invalid_argument&) {
        truncated_rejected = true;
    }
    check(truncated_rejected);

    bool trailing_rejected = false;
    try {
        (void)deserialize_experience_store(bytes + "x");
    } catch (const std::invalid_argument&) {
        trailing_rejected = true;
    }
    check(trailing_rejected);
}

/*
{
  "責務": { "test_exploration": "合法手だけからの選択・未知局面の探索・UCBの未試行優先・固定seedの再現性を確認する" },
  "処理": [
    "期待値最大の手をexploitで選び、理由をexploitと記録する",
    "未知局面でも合法手の中から選べることを確認する",
    "UCBが未試行の手を優先し、理由をexploreと記録する",
    "同じseedのepsilon-greedyが同じ選択列を返すことを確認する"
  ]
}
*/
void test_exploration() {
    ExperienceStore store;
    TabularMonteCarloLearner learner(0.9);
    const PositionKey start = PositionKey::from_sfen(kStartSfen);
    const std::vector<std::string> actions{"7g7f", "2g2f", "5i5h"};

    Episode win;
    win.steps.push_back(EpisodeStep{start, actions, "2g2f"});
    win.outcome = GameOutcome::black_win;
    learner.learn_episode(store, win, ExperienceSource::self_play);

    // 期待値最大は2g2f。未試行の手よりも高いQを選ぶ
    ExplorationPolicy exploit(ExplorationConfig{ExplorationKind::exploit, 0.0, 0.0, 1});
    const SelectionTrace best = exploit.select(store, start, actions);
    check(best.selected_action == "2g2f");
    check(best.selection_reason == "exploit");
    check(best.candidates.size() == actions.size());
    check(best.learning_version == 1);
    check(best.visit_count == 1);

    // 未知局面では全手が同じ値なので、合法手の先頭を選ぶ
    const PositionKey unknown = PositionKey::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1");
    const std::vector<std::string> unknown_actions{"5i4h", "5i6h"};
    const SelectionTrace fresh = exploit.select(store, unknown, unknown_actions);
    check(fresh.selected_action == "5i4h");
    check(fresh.visit_count == 0);

    // UCBは未試行の手（N=0）を、負けの手より優先する
    ExperienceStore losing;
    Episode loss;
    loss.steps.push_back(EpisodeStep{start, actions, "2g2f"});
    loss.outcome = GameOutcome::white_win;
    learner.learn_episode(losing, loss, ExperienceSource::self_play);
    ExplorationPolicy ucb(ExplorationConfig{ExplorationKind::ucb, 0.0, 1.4, 1});
    const SelectionTrace explored = ucb.select(losing, start, actions);
    check(explored.selected_action == "7g7f");
    check(explored.candidates[1].visit_count == 1);
    check(explored.candidates[0].exploration_bonus > 0.0);
    check(explored.candidates[0].uncertainty == 1.0 / std::sqrt(1.0));

    // epsilon=1 では常に乱数で選ぶ。期待値最大以外が選ばれた時は explore と記録する
    ExplorationPolicy random_only(ExplorationConfig{ExplorationKind::epsilon_greedy, 1.0, 0.0, 7});
    bool saw_explore = false;
    for (int i = 0; i < 100; ++i) {
        const SelectionTrace picked = random_only.select(store, start, actions);
        const bool is_greedy = picked.selected_action == "2g2f";
        check(picked.selection_reason == (is_greedy ? "exploit" : "explore"));
        saw_explore = saw_explore || !is_greedy;
    }
    check(saw_explore);

    // 合法手を空にする、または重複させる入力は拒否する
    bool empty_rejected = false;
    try {
        (void)exploit.select(store, start, {});
    } catch (const std::invalid_argument&) {
        empty_rejected = true;
    }
    check(empty_rejected);

    // 同じseedなら同じ選択列になり、結果は必ず合法手の中にある
    ExplorationPolicy first(ExplorationConfig{ExplorationKind::epsilon_greedy, 0.5, 0.0, 42});
    ExplorationPolicy second(ExplorationConfig{ExplorationKind::epsilon_greedy, 0.5, 0.0, 42});
    for (int i = 0; i < 100; ++i) {
        const SelectionTrace a = first.select(store, start, actions);
        const SelectionTrace b = second.select(store, start, actions);
        check(a.selected_action == b.selected_action);
        check(a.selection_reason == b.selection_reason);
        bool is_legal = false;
        for (const std::string& action : actions) {
            is_legal = is_legal || action == a.selected_action;
        }
        check(is_legal);
    }
}

} // namespace

int main() {
    try {
        test_position_key();
        test_store_and_learner();
        test_exploration();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    return 0;
}
