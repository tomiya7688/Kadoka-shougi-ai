#include "kadoka/anytime_policy/anytime_policy.hpp"

#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::anytime_policy::BestKnown;
using kadoka::anytime_policy::default_schedule;
using kadoka::anytime_policy::plan_caps;
using kadoka::anytime_policy::run_anytime;
using kadoka::anytime_policy::should_replace;
using kadoka::anytime_policy::StageOutcome;
using kadoka::anytime_policy::StageSpec;
using kadoka::anytime_policy::validate_schedule;

/* {
  "責務": {
    "require": "Releaseでも条件を評価し、失敗理由を報告する"
  },
  "処理": [
    "条件が偽なら例外を送出する"
  ],
  "引数": {
    "condition": "期待条件",
    "message": "失敗理由"
  },
  "戻り値": [],
  "エラー": [
    "期待条件が偽ならruntime_error"
  ]
} */
void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {
  "責務": {
    "expect_invalid": "関数が invalid_argument を送出することを確かめる"
  },
  "処理": [
    "呼び出しが invalid_argument を送出しなければ例外を送出する"
  ],
  "引数": {
    "call": "検査する呼び出し",
    "message": "失敗理由"
  },
  "戻り値": [],
  "エラー": [
    "例外が送出されない、または別の例外なら runtime_error"
  ]
} */
template <typename F> void expect_invalid(F call, const std::string& message) {
    try {
        call();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": {
    "test_default_schedule": "既定の段階が検証を通り、上限が10倍刻みであることを確かめる"
  },
  "処理": [
    "既定の段階を検証する",
    "上限の列が 1000、10000、100000、1000000 であることを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "エラー": [
    "条件が偽なら runtime_error"
  ]
} */
void test_default_schedule() {
    const auto stages = default_schedule();
    validate_schedule(stages);
    require(stages.size() == 4, "既定の段階は4つ");
    require(stages[0].node_limit == 1000, "最初の段階は1000ノード");
    require(stages[1].node_limit == 10000, "次の段階は10000ノード");
    require(stages[2].node_limit == 100000, "3番目の段階は100000ノード");
    require(stages[3].node_limit == 1000000, "最後の段階は1000000ノード");
}

/* {
  "責務": {
    "test_validate_schedule": "不正な段階の列を拒否し、正しい列を受け入れることを確かめる"
  },
  "処理": [
    "空、名前が空、上限0、上限が単調増加でない列を拒否する",
    "上限が厳密に増える列を受け入れる"
  ],
  "引数": [],
  "戻り値": [],
  "エラー": [
    "条件が偽なら runtime_error"
  ]
} */
void test_validate_schedule() {
    const std::vector<StageSpec> empty;
    expect_invalid([&] { validate_schedule(empty); }, "空の段階を拒否する");
    const std::vector<StageSpec> no_name{{"", 10}};
    expect_invalid([&] { validate_schedule(no_name); }, "名前が空を拒否する");
    const std::vector<StageSpec> zero{{"a", 0}};
    expect_invalid([&] { validate_schedule(zero); }, "上限0を拒否する");
    const std::vector<StageSpec> flat{{"a", 10}, {"b", 10}};
    expect_invalid([&] { validate_schedule(flat); }, "同じ上限を拒否する");
    const std::vector<StageSpec> down{{"a", 100}, {"b", 10}};
    expect_invalid([&] { validate_schedule(down); }, "減少する上限を拒否する");
    const std::vector<StageSpec> ok{{"a", 10}, {"b", 100}};
    validate_schedule(ok);
}

/* {
  "責務": {
    "test_plan_caps": "総予算の割り振りが、段階の上限と残り予算の小さい方になることを確かめる"
  },
  "処理": [
    "予算0では計画が空になることを確かめる",
    "予算が途中で尽きる場合、最後の段階の上限が残りになることを確かめる",
    "予算が十分な場合、全段階の上限が使われることを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "エラー": [
    "条件が偽なら runtime_error"
  ]
} */
void test_plan_caps() {
    const auto stages = default_schedule();
    require(plan_caps(stages, 0).empty(), "予算0の計画は空");

    const auto partial = plan_caps(stages, 5000);
    require(partial.size() == 2, "5000では2段階");
    require(partial[0].stage == 0 && partial[0].cap == 1000, "1段階目は1000");
    require(partial[1].stage == 1 && partial[1].cap == 4000, "2段階目は残り4000");

    const auto full = plan_caps(stages, 10000000);
    require(full.size() == 4, "十分な予算では4段階");
    require(full[3].cap == 1000000, "最後の段階は上限いっぱい");
}

/* {
  "責務": {
    "test_should_replace": "採用規則（完了を先、段階を後に比べる）を確かめる"
  },
  "処理": [
    "完了した浅い段階の結果が、打ち切られた深い段階の結果で置き換わらないことを確かめる",
    "完了した深い段階の結果が、浅い段階の結果を置き換えることを確かめる",
    "同じ段階の結果では置き換えないことを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "エラー": [
    "条件が偽なら runtime_error"
  ]
} */
void test_should_replace() {
    const BestKnown done_shallow{0, true, "a", 0.0};
    const BestKnown cut_shallow{0, false, "a", 0.0};
    require(!should_replace(done_shallow, 2, false), "打ち切りの深い段階は完了済みを置き換えない");
    require(should_replace(done_shallow, 1, true), "完了した深い段階は浅い完了を置き換える");
    require(!should_replace(done_shallow, 0, true), "同じ段階では置き換えない");
    require(should_replace(cut_shallow, 1, false), "打ち切りでも深い段階は浅い打ち切りを置き換える");
    require(should_replace(cut_shallow, 0, true), "完了した結果は打ち切りを置き換える");
}

/* {
  "責務": {
    "test_run_monotone": "段階ごとに完了し深くなるほど良い手になる場合、最後の段階の手が採用され、入れ替わりが数えられることを確かめる"
  },
  "処理": [
    "全段階が完了する探索を与え、使用量と記録を確かめる",
    "採用手が3段階とも異なるため、入れ替わりが2回になることを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "エラー": [
    "条件が偽なら runtime_error"
  ]
} */
void test_run_monotone() {
    const std::vector<StageSpec> stages{{"a", 10}, {"b", 100}, {"c", 1000}};
    const auto run = run_anytime(stages, 5000, [](std::size_t stage, std::uint64_t cap) {
        // 段階ごとに異なる手を返し、上限いっぱいまで使って完了する。
        return std::optional<StageOutcome>(
            StageOutcome{"m" + std::to_string(stage), static_cast<double>(stage), cap, true});
    });
    require(run.best.has_value(), "結果がある");
    require(run.best->stage == 2 && run.best->move == "m2", "最後の段階の手が採用される");
    require(run.trace.size() == 3, "3段階の記録");
    require(run.flips == 2, "採用手の入れ替わりは2回");
    require(run.nodes_used == 1110, "使用量は 10 + 100 + 1000");
    for (const auto& entry : run.trace) {
        require(entry.adopted, "完了した各段階は採用される");
    }
}

/* {
  "責務": {
    "test_run_truncated_stage_not_adopted": "上限で打ち切られた深い段階の結果が、完了済みの浅い段階の結果を置き換えないことを確かめる"
  },
  "処理": [
    "1段階目は早く完了し、2段階目は上限いっぱいで打ち切られる探索を与える",
    "2段階目の結果は採用されず、入れ替わりが0回であることを確かめる",
    "早く終わった余りが2段階目の上限に回ることを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "エラー": [
    "条件が偽なら runtime_error"
  ]
} */
void test_run_truncated_stage_not_adopted() {
    const auto stages = default_schedule();
    std::vector<std::uint64_t> caps;
    const auto run = run_anytime(stages, 5000, [&](std::size_t stage, std::uint64_t cap) {
        caps.push_back(cap);
        if (stage == 0) {
            return std::optional<StageOutcome>(StageOutcome{"done", 1.0, 200, true});
        }
        return std::optional<StageOutcome>(StageOutcome{"cut", 9.0, cap, false});
    });
    require(caps.size() == 2, "予算内で2段階");
    require(caps[0] == 1000, "1段階目の上限は1000");
    require(caps[1] == 4800, "1段階目の使用200を引いた残り4800が2段階目の上限になる");
    require(run.best.has_value() && run.best->move == "done", "完了した結果が採用される");
    require(run.best->stage == 0, "採用は1段階目");
    require(!run.trace[1].adopted, "打ち切りの結果は採用されない");
    require(run.flips == 0, "入れ替わりは0回");
    require(run.nodes_used == 200 + 4800, "使用量は実際の合計");
}

/* {
  "責務": {
    "test_run_stops_on_missing_result": "結果を出せない段階で実行が止まり、以降の段階が呼ばれないことを確かめる"
  },
  "処理": [
    "2段階目が nullopt を返す探索を与え、3段階目が呼ばれないことを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "エラー": [
    "条件が偽なら runtime_error"
  ]
} */
void test_run_stops_on_missing_result() {
    const auto stages = default_schedule();
    int calls = 0;
    const auto run = run_anytime(stages, 1000000, [&](std::size_t stage, std::uint64_t cap) {
        ++calls;
        if (stage == 1) {
            return std::optional<StageOutcome>();
        }
        return std::optional<StageOutcome>(StageOutcome{"x", 0.0, cap, true});
    });
    require(calls == 2, "3段階目は呼ばれない");
    require(run.trace.size() == 1, "記録は1段階のみ");
    require(run.best.has_value() && run.best->stage == 0, "1段階目の結果が残る");
}

/* {
  "責務": {
    "test_run_rejects_bad_result": "探索結果の不正（上限超過、評価値が非有限、手が空）を拒否することを確かめる"
  },
  "処理": [
    "上限を超える使用量、NaN の評価値、空の手をそれぞれ与え、invalid_argument になることを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "エラー": [
    "条件が偽なら runtime_error"
  ]
} */
void test_run_rejects_bad_result() {
    const std::vector<StageSpec> stages{{"a", 10}};
    expect_invalid(
        [&] {
            run_anytime(stages, 10, [](std::size_t, std::uint64_t cap) {
                return std::optional<StageOutcome>(StageOutcome{"m", 0.0, cap + 1, true});
            });
        },
        "上限超過を拒否する");
    expect_invalid(
        [&] {
            run_anytime(stages, 10, [](std::size_t, std::uint64_t cap) {
                return std::optional<StageOutcome>(
                    StageOutcome{"m", std::numeric_limits<double>::quiet_NaN(), cap, true});
            });
        },
        "NaN の評価値を拒否する");
    expect_invalid(
        [&] {
            run_anytime(stages, 10, [](std::size_t, std::uint64_t cap) {
                return std::optional<StageOutcome>(StageOutcome{"", 0.0, cap, true});
            });
        },
        "空の手を拒否する");
}

/* {
  "責務": {
    "test_zero_budget": "総予算0では探索が呼ばれず、結果が空になることを確かめる"
  },
  "処理": [
    "予算0で実行し、探索が呼ばれないことを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "エラー": [
    "条件が偽なら runtime_error"
  ]
} */
void test_zero_budget() {
    const auto stages = default_schedule();
    bool called = false;
    const auto run = run_anytime(stages, 0, [&](std::size_t, std::uint64_t) {
        called = true;
        return std::optional<StageOutcome>();
    });
    require(!called, "予算0では探索を呼ばない");
    require(!run.best.has_value() && run.trace.empty(), "結果は空");
}

} // namespace

int main() {
    try {
        test_default_schedule();
        test_validate_schedule();
        test_plan_caps();
        test_should_replace();
        test_run_monotone();
        test_run_truncated_stage_not_adopted();
        test_run_stops_on_missing_result();
        test_run_rejects_bad_result();
        test_zero_budget();
    } catch (const std::exception& error) {
        std::cerr << "anytime_policy_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "anytime_policy_test passed\n";
    return 0;
}
