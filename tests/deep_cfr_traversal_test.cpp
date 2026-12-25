#include "kadoka/deep_cfr/external_sampling.hpp"
#include "kadoka/deep_cfr/reservoir_buffer.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::deep_cfr::AdvantageSample;
using kadoka::deep_cfr::ExternalSamplingTraversal;
using kadoka::deep_cfr::ReservoirBuffer;
using kadoka::deep_cfr::StrategySample;

/* {
  "責務": {
    "require": "Releaseでも回帰条件を評価し、失敗理由を報告する"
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
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": {
    "near": "2つの浮動小数が許容誤差内で等しいかを判定する"
  },
  "処理": [
    "差の絶対値を許容誤差と比べる"
  ],
  "引数": {
    "lhs": "比較値",
    "rhs": "比較値",
    "tolerance": "許容誤差"
  },
  "戻り値": {
    "same": "許容誤差内ならtrue"
  }
} */
bool near(const double lhs, const double rhs, const double tolerance) {
    return std::abs(lhs - rhs) <= tolerance;
}

/* {
  "責務": {
    "MatrixState": "2手の木の状態。stage 0 は P0 の手番、1 は P1 の手番、2 は終端を表す"
  },
  "フィールド": {
    "stage": "手番の段階（0,1 は手番、2 は終端）",
    "first": "P0 が選んだ手（未決定は -1）",
    "second": "P1 が選んだ手（未決定は -1）"
  }
} */
struct MatrixState {
    int stage;
    int first;
    int second;
};

/* {
  "責務": {
    "MatrixGame": "試験用の2x2の同時手番ゲーム。P1 は P0 の手を見ないため、P1 の情報集合は1つになる。ゲーム型はテスト内に閉じる"
  },
  "処理": [
    "P0 が手を選び、続いて P1 が手を選ぶと終端になる",
    "P0 の利得は行列の要素で、P1 の利得はその符号を反転したもの"
  ],
  "フィールド": {
    "payoff_": "P0 の利得の行列（行が P0 の手、列が P1 の手）"
  },
  "補足": [
    "Game の契約（State・Key・action_count・is_terminal・payoff・is_chance・chance_probabilities・apply_chance・current_player・infoset_key・legal_actions・apply_action）を満たす"
  ]
} */
class MatrixGame {
  public:
    using State = MatrixState;
    using Key = std::string;

    /* {
      "責務": {
        "MatrixGame": "利得の行列を受け取ってゲームを作る"
      },
      "引数": {
        "payoff": "P0 の利得の行列"
      },
      "戻り値": {
        "game": "作成されたゲーム"
      }
    } */
    explicit MatrixGame(const std::array<std::array<double, 2>, 2>& payoff) : payoff_(payoff) {}

    /* {"責務": "手の数を返す（両プレイヤーとも2手）", "処理": ["定数2を返す"], "引数": [], "戻り値": {"count": "手の数"}} */
    std::size_t action_count() const {
        return 2;
    }

    /* {"責務": "状態が終端かを判定する", "処理": ["stage が2かを確かめる"], "引数": {"state": "状態"}, "戻り値": {"terminal": "終端ならtrue"}} */
    bool is_terminal(const State& state) const {
        return state.stage == 2;
    }

    /* {"責務": "終端でのプレイヤーの利得を返す", "処理": ["行列から P0 の利得を引き、P1 なら符号を反転する"], "引数": {"state": "終端の状態", "player": "プレイヤー（0始まり）"}, "戻り値": {"payoff": "利得"}} */
    double payoff(const State& state, const int player) const {
        const double value = payoff_[static_cast<std::size_t>(state.first)][static_cast<std::size_t>(state.second)];
        return player == 0 ? value : -value;
    }

    /* {"責務": "この試験用ゲームに chance 手番が無いことを示す", "処理": ["常にfalseを返す"], "引数": {"state": "状態"}, "戻り値": {"chance": "chance なら true（常に false）"}} */
    bool is_chance(const State&) const {
        return false;
    }

    /* {"責務": "chance 手番が無いため呼ばれないことを保証する", "処理": ["logic_error を送出する"], "引数": {"state": "状態"}, "戻り値": [], "エラー": {"logic_error": "常に送出する"}} */
    std::vector<double> chance_probabilities(const State&) const {
        throw std::logic_error("MatrixGame: chance はありません");
    }

    /* {"責務": "chance 手番が無いため呼ばれないことを保証する", "処理": ["logic_error を送出する"], "引数": {"state": "状態", "outcome": "chance の結果"}, "戻り値": [], "エラー": {"logic_error": "常に送出する"}} */
    State apply_chance(const State&, const std::size_t) const {
        throw std::logic_error("MatrixGame: chance はありません");
    }

    /* {"責務": "状態の手番のプレイヤーを返す", "処理": ["stage をそのまま返す（0は P0、1は P1）"], "引数": {"state": "状態"}, "戻り値": {"player": "手番のプレイヤー（0始まり）"}} */
    int current_player(const State& state) const {
        return state.stage;
    }

    /* {"責務": "プレイヤーの情報集合のキーを返す。P1 は P0 の手を見ないため、P1 のキーは常に同じ", "処理": ["P0 は \"P0\"、P1 は \"P1\" を返す"], "引数": {"state": "状態", "player": "プレイヤー（0始まり）"}, "戻り値": {"key": "情報集合のキー"}} */
    Key infoset_key(const State&, const int player) const {
        return player == 0 ? "P0" : "P1";
    }

    /* {"責務": "状態の合法手を返す（両手とも合法）", "処理": ["全手を合法として返す"], "引数": {"state": "状態"}, "戻り値": {"legal": "手ごとの合法性"}} */
    std::vector<bool> legal_actions(const State&) const {
        return std::vector<bool>{true, true};
    }

    /* {"責務": "手を適用して次の状態を返す", "処理": ["P0 の手なら P1 の手番へ進め、P1 の手なら終端にする"], "引数": {"state": "状態", "action": "手"}, "戻り値": {"next": "次の状態"}} */
    State apply_action(const State& state, const std::size_t action) const {
        const int chosen = static_cast<int>(action);
        if (state.stage == 0)
            return State{1, chosen, -1};
        return State{2, state.first, chosen};
    }

  private:
    std::array<std::array<double, 2>, 2> payoff_;
};

/* {
  "責務": {
    "ChanceGame": "試験用の chance だけのゲーム。根の chance で結果を選び、結果ごとに P0 の利得が決まる"
  },
  "処理": [
    "根は chance で、結果 0 は利得 5、結果 1 は利得 -3 の終端になる"
  ],
  "フィールド": {
    "probabilities_": "chance の確率の列"
  }
} */
class ChanceGame {
  public:
    using State = int;
    using Key = std::string;

    /* {"責務": "chance の確率の列を受け取ってゲームを作る", "処理": ["確率の列を保持する"], "引数": {"probabilities": "chance の確率の列"}, "戻り値": {"game": "作成されたゲーム"}} */
    explicit ChanceGame(std::vector<double> probabilities) : probabilities_(std::move(probabilities)) {}

    /* {"責務": "手の数を返す（この試験では使わない）", "処理": ["定数2を返す"], "引数": [], "戻り値": {"count": "手の数"}} */
    std::size_t action_count() const {
        return 2;
    }

    /* {"責務": "状態が終端かを判定する（-1 は根、0 と 1 は終端）", "処理": ["状態が0以上なら終端とみなす"], "引数": {"state": "状態"}, "戻り値": {"terminal": "終端ならtrue"}} */
    bool is_terminal(const State& state) const {
        return state >= 0;
    }

    /* {"責務": "終端での P0 の利得を返す", "処理": ["結果0は5、結果1は-3を返す"], "引数": {"state": "終端の状態", "player": "プレイヤー（0始まり）"}, "戻り値": {"payoff": "利得"}} */
    double payoff(const State& state, const int) const {
        return state == 0 ? 5.0 : -3.0;
    }

    /* {"責務": "根の chance 手番かを判定する", "処理": ["状態が -1 なら chance"], "引数": {"state": "状態"}, "戻り値": {"chance": "chance ならtrue"}} */
    bool is_chance(const State& state) const {
        return state < 0;
    }

    /* {"責務": "chance の確率の列を返す", "処理": ["保持している確率の列を返す"], "引数": {"state": "状態"}, "戻り値": {"probabilities": "結果ごとの確率"}} */
    std::vector<double> chance_probabilities(const State&) const {
        return probabilities_;
    }

    /* {"責務": "chance の結果を適用して終端の状態を返す", "処理": ["結果の番号をそのまま状態にする"], "引数": {"state": "状態", "outcome": "chance の結果"}, "戻り値": {"next": "次の状態"}} */
    State apply_chance(const State&, const std::size_t outcome) const {
        return static_cast<int>(outcome);
    }

    /* {"責務": "この試験では呼ばれないことを保証する", "処理": ["logic_error を送出する"], "引数": {"state": "状態"}, "戻り値": [], "エラー": {"logic_error": "常に送出する"}} */
    int current_player(const State&) const {
        throw std::logic_error("ChanceGame: 手番のプレイヤーはありません");
    }

    /* {"責務": "この試験では呼ばれないことを保証する", "処理": ["logic_error を送出する"], "引数": {"state": "状態", "player": "プレイヤー"}, "戻り値": [], "エラー": {"logic_error": "常に送出する"}} */
    Key infoset_key(const State&, const int) const {
        throw std::logic_error("ChanceGame: 情報集合はありません");
    }

    /* {"責務": "この試験では呼ばれないことを保証する", "処理": ["logic_error を送出する"], "引数": {"state": "状態"}, "戻り値": [], "エラー": {"logic_error": "常に送出する"}} */
    std::vector<bool> legal_actions(const State&) const {
        throw std::logic_error("ChanceGame: 合法手はありません");
    }

    /* {"責務": "この試験では呼ばれないことを保証する", "処理": ["logic_error を送出する"], "引数": {"state": "状態", "action": "手"}, "戻り値": [], "エラー": {"logic_error": "常に送出する"}} */
    State apply_action(const State&, const std::size_t) const {
        throw std::logic_error("ChanceGame: 手はありません");
    }

  private:
    std::vector<double> probabilities_;
};

/* {
  "責務": {
    "CfrRun": "反復の結果として、平均方策と方策の教師の列を持つ"
  },
  "フィールド": {
    "average": "情報集合ごとの平均方策（線形 CFR の重み t）",
    "strategy_items": "方策の教師の保持内容"
  }
} */
struct CfrRun {
    std::map<std::string, std::vector<double>> average;
    std::vector<StrategySample<std::string>> strategy_items;
};

/* {
  "責務": {
    "run_tabular_cfr": "試験用の表形式の後悔で external sampling の反復を行い、平均方策を求める"
  },
  "処理": [
    "advantage の表を後悔の初期値0で作り、反復ごとに新しい教師を表へ重み t で足す",
    "表の後悔から regret matching で方策を求め、traversal を反復する",
    "方策の教師を t で重みづけして平均方策を求める"
  ],
  "引数": {
    "game": "ゲーム",
    "iterations": "反復回数",
    "seed": "乱数seed"
  },
  "戻り値": {
    "run": "平均方策と方策の教師"
  },
  "エラー": {
    "logic_error": "reservoir から教師が落ちた（容量不足）"
  }
} */
CfrRun run_tabular_cfr(const MatrixGame& game, const std::size_t iterations, const std::uint64_t seed) {
    std::map<std::string, std::vector<double>> regrets;
    const auto model = [&regrets](const std::string& key, const std::vector<bool>& legal) {
        std::vector<double>& row = regrets[key];
        if (row.empty())
            row.assign(legal.size(), 0.0);
        return row;
    };

    /* 容量は全反復の件数を超える。落ちた件数を確かめるため seen と size を比べる */
    ReservoirBuffer<AdvantageSample<std::string>> advantage(1U << 14, seed);
    ReservoirBuffer<StrategySample<std::string>> strategy(1U << 14, seed + 1);
    ExternalSamplingTraversal<MatrixGame> traversal(game, model, advantage, strategy, seed + 2);

    const MatrixState root{0, -1, -1};
    std::size_t processed = 0;
    for (std::size_t t = 1; t <= iterations; ++t) {
        traversal.run_iteration(root, t, 2);
        const auto& items = advantage.items();
        for (; processed < items.size(); ++processed) {
            const AdvantageSample<std::string>& sample = items[processed];
            std::vector<double>& row = regrets[sample.infoset];
            if (row.empty())
                row.assign(sample.legal.size(), 0.0);
            for (std::size_t action = 0; action < row.size(); ++action)
                row[action] += static_cast<double>(sample.iteration) * sample.advantages[action];
        }
    }
    if (advantage.seen() != advantage.size() || strategy.seen() != strategy.size())
        throw std::logic_error("run_tabular_cfr: reservoir の容量が不足しています");

    CfrRun run;
    run.strategy_items = strategy.items();
    std::map<std::string, std::vector<double>> weighted;
    std::map<std::string, double> total_weight;
    for (const StrategySample<std::string>& sample : run.strategy_items) {
        std::vector<double>& row = weighted[sample.infoset];
        if (row.empty())
            row.assign(sample.strategy.size(), 0.0);
        const double weight = static_cast<double>(sample.iteration);
        for (std::size_t action = 0; action < row.size(); ++action)
            row[action] += weight * sample.strategy[action];
        total_weight[sample.infoset] += weight;
    }
    for (auto& [key, row] : weighted) {
        for (double& value : row)
            value /= total_weight[key];
    }
    run.average = weighted;
    return run;
}

/* {
  "責務": {
    "test_single_decision_records_regret": "1回の traversal で、traverser の後悔と相手の方策が期待どおりに記録されることを検証する"
  },
  "処理": [
    "支配的な手（行の0）の行列で、初期の後悔が0のモデルを使う",
    "方策は一様なので、手0の価値は1、手1の価値は0、期待値は0.5になることを確かめる",
    "後悔は [0.5, -0.5] になり、相手の方策は2件記録されることを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "エラー": [
    "期待と異なれば runtime_error"
  ]
} */
void test_single_decision_records_regret() {
    const MatrixGame game({{{1.0, 1.0}, {0.0, 0.0}}});
    const auto model = [](const std::string&, const std::vector<bool>& legal) {
        return std::vector<double>(legal.size(), 0.0);
    };
    ReservoirBuffer<AdvantageSample<std::string>> advantage(16, 1);
    ReservoirBuffer<StrategySample<std::string>> strategy(16, 2);
    ExternalSamplingTraversal<MatrixGame> traversal(game, model, advantage, strategy, 3);

    const double value = traversal.traverse(MatrixState{0, -1, -1}, 0, 1);
    require(near(value, 0.5, 1e-12), "traversal: 一様方策の期待値は0.5になるべきです");
    require(advantage.size() == 1, "traversal: traverser の情報集合は1件記録されるべきです");
    const AdvantageSample<std::string>& regret = advantage.items()[0];
    require(regret.infoset == "P0", "traversal: traverser の情報集合のキーが違います");
    require(near(regret.advantages[0], 0.5, 1e-12) && near(regret.advantages[1], -0.5, 1e-12),
            "traversal: 後悔は [0.5, -0.5] になるべきです");
    require(strategy.size() == 2, "traversal: 相手の方策は手ごとに2件記録されるべきです");
    require(strategy.items()[0].infoset == "P1", "traversal: 相手の情報集合のキーが違います");
}

/* {
  "責務": {
    "test_chance_is_sampled_by_probability": "chance が確率に従って抽出され、教師が増えないことを検証する"
  },
  "処理": [
    "確率が {0, 1} なら結果1だけが選ばれ、利得は -3 になる",
    "chance は教師を追加しない"
  ],
  "引数": [],
  "戻り値": [],
  "エラー": [
    "期待と異なれば runtime_error"
  ]
} */
void test_chance_is_sampled_by_probability() {
    const ChanceGame game({0.0, 1.0});
    const auto model = [](const std::string&, const std::vector<bool>& legal) {
        return std::vector<double>(legal.size(), 0.0);
    };
    ReservoirBuffer<AdvantageSample<std::string>> advantage(4, 1);
    ReservoirBuffer<StrategySample<std::string>> strategy(4, 2);
    ExternalSamplingTraversal<ChanceGame> traversal(game, model, advantage, strategy, 3);

    const double value = traversal.traverse(-1, 0, 1);
    require(near(value, -3.0, 1e-12), "chance: 確率 {0,1} では結果1の利得 -3 になるべきです");
    require(advantage.size() == 0 && strategy.size() == 0, "chance: chance は教師を追加しないべきです");
}

/* {
  "責務": {
    "test_invalid_inputs_throw": "不正な入力（確率の合計が0、モデルの長さの不一致、空のモデル）を例外として扱うことを検証する"
  },
  "処理": [
    "確率の合計が0の chance で invalid_argument になることを確かめる",
    "モデルが合法手と長さの違う advantage を返すと invalid_argument になることを確かめる",
    "空のモデルで invalid_argument になることを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "エラー": [
    "期待と異なれば runtime_error"
  ]
} */
void test_invalid_inputs_throw() {
    ReservoirBuffer<AdvantageSample<std::string>> advantage(4, 1);
    ReservoirBuffer<StrategySample<std::string>> strategy(4, 2);

    bool thrown = false;
    try {
        const ChanceGame game({0.0, 0.0});
        const auto model = [](const std::string&, const std::vector<bool>& legal) {
            return std::vector<double>(legal.size(), 0.0);
        };
        ExternalSamplingTraversal<ChanceGame> traversal(game, model, advantage, strategy, 3);
        traversal.traverse(-1, 0, 1);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "invalid: 確率の合計が0で invalid_argument になるべきです");

    thrown = false;
    try {
        const MatrixGame game({{{1.0, 1.0}, {0.0, 0.0}}});
        const auto model = [](const std::string&, const std::vector<bool>&) {
            return std::vector<double>{0.0};
        };
        ExternalSamplingTraversal<MatrixGame> traversal(game, model, advantage, strategy, 3);
        traversal.traverse(MatrixState{0, -1, -1}, 0, 1);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "invalid: モデルの長さの不一致で invalid_argument になるべきです");

    thrown = false;
    try {
        const MatrixGame game({{{1.0, 1.0}, {0.0, 0.0}}});
        ExternalSamplingTraversal<MatrixGame> traversal(game, nullptr, advantage, strategy, 3);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "invalid: 空のモデルで invalid_argument になるべきです");
}

/* {
  "責務": {
    "test_dominant_action_is_learned": "支配的な手が反復で選ばれることを検証する"
  },
  "処理": [
    "行0が行1より常に大きい行列で500回反復する",
    "平均方策の手0の確率が0.95以上になることを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "エラー": [
    "期待と異なれば runtime_error"
  ]
} */
void test_dominant_action_is_learned() {
    const MatrixGame game({{{1.0, 1.0}, {0.0, 0.0}}});
    const CfrRun run = run_tabular_cfr(game, 500, 3);
    require(run.average.count("P0") == 1, "dominant: P0 の平均方策が無いです");
    require(run.average.at("P0")[0] >= 0.95, "dominant: 支配的な手0の平均確率が0.95以上になるべきです");
}

/* {
  "責務": {
    "test_matching_pennies_converges": "マッチング・ペニーで平均方策が一様な均衡へ近づくことを検証する"
  },
  "処理": [
    "3000回反復し、両プレイヤーの平均方策が0.5に近いことを確かめる（許容誤差0.05）"
  ],
  "引数": [],
  "戻り値": [],
  "エラー": [
    "期待と異なれば runtime_error"
  ]
} */
void test_matching_pennies_converges() {
    const MatrixGame game({{{1.0, -1.0}, {-1.0, 1.0}}});
    const CfrRun run = run_tabular_cfr(game, 3000, 11);
    for (const std::string key : {"P0", "P1"}) {
        require(run.average.count(key) == 1, "pennies: 平均方策が無いです");
        const std::vector<double>& average = run.average.at(key);
        require(near(average[0], 0.5, 0.05) && near(average[1], 0.5, 0.05),
                "pennies: 平均方策は一様な均衡の近くになるべきです");
    }
}

/* {
  "責務": {
    "test_same_seed_reproduces": "同じ seed と同じ反復なら、方策の教師と平均方策が一致することを検証する"
  },
  "処理": [
    "同じ seed で200回の反復を2回行い、教師の件数と値を比べる"
  ],
  "引数": [],
  "戻り値": [],
  "エラー": [
    "期待と異なれば runtime_error"
  ]
} */
void test_same_seed_reproduces() {
    const MatrixGame game({{{1.0, -1.0}, {-1.0, 1.0}}});
    const CfrRun first = run_tabular_cfr(game, 200, 7);
    const CfrRun second = run_tabular_cfr(game, 200, 7);
    require(first.strategy_items.size() == second.strategy_items.size(), "reproduce: 教師の件数が一致するべきです");
    for (std::size_t i = 0; i < first.strategy_items.size(); ++i) {
        require(first.strategy_items[i].strategy == second.strategy_items[i].strategy,
                "reproduce: 同じ seed では方策の教師が一致するべきです");
    }
    require(first.average == second.average, "reproduce: 同じ seed では平均方策が一致するべきです");
}

}

int main() {
    try {
        test_single_decision_records_regret();
        test_chance_is_sampled_by_probability();
        test_invalid_inputs_throw();
        test_dominant_action_is_learned();
        test_matching_pennies_converges();
        test_same_seed_reproduces();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_deep_cfr_traversal_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_deep_cfr_traversal_test passed\n";
    return 0;
}
