#include "kadoka/minimax_regret/benchmark.hpp"
#include "kadoka/minimax_regret/core_adapter.hpp"
#include "kadoka/minimax_regret/minimax_regret.hpp"
#include "kadoka/minimax_regret/pure_registry.hpp"
#include "kadoka/minimax_regret/regret_predictor.hpp"
#include "kadoka/minimax_regret/scenario_generator.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/terminal.hpp"

#include <cmath>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::minimax_regret::BenchmarkCase;
using kadoka::minimax_regret::BenchmarkOptions;
using kadoka::minimax_regret::BenchmarkReport;
using kadoka::minimax_regret::build_core_regret_matrix;
using kadoka::minimax_regret::CoreRegretProblem;
using kadoka::minimax_regret::OpponentFactor;
using kadoka::minimax_regret::OpponentPolicy;
using kadoka::minimax_regret::PositionEvaluator;
using kadoka::minimax_regret::RegretMatrix;
using kadoka::minimax_regret::RegretPredictor;
using kadoka::minimax_regret::RegretSample;
using kadoka::minimax_regret::Scenario;
using kadoka::minimax_regret::ScenarioCombo;
using kadoka::minimax_regret::ScenarioFactor;
using kadoka::minimax_regret::ScenarioGenerator;

/* {
  "責務": {
    "require": "回帰条件を評価し、偽なら失敗理由を報告する"
  },
  "処理": [
    "条件が偽なら例外を送出する"
  ],
  "引数": {
    "condition": "期待条件",
    "message": "失敗理由"
  },
  "戻り値": [],
  "副作用": [],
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
    "rhs": "比較値"
  },
  "戻り値": {
    "same": "許容誤差内ならtrue"
  },
  "副作用": [],
  "エラー": [
    "なし"
  ]
} */
bool near(const double lhs, const double rhs) {
    return std::abs(lhs - rhs) < 1e-6;
}

/* {
  "責務": {
    "constant_evaluator": "全ての局面に同じ評価値を返す評価器を作る"
  },
  "処理": [
    "評価値を値として束縛した関数を返す"
  ],
  "引数": {
    "value": "返す評価値"
  },
  "戻り値": {
    "evaluate": "評価の差し替え口"
  },
  "副作用": [],
  "エラー": [
    "なし"
  ]
} */
PositionEvaluator constant_evaluator(const double value) {
    return [value](const kadoka::shogi::Position&, std::size_t) { return value; };
}

/* {
  "責務": {
    "sfen_evaluator": "局面の SFEN の文字コードの和から、決まった評価値を返す評価器を作る（評価器ごとにずらす）"
  },
  "処理": [
    "SFEN の文字コードを足す",
    "101 で割った余りに評価器の添字を加えて返す"
  ],
  "引数": [],
  "戻り値": {
    "evaluate": "評価の差し替え口"
  },
  "副作用": [],
  "エラー": [
    "なし"
  ]
} */
PositionEvaluator sfen_evaluator() {
    return [](const kadoka::shogi::Position& leaf, std::size_t evaluator_index) {
        long sum = 0;
        for (const char ch : leaf.to_sfen())
            sum += static_cast<unsigned char>(ch);
        return static_cast<double>(sum % 101) + 0.5 * static_cast<double>(evaluator_index);
    };
}

/* {
  "責務": {
    "expect_throw": "関数が指定の例外を送出することを確かめる"
  },
  "処理": [
    "関数を呼ぶ",
    "例外が送出されれば true を返す"
  ],
  "引数": {
    "action": "試す処理"
  },
  "戻り値": {
    "thrown": "例外が送出されたなら true"
  },
  "副作用": [],
  "エラー": [
    "なし"
  ]
} */
template <typename Error, typename Action> bool expect_throw(const Action& action) {
    try {
        action();
    } catch (const Error&) {
        return true;
    }
    return false;
}

/* {
  "責務": {
    "check_scenario_generator_products": "評価器と相手方策の直積・確率・もっともらしさを検証する"
  },
  "処理": [
    "組の数と並びを確かめる",
    "確率が重みの積の割合であることを確かめる",
    "因子の plausible が組に伝わることを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "検査に失敗したらruntime_error"
  ]
} */
void check_scenario_generator_products() {
    const ScenarioGenerator generator(
        {{"a", 3.0, true}, {"b", 1.0, true}},
        {{OpponentPolicy::NoReply, 1.0, true}, {OpponentPolicy::AdversarialReply, 1.0, true}});
    const std::vector<ScenarioCombo> combos = generator.generate();
    require(combos.size() == 4, "scenario product must have evaluators times opponents combos");
    require(combos[0].scenario.id == "evaluator=a/opponent=no_reply",
            "first combo id must follow evaluator-major order");
    require(combos[1].opponent == OpponentPolicy::AdversarialReply, "opponent must vary in the inner loop");
    require(combos[2].evaluator_index == 1, "second evaluator must start at index 1");
    require(near(combos[0].scenario.probability, 0.375) && near(combos[1].scenario.probability, 0.375),
            "probability must be the weight product over the total");
    require(near(combos[2].scenario.probability, 0.125) && near(combos[3].scenario.probability, 0.125),
            "probability must be the weight product over the total");
    double total = 0.0;
    for (const ScenarioCombo& combo : combos)
        total += combo.scenario.probability;
    require(near(total, 1.0), "scenario probabilities must sum to one");

    // 評価器が plausible でなければ、その評価器を含む組は計画から外れる。
    const ScenarioGenerator implausible({{"a", 1.0, false}, {"b", 1.0, true}}, {{OpponentPolicy::NoReply, 1.0, true}});
    const std::vector<ScenarioCombo> marked = implausible.generate();
    require(!marked[0].scenario.plausible && marked[1].scenario.plausible,
            "a non-plausible factor must mark only its own combos");
}

/* {
  "責務": {
    "check_scenario_generator_rejects_invalid_factors": "空・重複・不正な重み・総重み0の因子を拒否する"
  },
  "処理": [
    "空の一覧を拒否する",
    "評価器の名前の重複と負・非有限の重みを拒否する",
    "方策の重複を拒否する",
    "総重み0を拒否する"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "検査に失敗したらruntime_error"
  ]
} */
void check_scenario_generator_rejects_invalid_factors() {
    const std::vector<OpponentFactor> one_opponent{{OpponentPolicy::NoReply, 1.0, true}};
    require(expect_throw<std::invalid_argument>([&] { ScenarioGenerator({}, one_opponent); }),
            "empty evaluator list must be rejected");
    require(expect_throw<std::invalid_argument>([&] { ScenarioGenerator({{"a", 1.0, true}}, {}); }),
            "empty opponent list must be rejected");
    require(expect_throw<std::invalid_argument>(
                [&] { ScenarioGenerator({{"a", 1.0, true}, {"a", 1.0, true}}, one_opponent); }),
            "duplicate evaluator names must be rejected");
    require(expect_throw<std::invalid_argument>([&] { ScenarioGenerator({{"a", -1.0, true}}, one_opponent); }),
            "negative evaluator weight must be rejected");
    require(expect_throw<std::invalid_argument>([&] { ScenarioGenerator({{"a", std::nan(""), true}}, one_opponent); }),
            "non-finite evaluator weight must be rejected");
    require(expect_throw<std::invalid_argument>([&] {
                ScenarioGenerator({{"a", 1.0, true}},
                                  {{OpponentPolicy::NoReply, 1.0, true}, {OpponentPolicy::NoReply, 1.0, true}});
            }),
            "duplicate opponent policies must be rejected");
    require(expect_throw<std::invalid_argument>(
                [&] { static_cast<void>(ScenarioGenerator({{"a", 0.0, true}}, one_opponent).generate()); }),
            "zero total weight must be rejected");
    require(kadoka::minimax_regret::opponent_policy_name(OpponentPolicy::AdversarialReply) == "adversarial_reply",
            "adversarial policy name must be fixed");
}

/* {
  "責務": {
    "check_core_adapter_matches_legal_moves": "盤面の合法手を候補手にし、評価行列の大きさと計算量を検証する"
  },
  "処理": [
    "平手の合法手数と候補手数が一致することを確かめる",
    "全セルが評価済みで欠損が無いことを確かめる",
    "評価器の呼び出し回数を確かめる",
    "同じ評価値では最初の候補手が選ばれることを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "検査に失敗したらruntime_error"
  ]
} */
void check_core_adapter_matches_legal_moves() {
    const kadoka::shogi::Position root = kadoka::shogi::Position::startpos();
    const std::size_t legal = kadoka::shogi::generate_legal_moves(root).size();
    require(legal == 30, "startpos must have thirty legal moves");

    const ScenarioGenerator generator({{"e", 1.0, true}}, {{OpponentPolicy::NoReply, 1.0, true}});
    const CoreRegretProblem problem = build_core_regret_matrix(root, generator.generate(), constant_evaluator(5.0), {});
    require(problem.candidates.size() == legal, "candidates must be the legal moves of the root");
    require(problem.matrix.candidate_count() == legal && problem.matrix.scenario_count() == 1,
            "matrix must have candidates by scenarios");
    require(problem.complete && problem.terminal_status == kadoka::shogi::TerminalPositionStatus::Ongoing,
            "an uncancelled startpos must be complete and ongoing");
    require(problem.evaluation_count == legal, "no-reply policy must evaluate once per cell");
    for (std::size_t c = 0; c < legal; ++c)
        require(problem.matrix.value(c, 0).has_value(), "no cell may be missing after a complete build");

    const auto minimax = kadoka::minimax_regret::make_pure_regret_criterion("pure_minimax_regret_v1");
    require(kadoka::minimax_regret::select_regret(*minimax, problem.matrix) == std::optional<std::size_t>(0),
            "equal regrets must keep the first candidate");
}

/* {
  "責務": {
    "check_adversarial_policy_takes_the_worst_reply": "相手方策が評価を最も下げる応手を選ぶことを、着手数の差で検証する"
  },
  "処理": [
    "評価器を着手後の手数にする",
    "無反応と最悪応手の差が1手分であることを確かめる",
    "最悪応手の評価器の呼び出しが増えることを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "検査に失敗したらruntime_error"
  ]
} */
void check_adversarial_policy_takes_the_worst_reply() {
    const kadoka::shogi::Position root = kadoka::shogi::Position::startpos();
    const PositionEvaluator by_ply = [](const kadoka::shogi::Position& leaf, std::size_t) {
        return static_cast<double>(leaf.ply());
    };
    const ScenarioGenerator generator(
        {{"e", 1.0, true}}, {{OpponentPolicy::NoReply, 1.0, true}, {OpponentPolicy::AdversarialReply, 1.0, true}});
    const CoreRegretProblem problem = build_core_regret_matrix(root, generator.generate(), by_ply, {});
    for (std::size_t c = 0; c < problem.candidates.size(); ++c) {
        const auto no_reply = problem.matrix.value(c, 0);
        const auto adversarial = problem.matrix.value(c, 1);
        require(no_reply.has_value() && adversarial.has_value(), "both policies must fill every cell");
        require(near(*adversarial - *no_reply, 1.0), "the worst reply adds exactly one ply in this evaluator");
    }
    require(problem.evaluation_count > problem.candidates.size() * 2,
            "the adversarial policy must evaluate the replies, not only the leaves");
}

/* {
  "責務": {
    "check_cancel_leaves_missing_cells": "取消が要求されたら残りの候補手を欠損のまま残し、欠損を選ばないことを検証する"
  },
  "処理": [
    "三回目の確認で取消を返す",
    "評価済みと欠損のセルを確かめる",
    "欠損を含む列では後知恵最善が未定のため、何も選ばれないことを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "検査に失敗したらruntime_error"
  ]
} */
void check_cancel_leaves_missing_cells() {
    const kadoka::shogi::Position root = kadoka::shogi::Position::startpos();
    const ScenarioGenerator generator({{"e", 1.0, true}}, {{OpponentPolicy::NoReply, 1.0, true}});
    int calls = 0;
    const auto cancel_on_third = [&calls] {
        ++calls;
        return calls >= 3;
    };
    const CoreRegretProblem problem =
        build_core_regret_matrix(root, generator.generate(), constant_evaluator(1.0), cancel_on_third);
    require(!problem.complete, "a cancelled build must report that it is incomplete");
    require(problem.matrix.value(0, 0).has_value() && problem.matrix.value(1, 0).has_value(),
            "candidates before the cancel must be evaluated");
    require(!problem.matrix.value(2, 0).has_value(), "candidates after the cancel must stay missing");

    const auto minimax = kadoka::minimax_regret::make_pure_regret_criterion("pure_minimax_regret_v1");
    // 場合1の列には欠損（候補2）があるため後知恵最善は未定で、欠損を含む候補はもちろん完全な候補も選ばない。
    const auto chosen = kadoka::minimax_regret::select_regret(*minimax, problem.matrix);
    require(!chosen.has_value(), "a cancelled matrix must select nothing while its column has missing cells");
}

/* {
  "責務": {
    "check_terminal_root_has_no_candidates": "詰みの局面では候補手が無く、選択は nullopt になることを検証する"
  },
  "処理": [
    "終局判定が詰みであることを確かめる",
    "候補手が無いことを確かめる",
    "選択が nullopt であることを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "検査に失敗したらruntime_error"
  ]
} */
void check_terminal_root_has_no_candidates() {
    const kadoka::shogi::Position mate = kadoka::shogi::Position::from_sfen("4k4/9/9/9/9/9/9/3grg3/4K4 b - 1");
    const ScenarioGenerator generator({{"e", 1.0, true}}, {{OpponentPolicy::AdversarialReply, 1.0, true}});
    const CoreRegretProblem problem = build_core_regret_matrix(mate, generator.generate(), constant_evaluator(0.0), {});
    require(problem.terminal_status == kadoka::shogi::TerminalPositionStatus::Checkmate,
            "the mated root must be reported as checkmate");
    require(problem.candidates.empty() && problem.complete, "a mated root must have no candidates and no cancel");

    const auto minimax = kadoka::minimax_regret::make_pure_regret_criterion("pure_minimax_regret_v1");
    require(!kadoka::minimax_regret::select_regret(*minimax, problem.matrix).has_value(),
            "no candidates must give no selection");
}

/* {
  "責務": {
    "check_side_to_move_is_respected": "後手番の局面では後手の合法手が候補手になることを検証する"
  },
  "処理": [
    "後手番の SFEN を読む",
    "後手の合法手数と候補手数が一致することを確かめる",
    "終局でないことを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "検査に失敗したらruntime_error"
  ]
} */
void check_side_to_move_is_respected() {
    const kadoka::shogi::Position white =
        kadoka::shogi::Position::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL w - 1");
    const std::size_t legal = kadoka::shogi::generate_legal_moves(white).size();
    const ScenarioGenerator generator({{"e", 1.0, true}}, {{OpponentPolicy::NoReply, 1.0, true}});
    const CoreRegretProblem problem =
        build_core_regret_matrix(white, generator.generate(), constant_evaluator(0.0), {});
    require(problem.candidates.size() == legal && legal == 30, "white candidates must be white's legal moves");
    require(problem.terminal_status == kadoka::shogi::TerminalPositionStatus::Ongoing,
            "white startpos must be ongoing");
}

/* {
  "責務": {
    "check_regret_features_and_missing": "評価行列から予測の特徴を作り、欠損を特徴にしないことを検証する"
  },
  "処理": [
    "候補手の評価値・後知恵最善・確率の並びを確かめる",
    "欠損を含む特徴の作成が拒否されることを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "検査に失敗したらruntime_error"
  ]
} */
void check_regret_features_and_missing() {
    RegretMatrix matrix(2, {Scenario{"s0", 0.25, true}, Scenario{"s1", 0.75, true}});
    matrix.set_value(0, 0, 10.0);
    matrix.set_value(0, 1, 4.0);
    matrix.set_value(1, 0, 8.0);
    matrix.set_value(1, 1, 9.0);
    const std::vector<double> features = kadoka::minimax_regret::regret_features(matrix, 1, 0);
    require(features.size() == 3 && near(features[0], 8.0) && near(features[1], 10.0) && near(features[2], 0.25),
            "features must be the value, the hindsight best, and the probability");

    RegretMatrix sparse(1, {Scenario{"s0", 1.0, true}});
    require(expect_throw<std::invalid_argument>([&] { kadoka::minimax_regret::regret_features(sparse, 0, 0); }),
            "a missing value must not become a feature");
}

/* {
  "責務": {
    "check_regret_predictor_learns_linear_target": "線形の目標を学習し、未学習・特徴の不一致・特異の拒否を検証する"
  },
  "処理": [
    "未学習の予測が拒否されることを確かめる",
    "線形の目標を罰則つきで学習し、新しい点を予測する",
    "罰則が重みを縮めることを確かめる",
    "特異な特徴と不正な入力を拒否する"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "検査に失敗したらruntime_error"
  ]
} */
void check_regret_predictor_learns_linear_target() {
    RegretPredictor untrained(1e-9);
    require(!untrained.fitted() && untrained.feature_count() == 0, "an untrained predictor must report no fit");
    require(
        expect_throw<std::logic_error>([&] { static_cast<void>(untrained.predict(std::vector<double>{1.0, 2.0})); }),
        "predict before fit must be rejected");

    // 目標は 1 + 2 x1 - 3 x2。罰則は十分小さくして、ほぼ厳密に復元されることを確かめる。
    std::vector<RegretSample> samples;
    const double x1s[] = {0.0, 1.0, 2.0, 3.0, 4.0, 5.0};
    const double x2s[] = {1.0, 0.0, 3.0, 2.0, 5.0, 4.0};
    for (int i = 0; i < 6; ++i)
        samples.push_back({{x1s[i], x2s[i]}, 1.0 + 2.0 * x1s[i] - 3.0 * x2s[i]});

    RegretPredictor predictor(1e-9);
    predictor.fit(samples);
    require(predictor.fitted() && predictor.feature_count() == 2 && predictor.weights().size() == 3,
            "a fitted predictor must keep the intercept and two weights");
    require(near(predictor.predict(std::vector<double>{6.0, 2.0}), 7.0), "the linear target must be recovered");

    // 罰則が大きいほど、特徴の重みは小さくなる（切片は罰則の対象外）。
    RegretPredictor shrunk(1e6);
    shrunk.fit(samples);
    require(std::abs(shrunk.weights()[1]) < std::abs(predictor.weights()[1]),
            "a larger ridge penalty must shrink the feature weights");

    require(
        expect_throw<std::invalid_argument>([&] { static_cast<void>(predictor.predict(std::vector<double>{1.0})); }),
        "a feature count mismatch must be rejected");
    require(expect_throw<std::invalid_argument>([] { static_cast<void>(RegretPredictor(-1.0)); }),
            "a negative ridge penalty must be rejected");

    // 同じ列が重複すると、罰則が 0 のときは正規方程式が特異になる。
    std::vector<RegretSample> duplicated;
    for (int i = 0; i < 4; ++i)
        duplicated.push_back({{static_cast<double>(i), static_cast<double>(i)}, static_cast<double>(i)});
    RegretPredictor singular(0.0);
    require(expect_throw<std::runtime_error>([&] { singular.fit(duplicated); }),
            "duplicated features without a penalty must be reported as singular");
}

/* {
  "責務": {
    "check_small_feature_scale_is_not_singular": "特徴の尺度が 1e-7 程度でも、罰則 0 の fit が特異と誤判定されないことを検証する"
  },
  "処理": [
    "特徴が 1e-7 程度の標本を作る",
    "罰則 0 で fit が拒否されないことを確かめる",
    "線形の目標が復元されることを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "検査に失敗したらruntime_error"
  ]
} */
void check_small_feature_scale_is_not_singular() {
    // 目標は y = 1e7 x。特徴の分散は 1e-14 程度なので、絶対しきい値 1e-12 では特異と誤判定されていた。
    std::vector<RegretSample> samples;
    for (int i = 1; i <= 5; ++i) {
        const double x = static_cast<double>(i) * 1e-7;
        samples.push_back({{x}, 1e7 * x});
    }
    RegretPredictor predictor(0.0);
    predictor.fit(samples);
    require(predictor.fitted(), "a small-scale feature must be fitted without a penalty");
    require(near(predictor.predict(std::vector<double>{6e-7}), 6.0), "the small-scale linear target must be recovered");
}

/* {
  "責務": {
    "check_pure_registry": "Pure 登録の機械名・主担当・方式の対応と、未登録の拒否を検証する"
  },
  "処理": [
    "登録の件数と主担当を確かめる",
    "機械名から方式の名前が対応することを確かめる",
    "未登録の名前を拒否する",
    "主担当が期待後悔と違う選択をすることを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "検査に失敗したらruntime_error"
  ]
} */
void check_pure_registry() {
    const auto entries = kadoka::minimax_regret::pure_regret_entries();
    require(entries.size() == 3, "three pure and reference entries must be registered");
    require(entries[0].id == "pure_minimax_regret_v1" && entries[0].primary, "minimax must be the primary entry");
    require(!entries[1].primary && !entries[2].primary, "the other entries must be references");

    require(kadoka::minimax_regret::make_pure_regret_criterion("pure_minimax_regret_v1")->name() == "minimax_regret",
            "minimax id must build the minimax criterion");
    require(kadoka::minimax_regret::make_pure_regret_criterion("pure_expected_regret_v1")->name() == "expected_regret",
            "expected id must build the expected criterion");
    require(kadoka::minimax_regret::make_pure_regret_criterion("pure_cvar_regret_v1")->name() == "cvar_regret",
            "cvar id must build the cvar criterion");
    require(expect_throw<std::invalid_argument>(
                [] { static_cast<void>(kadoka::minimax_regret::make_pure_regret_criterion("pure_unknown_v1")); }),
            "an unregistered id must be rejected");

    // 最大後悔では Y（最大 1）、期待後悔では X（0.1 < 0.99）が選ばれる行列。
    RegretMatrix matrix(2, {Scenario{"likely", 0.99, true}, Scenario{"rare", 0.01, true}});
    matrix.set_value(0, 0, 10.0);
    matrix.set_value(0, 1, 0.0);
    matrix.set_value(1, 0, 9.0);
    matrix.set_value(1, 1, 10.0);
    const auto minimax = kadoka::minimax_regret::make_pure_regret_criterion("pure_minimax_regret_v1");
    const auto expected = kadoka::minimax_regret::make_pure_regret_criterion("pure_expected_regret_v1");
    require(kadoka::minimax_regret::select_regret(*minimax, matrix) == std::optional<std::size_t>(1),
            "minimax regret must pick the move with the smaller worst regret");
    require(kadoka::minimax_regret::select_regret(*expected, matrix) == std::optional<std::size_t>(0),
            "expected regret must pick the move with the smaller average regret");
}

/* {
  "責務": {
    "check_benchmark_entry": "局面単位のベンチマークが、決まった結果と要約を返すことを検証する"
  },
  "処理": [
    "平手と詰みの二局面で実行する",
    "詰みは候補手なしになることを確かめる",
    "同じ入力で二回実行すると結果が同じことを確かめる",
    "もっともらしさの絞り込みで場合の数が減ることを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "検査に失敗したらruntime_error"
  ]
} */
void check_benchmark_entry() {
    const std::vector<BenchmarkCase> cases{
        {"startpos", "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"},
        {"mate", "4k4/9/9/9/9/9/9/3grg3/4K4 b - 1"},
    };
    const std::vector<ScenarioFactor> evaluators{{"e1", 1.0, true}, {"e2", 1.0, true}};
    const std::vector<OpponentFactor> opponents{{OpponentPolicy::NoReply, 1.0, true},
                                                {OpponentPolicy::AdversarialReply, 1.0, true}};
    const BenchmarkOptions options{};

    const BenchmarkReport first =
        kadoka::minimax_regret::run_regret_benchmark(cases, evaluators, opponents, sfen_evaluator(), options);
    require(first.cases.size() == 2, "each case must produce one result");
    const auto& start = first.cases[0];
    const auto& mate = first.cases[1];
    require(start.candidate_count == 30 && start.scenario_count == 4,
            "startpos must have 30 candidates and 4 scenarios");
    require(start.minimax_move.has_value() && start.expected_value_move.has_value() &&
                start.worst_case_move.has_value(),
            "startpos must give every selection");
    require(start.evaluation_count >= 30 * 4, "the evaluation count must cover every cell at least once");
    require(start.catastrophic_regret_rate.has_value() && *start.catastrophic_regret_rate >= 0.0 &&
                *start.catastrophic_regret_rate <= 1.0,
            "the catastrophic rate must be a fraction");
    require(mate.candidate_count == 0 && !mate.minimax_move.has_value(), "a mated case must have no selection");
    require(first.distinct_minimax_moves == 1, "only one case has a minimax selection");
    require(near(first.mean_predicted_worst_regret, *start.predicted_worst_regret),
            "the mean must equal the only selected case");

    // 同じ入力なら、同じ結果になる（乱数を使わない）。
    const BenchmarkReport second =
        kadoka::minimax_regret::run_regret_benchmark(cases, evaluators, opponents, sfen_evaluator(), options);
    require(second.cases[0].minimax_move == start.minimax_move &&
                second.cases[0].evaluation_count == start.evaluation_count,
            "the benchmark must be deterministic");

    // 相手方策を重みゼロで plausible でなくすると、場合の数が 2 に減る。
    const std::vector<OpponentFactor> filtered_opponents{{OpponentPolicy::NoReply, 1.0, true},
                                                         {OpponentPolicy::AdversarialReply, 1.0, false}};
    const BenchmarkReport narrowed = kadoka::minimax_regret::run_regret_benchmark(
        {cases[0]}, evaluators, filtered_opponents, sfen_evaluator(), options);
    require(narrowed.cases[0].scenario_count == 2, "non-plausible scenarios must be removed before selection");
}

/* {
  "責務": {
    "check_zero_probability_benchmark_completes": "確率0の plausible な場合だけが残る局面でもベンチマークが中断せず、期待の選択が nullopt になることを検証する"
  },
  "処理": [
    "重み0の評価器（plausible）と plausible でない評価器で場合を作る",
    "確率0の場合だけが残ることを確かめる",
    "期待後悔と期待値の選択が nullopt であり、例外で中断しないことを確かめる",
    "最小後悔の選択は残ることを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "検査に失敗したらruntime_error。期待の選択の例外はここで検出する"
  ]
} */
void check_zero_probability_benchmark_completes() {
    const std::vector<BenchmarkCase> cases{
        {"startpos", "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"},
    };
    // e1 は重み0で、残る場合の確率は0になる。e2 は plausible でないので絞り込みで除かれる。
    const std::vector<ScenarioFactor> evaluators{{"e1", 0.0, true}, {"e2", 1.0, false}};
    const std::vector<OpponentFactor> opponents{{OpponentPolicy::NoReply, 1.0, true}};

    const BenchmarkReport report = kadoka::minimax_regret::run_regret_benchmark(cases, evaluators, opponents,
                                                                                sfen_evaluator(), BenchmarkOptions{});
    require(report.cases.size() == 1, "the case must produce one result");
    const auto& result = report.cases[0];
    require(result.scenario_count == 1, "only the plausible zero-probability scenario must remain");
    require(!result.expected_regret_move.has_value(),
            "expected regret must select nothing when the total probability is zero");
    require(!result.expected_value_move.has_value(),
            "expected value must select nothing when the total probability is zero");
    require(result.minimax_move.has_value(), "minimax regret must still select a move");
}

} // namespace

int main() {
    try {
        check_scenario_generator_products();
        check_scenario_generator_rejects_invalid_factors();
        check_core_adapter_matches_legal_moves();
        check_adversarial_policy_takes_the_worst_reply();
        check_cancel_leaves_missing_cells();
        check_terminal_root_has_no_candidates();
        check_side_to_move_is_respected();
        check_regret_features_and_missing();
        check_regret_predictor_learns_linear_target();
        check_small_feature_scale_is_not_singular();
        check_pure_registry();
        check_benchmark_entry();
        check_zero_probability_benchmark_completes();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_minimax_regret_ext_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_minimax_regret_ext_test passed\n";
    return 0;
}
