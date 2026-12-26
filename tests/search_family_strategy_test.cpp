/* {
  "責務": {"search_family_strategy_test": "探索ファミリの Strategy 包み（識別子・既定値・停止条件・契約違反）を検証する"},
  "依存": ["kadoka_shogi_search_family", "tools/ai_technique/include（ヘッダのみ）"]
}
*/

#include "kadoka/search_family/family_strategy.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <exception>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using kadoka::ai_technique::checked_decide;
using kadoka::ai_technique::DecisionLimits;
using kadoka::ai_technique::DecisionRequest;
using kadoka::ai_technique::is_valid_technique_id;
using kadoka::search_family::default_family_config;
using kadoka::search_family::family_technique_id;
using kadoka::search_family::FamilyConfig;
using kadoka::search_family::FamilyStrategy;
using kadoka::search_family::IterationOutcome;
using kadoka::search_family::SearchFamily;
using Request = DecisionRequest<int, int>;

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
  "責務": {"toy_iteration": "合法手を反復ごとに1つずつ選ぶ決定的な反復関数を返す（試験用）"},
  "処理": [
    "1: 反復番号を合法手の添字に使い、末尾で止める",
    "2: 残りノード数の範囲で 10 ノードずつ使う",
    "3: 信頼度は反復ごとに 0.3 ずつ増やし 1 で止める"
  ],
  "引数": {},
  "戻り値": {"iterate": "試験用の反復関数"},
  "副作用": "なし",
  "エラー": {},
  "補足": ["深さは反復番号 + 1"]
}
*/
auto toy_iteration() {
    return [](const Request& request, const std::uint64_t iteration, const std::uint64_t remaining) {
        const std::size_t index = std::min<std::size_t>(iteration, request.legal_moves.size() - 1);
        IterationOutcome<int> outcome;
        outcome.best = request.legal_moves[index];
        outcome.score = static_cast<double>(index);
        outcome.confidence = std::min(1.0, 0.3 * static_cast<double>(iteration + 1));
        outcome.nodes = std::min<std::uint64_t>(10, remaining);
        outcome.depth = static_cast<unsigned>(iteration + 1);
        outcome.info = "toy";
        return outcome;
    };
}

/* {
  "責務": {"test_identifiers": "探索ファミリの識別子が技術識別子の形式を満たすことを確かめる"},
  "処理": ["1: 4ファミリの識別子を作る", "2: is_valid_technique_id を満たすか確かめる", "3: 不正な版を拒否するか確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"runtime_error": "期待と違う"}
}
*/
void test_identifiers() {
    const SearchFamily families[] = {SearchFamily::AlphaBeta, SearchFamily::Mcts, SearchFamily::Expectimax,
                                     SearchFamily::Beam};
    for (const SearchFamily family : families) {
        require(is_valid_technique_id(family_technique_id(family, "1")), "識別子の形式が不正");
    }
    require(family_technique_id(SearchFamily::AlphaBeta, "1") == "search.alpha_beta@1", "識別子の内容が違う");
    expect_throw<std::invalid_argument>([] { (void)family_technique_id(SearchFamily::Beam, "bad version!"); },
                                        "不正な版を拒否しない");
}

/* {
  "責務": {"test_default_configs": "既定値が4ファミリとも契約を満たすことを確かめる"},
  "処理": ["1: 4ファミリの既定値を作る", "2: 探索ファミリが一致するか確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"runtime_error": "期待と違う"}
}
*/
void test_default_configs() {
    const SearchFamily families[] = {SearchFamily::AlphaBeta, SearchFamily::Mcts, SearchFamily::Expectimax,
                                     SearchFamily::Beam};
    for (const SearchFamily family : families) {
        const FamilyConfig config = default_family_config(family);
        require(config.family == family, "既定値の探索ファミリが一致しない");
        require(config.max_nodes >= 1, "既定の計算予算が0");
    }
}

/* {
  "責務": {"test_budget_stop": "計算予算で止まり、結果と情報が期待どおりになることを確かめる"},
  "処理": [
    "1: max_nodes 35 の設定で checked_decide を呼ぶ",
    "2: 最後の反復の手、累計ノード数 35、深さ 4、停止理由を確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"runtime_error": "期待と違う"}
}
*/
void test_budget_stop() {
    const FamilyConfig config{SearchFamily::AlphaBeta, 35, std::nullopt, std::nullopt};
    FamilyStrategy<int, int> strategy(SearchFamily::AlphaBeta, config, "1", toy_iteration());
    require(strategy.name() == "search.alpha_beta@1", "Strategy の名前が違う");

    const int state = 0;
    const std::vector<int> moves{10, 20, 30};
    const Request request{state, moves};
    const auto decision = checked_decide(strategy, request);
    require(decision.move == 30, "最後の反復の手が違う");
    require(decision.nodes == 35, "累計ノード数が予算と一致しない");
    require(decision.depth == 4, "到達深さが違う");
    require(decision.confidence.has_value(), "信頼度が無い");
    require(decision.info.find("node_budget_exhausted") != std::string::npos, "停止理由が違う");
}

/* {
  "責務": {"test_request_limits": "要求の node_limit と depth_limit が設定より厳しい時に優先されることを確かめる"},
  "処理": [
    "1: node_limit 12 で予算が 12 に絞られることを確かめる",
    "2: depth_limit 2 で深さ 2 で止まることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"runtime_error": "期待と違う"}
}
*/
void test_request_limits() {
    const FamilyConfig config{SearchFamily::AlphaBeta, 1000, std::nullopt, std::nullopt};
    FamilyStrategy<int, int> strategy(SearchFamily::AlphaBeta, config, "1", toy_iteration());
    const int state = 0;
    const std::vector<int> moves{10, 20, 30};

    Request by_nodes{state, moves};
    by_nodes.limits = DecisionLimits{};
    by_nodes.limits.node_limit = 12;
    const auto a = strategy.decide(by_nodes);
    require(a.nodes == 12, "node_limit が予算に反映されない");
    require(a.info.find("node_budget_exhausted") != std::string::npos, "node_limit の停止理由が違う");

    Request by_depth{state, moves};
    by_depth.limits = DecisionLimits{};
    by_depth.limits.depth_limit = 2;
    const auto b = strategy.decide(by_depth);
    require(b.depth == 2, "depth_limit が反映されない");
    require(b.nodes == 20, "depth_limit 停止時のノード数が違う");
    require(b.info.find("depth_limit_reached") != std::string::npos, "depth_limit の停止理由が違う");
}

/* {
  "責務": {"test_confidence_stop": "信頼度の閾値に達したときに止まることを確かめる"},
  "処理": ["1: min_confidence 0.5 で反復し、2反復目（信頼度 0.6）で止まることを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"runtime_error": "期待と違う"}
}
*/
void test_confidence_stop() {
    const FamilyConfig config{SearchFamily::Mcts, 1000, std::nullopt, 0.5};
    FamilyStrategy<int, int> strategy(SearchFamily::Mcts, config, "1", toy_iteration());
    const int state = 0;
    const std::vector<int> moves{10, 20, 30};
    const auto decision = strategy.decide(Request{state, moves});
    require(decision.nodes == 20, "信頼度停止時のノード数が違う");
    require(decision.info.find("confidence_reached") != std::string::npos, "信頼度の停止理由が違う");
}

/* {
  "責務": {"test_time_limit_stop": "要求の time_limit を時計で読み、反復の境界で TimeLimitReached により止まることを確かめる"},
  "処理": [
    "1: 反復が3ms眠る探索を作り、time_limit を 1ms にして決定する",
    "2: 1反復で止まり、停止理由が time_limit_reached で、ノード数が1反復分であることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "3ms の待ちを数回行う",
  "エラー": {"runtime_error": "期待と違う"}
}
*/
void test_time_limit_stop() {
    const FamilyConfig config{SearchFamily::AlphaBeta, 1000, std::nullopt, std::nullopt};
    FamilyStrategy<int, int> strategy(SearchFamily::AlphaBeta, config, "1",
                                      [](const Request& request, const std::uint64_t, const std::uint64_t remaining) {
                                          /* 反復は必ず3ms以上かかるため、1ms の上限は最初の反復の後に必ず超える */
                                          std::this_thread::sleep_for(std::chrono::milliseconds(3));
                                          IterationOutcome<int> outcome;
                                          outcome.best = request.legal_moves.front();
                                          outcome.score = 0.0;
                                          outcome.confidence = 0.0;
                                          outcome.nodes = std::min<std::uint64_t>(10, remaining);
                                          outcome.depth = 1;
                                          outcome.info = "sleep";
                                          return outcome;
                                      });
    const int state = 0;
    const std::vector<int> moves{10, 20, 30};
    Request timed{state, moves};
    timed.limits = DecisionLimits{};
    timed.limits.time_limit = std::chrono::milliseconds(1);
    const auto decision = checked_decide(strategy, timed);
    require(decision.nodes == 10, "時間停止のノード数が1反復分と一致しない");
    require(decision.info.find("time_limit_reached") != std::string::npos, "時間停止の停止理由が違う");
}

/* {
  "責務": {"test_contract_errors": "契約違反が例外として拒否されることを確かめる"},
  "処理": [
    "1: 合法手が空、time_limit が 0ms、min_confidence が 0、反復が0ノード、合法手外の手を拒否するか確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"runtime_error": "期待と違う"}
}
*/
void test_contract_errors() {
    const FamilyConfig config{SearchFamily::Beam, 100, std::nullopt, std::nullopt};
    const int state = 0;
    const std::vector<int> moves{10, 20, 30};
    const std::vector<int> none;

    FamilyStrategy<int, int> strategy(SearchFamily::Beam, config, "1", toy_iteration());
    expect_throw<std::invalid_argument>([&] { (void)checked_decide(strategy, Request{state, none}); },
                                        "合法手が空を拒否しない");

    Request timed{state, moves};
    timed.limits = DecisionLimits{};
    timed.limits.time_limit = std::chrono::milliseconds(0);
    expect_throw<std::invalid_argument>([&] { (void)strategy.decide(timed); }, "time_limit 0ms を拒否しない");

    const FamilyConfig zero_confidence{SearchFamily::Beam, 100, std::nullopt, 0.0};
    expect_throw<std::invalid_argument>(
        [&] { (void)FamilyStrategy<int, int>(SearchFamily::Beam, zero_confidence, "1", toy_iteration()); },
        "min_confidence 0 を拒否しない");

    FamilyStrategy<int, int> zero_nodes(
        SearchFamily::Beam, config, "1",
        [](const Request&, std::uint64_t, std::uint64_t) { return IterationOutcome<int>{10, 0.0, 0.0, 0, 1, ""}; });
    expect_throw<std::invalid_argument>([&] { (void)zero_nodes.decide(Request{state, moves}); },
                                        "0ノードの反復を拒否しない");

    FamilyStrategy<int, int> illegal(SearchFamily::Beam, config, "1", [](const Request&, std::uint64_t, std::uint64_t) {
        return IterationOutcome<int>{99, 0.0, 0.0, 1, 1, ""};
    });
    expect_throw<std::logic_error>([&] { (void)illegal.decide(Request{state, moves}); }, "合法手外の手を拒否しない");
}

} // namespace

int main() {
    try {
        test_identifiers();
        test_default_configs();
        test_budget_stop();
        test_request_limits();
        test_confidence_stop();
        test_time_limit_stop();
        test_contract_errors();
    } catch (const std::exception& e) {
        std::cerr << "search_family_strategy_test failed: " << e.what() << '\n';
        return 1;
    }
    std::cout << "search_family_strategy_test passed\n";
    return 0;
}
