/* {
  "責務": {"strategy_engine_test": "StrategyEngine の登録・識別・契約検査と、将棋の Game Adapter・ユキムラ・メリースライムへの接続を検証する（Issue #210）"},
  "依存": ["kadoka_shogi_strategy_engine", "kadoka_shogi_search_family（探索ファミリの Strategy を差し替えて確かめる）"]
}
*/

#include "kadoka/merry_slime/expert_runner.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/search_family/family_strategy.hpp"
#include "kadoka/strategy_engine/shogi_connection.hpp"
#include "kadoka/strategy_engine/strategy_engine.hpp"
#include "kadoka/usi.hpp"
#include "kadoka/yukimura/expert.hpp"
#include "kadoka/yukimura/yukimura.hpp"

#include <chrono>
#include <cstdint>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::ai_technique::Decision;
using kadoka::ai_technique::DecisionLimits;
using kadoka::ai_technique::DecisionRequest;
using kadoka::search_family::FamilyConfig;
using kadoka::search_family::FamilyStrategy;
using kadoka::search_family::IterationOutcome;
using kadoka::search_family::SearchFamily;
using kadoka::strategy_engine::from_expert_manifest;
using kadoka::strategy_engine::GameAdapterLike;
using kadoka::strategy_engine::make_expert_call;
using kadoka::strategy_engine::make_root_evidence;
using kadoka::strategy_engine::ShogiAdapter;
using kadoka::strategy_engine::ShogiMoveKey;
using kadoka::strategy_engine::StrategyEngine;
using kadoka::strategy_engine::StrategyManifest;
using kadoka::strategy_engine::to_expert_spec;
using kadoka::strategy_engine::YukiStrategy;

static_assert(GameAdapterLike<ShogiAdapter>, "ShogiAdapter must satisfy the Game Adapter contract (#208)");

/* {
  "責務": {"ToyAdapter": "試験用の Game Adapter。局面は整数、合法手は s, s+1, s+2 の3つ（s < 0 なら合法手なし）"},
  "補足": ["ゲーム固有の規則を持たない最小の Adapter（共通層の検査用）"]
}
*/
struct ToyAdapter {
    using State = int;
    using Move = int;
    static constexpr std::string_view game_name = "toy";

    /* {
      "責務": {"legal_moves": "試験用の合法手を返す"},
      "処理": ["1: s < 0 なら空を返す", "2: s, s+1, s+2 を返す"],
      "引数": {"state": "局面"},
      "戻り値": {"moves": "合法手の列"},
      "副作用": "なし",
      "エラー": {}
    }
    */
    [[nodiscard]] std::vector<int> legal_moves(const int& state) const {
        if (state < 0)
            return {};
        return {state, state + 1, state + 2};
    }
};

/* {
  "責務": {"require": "条件が偽なら失敗理由付きで例外にする"},
  "処理": ["1: 条件が偽なら runtime_error を投げる"],
  "引数": {"condition": "期待条件", "message": "失敗理由"},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"runtime_error": "期待条件が偽"}
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": {"expect_throw": "関数が指定の例外を投げることを確かめる"},
  "処理": ["1: 関数を呼ぶ", "2: 型 E の例外が出なければ失敗にする"],
  "引数": {"fn": "呼び出す関数", "message": "失敗理由"},
  "戻り値": {},
  "副作用": "関数を1回呼ぶ",
  "エラー": {"runtime_error": "例外が出ない、または型が違う"}
}
*/
template <class E, class F> void expect_throw(F&& fn, const std::string& message) {
    try {
        fn();
    } catch (const E&) {
        return;
    } catch (const std::exception& e) {
        throw std::runtime_error(message + " (別の例外: " + e.what() + ")");
    }
    throw std::runtime_error(message + " (例外なし)");
}

/* {
  "責務": {"test_engine_with_two_strategies": "軽量な手法を2種類（関数と探索ファミリ）登録し、識別子で選んで決められることを検証する"},
  "処理": [
    "1: 先頭の合法手を返す関数と、末尾の合法手を返す探索ファミリを登録する",
    "2: 識別子ごとに decide し、期待した手を得る",
    "3: 登録一覧が識別子の順に2件あることを確かめる"
  ],
  "エラー": {"runtime_error": "期待と違う"}
}
*/
void test_engine_with_two_strategies() {
    StrategyEngine<ToyAdapter> engine{ToyAdapter{}};
    engine.register_function(StrategyManifest{"toy.first@1", "toy", "先頭", "test", false},
                             [](const DecisionRequest<int, int>& request) {
                                 Decision<int> decision;
                                 decision.move = request.legal_moves.front();
                                 decision.score = 0.0;
                                 decision.nodes = 1;
                                 return decision;
                             });

    const FamilyConfig config{SearchFamily::AlphaBeta, 10, 2, std::nullopt};
    FamilyStrategy<int, int> family(
        SearchFamily::AlphaBeta, config, "1",
        [](const DecisionRequest<int, int>& request, std::uint64_t iteration, std::uint64_t) {
            IterationOutcome<int> outcome;
            outcome.best = request.legal_moves.back();
            outcome.score = 0.0;
            outcome.confidence = 1.0;
            outcome.nodes = 1;
            outcome.depth = static_cast<unsigned>(iteration + 1);
            return outcome;
        });
    const std::string family_id = family.name();
    engine.register_strategy(StrategyManifest{family_id, "toy", "探索", "test", false}, family);

    const std::vector<int> legal = ToyAdapter{}.legal_moves(5);
    const Decision<int> first = engine.decide("toy.first@1", 5, DecisionLimits{}, 0);
    require(first.move == 5, "function strategy must return the first legal move");
    const Decision<int> searched = engine.decide(family_id, 5, DecisionLimits{}, 0);
    require(searched.move == legal.back(), "family strategy must return the last legal move");
    require(searched.depth == 2, "family strategy must stop at max_depth 2");

    const auto manifests = engine.manifests();
    require(manifests.size() == 2, "engine must list both registered manifests");
    require(manifests.front().technique_id < manifests.back().technique_id, "manifests must be sorted by id");
}

/* {
  "責務": {"test_engine_contract_errors": "登録と決定の契約違反（重複・ゲームの不一致・未登録・合法手なし・非合法手・time_limit 未対応）を拒否することを検証する"},
  "処理": [
    "1: 重複・ゲーム不一致・空の関数・不正な識別子を登録時に拒否する",
    "2: 未登録の識別子、合法手が空の局面、非合法手を返す手法を決定時に拒否する",
    "3: 探索ファミリに time_limit を渡すと拒否される"
  ],
  "エラー": {"runtime_error": "例外が出ない、または型が違う"}
}
*/
void test_engine_contract_errors() {
    StrategyEngine<ToyAdapter> engine{ToyAdapter{}};
    const auto first_decide = [](const DecisionRequest<int, int>& request) {
        Decision<int> decision;
        decision.move = request.legal_moves.front();
        return decision;
    };
    engine.register_function(StrategyManifest{"toy.a@1", "toy", "A", "test", false}, first_decide);

    expect_throw<std::invalid_argument>(
        [&] { engine.register_function(StrategyManifest{"toy.a@1", "toy", "A", "test", false}, first_decide); },
        "duplicate technique_id must be rejected");
    expect_throw<std::invalid_argument>(
        [&] { engine.register_function(StrategyManifest{"toy.b@1", "shogi", "B", "test", false}, first_decide); },
        "game mismatch must be rejected");
    expect_throw<std::invalid_argument>(
        [&] { engine.register_function(StrategyManifest{"BadName@1", "toy", "C", "test", false}, first_decide); },
        "invalid technique_id must be rejected");
    expect_throw<std::invalid_argument>(
        [&] { engine.register_function(StrategyManifest{"toy.d@1", "toy", "D", "test", false}, nullptr); },
        "empty decide must be rejected");
    expect_throw<std::out_of_range>([&] { (void)engine.decide("toy.none@1", 1, DecisionLimits{}, 0); },
                                    "unknown technique_id must be rejected");
    expect_throw<std::invalid_argument>([&] { (void)engine.decide("toy.a@1", -1, DecisionLimits{}, 0); },
                                        "empty legal moves must be rejected");

    engine.register_function(StrategyManifest{"toy.illegal@1", "toy", "I", "test", false},
                             [](const DecisionRequest<int, int>&) {
                                 Decision<int> decision;
                                 decision.move = 999;
                                 return decision;
                             });
    expect_throw<std::logic_error>([&] { (void)engine.decide("toy.illegal@1", 1, DecisionLimits{}, 0); },
                                   "illegal move must be rejected by checked_decide");

    const FamilyConfig config{SearchFamily::AlphaBeta, 10, 2, std::nullopt};
    FamilyStrategy<int, int> family(SearchFamily::AlphaBeta, config, "1",
                                    [](const DecisionRequest<int, int>& request, std::uint64_t, std::uint64_t) {
                                        IterationOutcome<int> outcome;
                                        outcome.best = request.legal_moves.front();
                                        outcome.confidence = 1.0;
                                        outcome.nodes = 1;
                                        outcome.depth = 1;
                                        return outcome;
                                    });
    DecisionLimits timed;
    timed.time_limit = std::chrono::milliseconds(10);
    expect_throw<std::invalid_argument>(
        [&] { (void)family.decide(DecisionRequest<int, int>{1, std::span<const int>(), timed, 0}); },
        "family strategy must reject time_limit (#210)");
}

/* {
  "責務": {"test_shogi_adapter_and_manifest": "将棋の Game Adapter の合法手と、ExpertManifest から StrategyManifest への変換を検証する"},
  "処理": [
    "1: 平手の合法手数が generate_legal_moves と一致し、空でないことを確かめる",
    "2: ユキムラの ExpertManifest を StrategyManifest にし、識別子・ゲーム・由来・学習の有無を確かめる",
    "3: 識別子が不正な ExpertManifest は拒否される"
  ],
  "エラー": {"runtime_error": "期待と違う"}
}
*/
void test_shogi_adapter_and_manifest() {
    const kadoka::shogi::Position startpos = kadoka::shogi::Position::startpos();
    const ShogiAdapter adapter;
    const auto moves = adapter.legal_moves(startpos);
    require(!moves.empty(), "startpos must have legal moves");
    require(moves.size() == kadoka::shogi::generate_legal_moves(startpos).size(),
            "adapter must expose all legal moves");

    const kadoka::yukimura::Network network = kadoka::yukimura::make_random_network(3);
    const kadoka::yukimura::YukiExpert expert(network);
    const StrategyManifest manifest = from_expert_manifest(expert.manifest(), ShogiAdapter::game_name);
    require(manifest.technique_id == "expert.yukimura@" + std::to_string(kadoka::yukimura::kNetworkVersion),
            "technique_id must be expert.<id>@<version>");
    require(manifest.game == "shogi", "game must be shogi");
    require(manifest.source == "expert", "source must be expert");
    require(manifest.learns, "yukimura learns (#305)");

    kadoka::yukimura::ExpertManifest broken = expert.manifest();
    broken.id = "Yuki";
    expect_throw<std::invalid_argument>([&] { (void)from_expert_manifest(broken, "shogi"); },
                                        "invalid expert id must be rejected");
}

/* {
  "責務": {"test_yuki_strategy_engine": "ユキムラを StrategyLike として登録し、時間制限つきで1手を決めること、時間制限が無い要求を拒否することを検証する"},
  "処理": [
    "1: 重みから YukiExpert を作り、StrategyEngine に登録する",
    "2: 200ms の時間制限で decide し、合法手の中の手を得る",
    "3: time_limit の無い要求は invalid_argument で拒否される",
    "4: ExpertSpec は取消不可のため ExpertRunner に登録できない（#498 まで）"
  ],
  "エラー": {"runtime_error": "期待と違う"}
}
*/
void test_yuki_strategy_engine() {
    const kadoka::yukimura::Network network = kadoka::yukimura::make_random_network(5);
    const kadoka::yukimura::YukiExpert expert(network);
    StrategyEngine<ShogiAdapter> engine{ShogiAdapter{}};
    const YukiStrategy strategy(expert);
    const StrategyManifest manifest = from_expert_manifest(expert.manifest(), "shogi");
    require(strategy.name() == manifest.technique_id, "YukiStrategy name must equal the manifest id");
    engine.register_strategy(manifest, strategy);

    const kadoka::shogi::Position startpos = kadoka::shogi::Position::startpos();
    const auto legal = engine.adapter().legal_moves(startpos);
    DecisionLimits limits;
    limits.time_limit = std::chrono::milliseconds(200);
    const Decision<ShogiMoveKey> decision = engine.decide(manifest.technique_id, startpos, limits, 0);
    bool found = false;
    for (const ShogiMoveKey& move : legal)
        found = found || move == decision.move;
    require(found, "decided move must be one of the legal moves");
    require(!decision.confidence.has_value(), "confidence must stay empty until #212");

    expect_throw<std::invalid_argument>(
        [&] { (void)engine.decide(manifest.technique_id, startpos, DecisionLimits{}, 0); },
        "decide without time_limit must be rejected (no default budget)");

    const auto spec = to_expert_spec(manifest, 1.0);
    require(spec.family == "expert", "spec family must be expert");
    require(spec.version == std::to_string(kadoka::yukimura::kNetworkVersion), "spec version must match");
    require(!spec.cancellable, "yukimura has no cancellation contract yet (#498)");
    kadoka::merry_slime::ExpertRunner runner;
    expect_throw<std::invalid_argument>(
        [&] {
            runner.register_expert(
                spec, [](const kadoka::merry_slime::ExpertShare&) { return kadoka::merry_slime::ExpertCallResult{}; });
        },
        "non-cancellable expert must not register (#498)");
}

/* {
  "責務": {"test_expert_call_feeds_runner_types": "StrategyEngine の決定を ExpertCall の結果（RootEvidence）に変換できることを検証する"},
  "処理": [
    "1: 200ms の割り当てで実行関数を呼ぶ",
    "2: 根の評価の expert_id と move_usi を確かめ、手が合法手の USI と一致することを確かめる",
    "3: 評価の尺度・状態・視点を確かめる"
  ],
  "エラー": {"runtime_error": "期待と違う"}
}
*/
void test_expert_call_feeds_runner_types() {
    const kadoka::yukimura::Network network = kadoka::yukimura::make_random_network(7);
    const kadoka::yukimura::YukiExpert expert(network);
    StrategyEngine<ShogiAdapter> engine{ShogiAdapter{}};
    const YukiStrategy strategy(expert);
    const StrategyManifest manifest = from_expert_manifest(expert.manifest(), "shogi");
    engine.register_strategy(manifest, strategy);

    const kadoka::shogi::Position startpos = kadoka::shogi::Position::startpos();
    const auto call = make_expert_call(engine, manifest.technique_id, startpos, 0);
    const kadoka::merry_slime::ExpertShare share{manifest.technique_id, 200.0, 0};
    const kadoka::merry_slime::ExpertCallResult result = call(share);
    require(result.evidences.size() == 1, "expert call must return one root evidence");
    const kadoka::merry_slime::RootEvidence& evidence = result.evidences.front();
    require(evidence.expert_id == manifest.technique_id, "evidence expert_id must match the technique");
    require(evidence.status == kadoka::merry_slime::EvidenceStatus::Completed, "evidence must be completed");
    require(evidence.perspective == kadoka::merry_slime::Perspective::SideToMove, "perspective must be side to move");
    require(result.elapsed_ms >= 0.0, "elapsed time must be non-negative");

    bool found = false;
    for (const kadoka::shogi::Move& move : kadoka::shogi::generate_legal_moves(startpos))
        found = found || kadoka::shogi::move_to_usi(move) == evidence.move_usi;
    require(found, "evidence move must be a legal USI move");

    const Decision<ShogiMoveKey> decision{ShogiMoveKey{}, 12.0, std::nullopt, 3, 2, ""};
    const kadoka::merry_slime::RootEvidence direct = make_root_evidence("expert.test@1", decision);
    require(direct.move_usi == kadoka::shogi::move_to_usi(decision.move.move), "move_usi must follow move_to_usi");
    require(direct.completed_depth == 2, "completed depth must copy the decision depth");
}

} // namespace

int main() {
    try {
        test_engine_with_two_strategies();
        test_engine_contract_errors();
        test_shogi_adapter_and_manifest();
        test_yuki_strategy_engine();
        test_expert_call_feeds_runner_types();
    } catch (const std::exception& error) {
        std::cerr << "strategy_engine_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "strategy_engine_test passed\n";
    return 0;
}
