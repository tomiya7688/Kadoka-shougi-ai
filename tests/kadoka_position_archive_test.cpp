#include "kadoka/archive/position_archive.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::archive::ArchiveEntry;
using kadoka::archive::BranchRolloutPort;
using kadoka::archive::make_summary_key;
using kadoka::archive::PositionArchive;
using kadoka::archive::PositionObservation;
using kadoka::archive::PositionObservationSource;
using kadoka::archive::PositionSummary;
using kadoka::archive::SampleOrigin;

/* {
  "責務": {"require": "Releaseでも条件を評価し、失敗理由を報告する"},
  "処理": ["1: 条件が偽なら例外を送出する"],
  "引数": {"condition": "期待条件", "message": "失敗理由"},
  "戻り値": {},
  "エラー": {"runtime_error": "期待条件が偽の場合"}
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": {"expect_invalid": "処理が invalid_argument で拒否されることを確認する"},
  "処理": ["1: 処理を実行する", "2: invalid_argument が送出されることを確認する"],
  "引数": {"action": "検査する処理", "message": "失敗理由"},
  "戻り値": {},
  "エラー": {"runtime_error": "拒否されない場合"}
} */
template <typename Action> void expect_invalid(const Action& action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": {"summary": "テスト用の局面要約を作る"},
  "処理": ["1: 4つの区分を設定する"],
  "引数": {"ply": "手数区分", "material": "駒得区分", "king": "玉危険区分", "hand": "持ち駒区分"},
  "戻り値": {"summary": "局面要約"}
} */
PositionSummary summary(const int ply, const int material, const int king, const int hand) {
    PositionSummary value;
    value.ply_bucket = ply;
    value.material_bucket = material;
    value.king_danger_bucket = king;
    value.hand_bucket = hand;
    return value;
}

/* {
  "責務": {"observation": "テスト用の到達観測を作る"},
  "処理": ["1: 要約・難しさ・出所を設定する"],
  "引数": {"s": "局面要約", "difficulty": "難しさ", "sample": "サンプルID"},
  "戻り値": {"observation": "到達観測"}
} */
PositionObservation observation(const PositionSummary& s, const double difficulty, const std::string& sample) {
    PositionObservation value;
    value.summary = s;
    value.difficulty = difficulty;
    value.origin = SampleOrigin{"dataset-a", sample};
    return value;
}

/* {
  "責務": {"test_summary_key": "要約キーの書式と非負区分の検査を検証する"},
  "処理": ["1: 固定書式の文字列を比べる", "2: 負の区分が拒否されることを確認する"],
  "引数": {},
  "戻り値": {}
} */
void test_summary_key() {
    require(make_summary_key(summary(3, 1, 0, 2)) == "p3-m1-k0-h2", "summary key format");
    require(make_summary_key(summary(3, 1, 0, 2)) == make_summary_key(summary(3, 1, 0, 2)),
            "same summary must give the same key");
    require(make_summary_key(summary(3, 1, 0, 2)) != make_summary_key(summary(3, 1, 0, 3)),
            "different summary must give a different key");
    expect_invalid([] { make_summary_key(summary(-1, 0, 0, 0)); }, "negative ply bucket must be rejected");
    expect_invalid([] { make_summary_key(summary(0, 0, 0, -1)); }, "negative hand bucket must be rejected");
}

/* {
  "責務": {"test_reach_aggregation": "到達回数・難しさの最大値・初回出所の集計を検証する"},
  "処理": ["1: 同じキーへ複数回到達させる", "2: 回数・最大難しさ・出所を比べる"],
  "引数": {},
  "戻り値": {}
} */
void test_reach_aggregation() {
    PositionArchive archive;
    const PositionSummary s = summary(1, 0, 0, 0);
    archive.observe(observation(s, 0.2, "first"));
    archive.observe(observation(s, 0.7, "second"));
    archive.observe(observation(s, 0.4, "third"));

    const ArchiveEntry& entry = archive.find(make_summary_key(s));
    require(entry.reach_count == 3, "reach count must be 3");
    require(entry.difficulty == 0.7, "difficulty must keep the maximum");
    require(entry.origin.sample_id == "first", "origin must be the first sample that reached the key");
    require(archive.size() == 1, "one key must yield one entry");
    require(entry.explored_count == 0, "new entry must be unexplored");
}

/* {
  "責務": {"test_novelty_and_priority": "珍しさ・優先度の式と探索回数による割り引きを検証する"},
  "処理": ["1: 到達回数が増えると珍しさが下がることを確認する", "2: 優先度の式を確認する", "3: 探索後に優先度が下がることを確認する"],
  "引数": {},
  "戻り値": {}
} */
void test_novelty_and_priority() {
    PositionArchive archive;
    const PositionSummary once = summary(1, 0, 0, 0);
    const PositionSummary four = summary(2, 0, 0, 0);
    archive.observe(observation(once, 0.5, "a"));
    for (int i = 0; i < 4; ++i)
        archive.observe(observation(four, 0.5, "b"));

    const std::string once_key = make_summary_key(once);
    const std::string four_key = make_summary_key(four);
    require(std::abs(archive.novelty(once_key) - 1.0) < 1e-12, "novelty of one reach must be 1");
    require(std::abs(archive.novelty(four_key) - 0.5) < 1e-12, "novelty of four reaches must be 1/2");
    require(std::abs(archive.priority(once_key) - 0.5) < 1e-12, "priority = difficulty * novelty");

    archive.mark_explored(once_key);
    require(std::abs(archive.priority(once_key) - 0.25) < 1e-12, "explored once must halve the priority");
    require(archive.find(once_key).explored_count == 1, "explored count must be 1");
}

/* {
  "責務": {"test_frontier_selection": "優先度順・同点のキー昇順・limit・未探索の選択を検証する"},
  "処理": ["1: 優先度の異なる3キーを用意する", "2: 順位と同点の並びを比べる", "3: 探索済みを除いた未探索の選択を比べる"],
  "引数": {},
  "戻り値": {}
} */
void test_frontier_selection() {
    PositionArchive archive;
    const PositionSummary high = summary(9, 9, 9, 9);
    const PositionSummary tie_a = summary(0, 0, 0, 1);
    const PositionSummary tie_b = summary(0, 0, 0, 2);
    archive.observe(observation(high, 0.9, "h"));
    archive.observe(observation(tie_b, 0.3, "b"));
    archive.observe(observation(tie_a, 0.3, "a"));

    const std::string high_key = make_summary_key(high);
    const std::string a_key = make_summary_key(tie_a);
    const std::string b_key = make_summary_key(tie_b);

    const std::vector<std::string> ranked = archive.select_frontier(10);
    require(ranked.size() == 3, "all three keys must be selected");
    require(ranked[0] == high_key, "highest priority must come first");
    require(ranked[1] == a_key && ranked[2] == b_key, "ties must be ordered by key ascending");
    require(archive.select_frontier(1) == std::vector<std::string>{high_key}, "limit must cap the result");
    require(archive.select_frontier(0).empty(), "limit 0 must return nothing");

    archive.mark_explored(high_key);
    const std::vector<std::string> unexplored = archive.select_unexplored(10);
    require(unexplored.size() == 2, "explored key must be excluded from the unexplored selection");
    require(unexplored[0] == a_key && unexplored[1] == b_key, "unexplored selection must keep the order");
    require(std::abs(archive.priority(high_key) - 0.45) < 1e-12, "explored key priority must be discounted");
}

/* {
  "責務": {"test_observation_order": "観測の順序が変わっても集計と順位が同じになることを検証する"},
  "処理": ["1: 同じ観測を逆順で集計する", "2: 集計値と順位を比べる"],
  "引数": {},
  "戻り値": {}
} */
void test_observation_order() {
    const std::vector<PositionObservation> forward = {
        observation(summary(1, 1, 0, 0), 0.4, "x"),
        observation(summary(2, 0, 1, 0), 0.8, "y"),
        observation(summary(1, 1, 0, 0), 0.6, "z"),
    };
    std::vector<PositionObservation> backward(forward.rbegin(), forward.rend());

    PositionArchive first;
    PositionArchive second;
    first.observe_all(forward);
    second.observe_all(backward);

    require(first.size() == second.size(), "key counts must match");
    const std::string key = make_summary_key(summary(1, 1, 0, 0));
    require(first.find(key).reach_count == second.find(key).reach_count, "reach counts must match");
    require(first.find(key).difficulty == second.find(key).difficulty, "difficulties must match");
    require(first.select_frontier(10) == second.select_frontier(10), "rankings must match");
}

/* {
  "責務": {"test_invalid_input": "不正な出所・難しさ・区分を拒否し、項目を増やさないことを検証する"},
  "処理": ["1: 空の出所・非有限・範囲外の難しさ・負の区分を与える", "2: invalid_argument と項目数の不変を確認する"],
  "引数": {},
  "戻り値": {}
} */
void test_invalid_input() {
    PositionArchive archive;
    const PositionSummary s = summary(0, 0, 0, 0);

    PositionObservation empty_origin = observation(s, 0.1, "");
    expect_invalid([&] { archive.observe(empty_origin); }, "empty sample id must be rejected");

    PositionObservation nan_difficulty = observation(s, std::numeric_limits<double>::quiet_NaN(), "n");
    expect_invalid([&] { archive.observe(nan_difficulty); }, "NaN difficulty must be rejected");

    PositionObservation over_difficulty = observation(s, 1.5, "o");
    expect_invalid([&] { archive.observe(over_difficulty); }, "difficulty above 1 must be rejected");

    PositionObservation negative_bucket = observation(summary(-1, 0, 0, 0), 0.1, "g");
    expect_invalid([&] { archive.observe(negative_bucket); }, "negative bucket must be rejected");

    require(archive.size() == 0, "rejected observations must not create entries");
}

/* {
  "責務": {"test_unknown_key": "未登録キーへの参照と探索記録が out_of_range になることを検証する"},
  "処理": ["1: 未登録キーで find・novelty・mark_explored を呼ぶ", "2: out_of_range を確認する"],
  "引数": {},
  "戻り値": {}
} */
void test_unknown_key() {
    PositionArchive archive;
    bool found_missing = false;
    try {
        archive.find("missing");
    } catch (const std::out_of_range&) {
        found_missing = true;
    }
    require(found_missing, "find of an unknown key must throw out_of_range");

    bool novelty_missing = false;
    try {
        archive.novelty("missing");
    } catch (const std::out_of_range&) {
        novelty_missing = true;
    }
    require(novelty_missing, "novelty of an unknown key must throw out_of_range");

    bool mark_missing = false;
    try {
        archive.mark_explored("missing");
    } catch (const std::out_of_range&) {
        mark_missing = true;
    }
    require(mark_missing, "mark_explored of an unknown key must throw out_of_range");
}

// 観測の読み出しと派生の口を、テスト用の派生実装で結び付ける
class FixedSource final : public PositionObservationSource {
  public:
    explicit FixedSource(std::vector<PositionObservation> values) : values_(std::move(values)) {}
    std::vector<PositionObservation> read_observations() override {
        return values_;
    }

  private:
    std::vector<PositionObservation> values_;
};

class CountingRollout final : public BranchRolloutPort {
  public:
    std::size_t rollout(const ArchiveEntry& entry, const std::size_t branch_count) override {
        last_key = entry.key;
        total += branch_count;
        return branch_count;
    }

    std::string last_key;
    std::size_t total = 0;
};

/* {
  "責務": {"test_port_contract": "読み出し口の観測を集計し、派生口へ選ばれたキーを渡せることを検証する"},
  "処理": ["1: 派生の口を通じて読み出した観測を集計する", "2: 選んだキーを派生口へ渡す"],
  "引数": {},
  "戻り値": {}
} */
void test_port_contract() {
    FixedSource source({observation(summary(4, 0, 0, 0), 0.6, "p")});
    PositionArchive archive;
    archive.observe_all(source.read_observations());
    require(archive.size() == 1, "observations from the source must be aggregated");

    CountingRollout rollout;
    BranchRolloutPort& port = rollout;
    for (const std::string& key : archive.select_frontier(1))
        require(port.rollout(archive.find(key), 3) == 3, "rollout must report the produced count");
    require(rollout.last_key == make_summary_key(summary(4, 0, 0, 0)), "rollout must receive the selected key");
    require(rollout.total == 3, "rollout branch count must be passed through");
}

} // namespace

int main() {
    try {
        test_summary_key();
        test_reach_aggregation();
        test_novelty_and_priority();
        test_frontier_selection();
        test_observation_order();
        test_invalid_input();
        test_unknown_key();
        test_port_contract();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_position_archive_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_position_archive_test passed\n";
    return 0;
}
