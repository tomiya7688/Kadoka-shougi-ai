#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/expert_connection/connected_engine.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::expert_connection;
using kadoka::shogi::Position;
using kadoka::shogi::SearchLimits;
using Ms = std::chrono::milliseconds;

/* {
  "責務": "require: 条件が偽なら例外を送出する",
  "引数": { "condition": "期待する条件", "message": "失敗理由" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が偽なら runtime_error"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "stand_in: ユキムラ未接続の間、登録の口に差す汎用 αβ（深さ1）の代役（#305）",
  "引数": { "position": "局面", "limits": "割当", "stop": "取消し" },
  "戻り値": "根の証拠",
  "副作用": "探索する",
  "エラー": "不正な予算は invalid_argument"
} */
RootEvidence stand_in(const Position& position, const SearchLimits& limits, std::stop_token stop) {
    const kadoka::alpha_beta::MaterialEvaluator evaluator;
    kadoka::alpha_beta::SearchOptions options;
    options.max_depth = 1;
    options.time_limit_ms = limits.time_limit->count();
    const auto found = kadoka::alpha_beta::AlphaBetaSearch(evaluator).search(position, options);
    RootEvidence evidence;
    if (found.best_move)
        evidence.move = kadoka::shogi::move_to_usi(*found.best_move);
    evidence.score = found.score;
    evidence.completed_depth = static_cast<unsigned>(found.depth_reached);
    evidence.nodes = found.nodes;
    if (stop.stop_requested())
        evidence.stop = StopReason::Cancelled;
    else if (found.depth_reached < options.max_depth)
        evidence.stop = StopReason::Deadline;
    return evidence;
}

/* {
  "責務": "test_game: 短時間と通常時間を交互にした対局で、経路ごとの呼び出しと証拠の記録を検証する",
  "処理": ["1: ユキムラの口と別 expert を登録する", "2: 30 手まで指し、毎手の記録を確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_game() {
    ConnectedExpertEngine engine;
    engine.register_expert("baseline", stand_in);
    engine.register_expert(std::string(kYukimuraExpertId), stand_in);

    auto position = Position::startpos();
    std::size_t plies = 0;
    std::size_t short_time = 0;
    std::size_t all = 0;
    for (; plies < 30 && !kadoka::shogi::generate_legal_moves(position).empty(); ++plies) {
        SearchLimits limits;
        limits.time_limit = Ms(plies % 2 == 0 ? 800 : 5000);
        const bool tactical = is_tactical_position(position);
        const auto answer = engine.search(position, limits);
        const auto& record = engine.decisions().back();
        const RouteKind expected = plies % 2 == 0 ? RouteKind::ShortTime
                                   : tactical     ? RouteKind::Tactical
                                                  : RouteKind::All;
        require(record.route == expected, "経路が違う");
        require(record.run.records.size() == (expected == RouteKind::All ? 2U : 1U), "呼んだ expert 数が違う");
        require(record.run.records.back().expert_id == kYukimuraExpertId, "ユキムラの口が呼ばれていない");
        require(!record.used_fallback && !record.chosen_expert.empty(), "根の証拠が使われていない");
        require(record.move == kadoka::shogi::move_to_usi(answer.best_move), "記録と着手が違う");
        short_time += expected == RouteKind::ShortTime ? 1U : 0U;
        all += expected == RouteKind::All ? 1U : 0U;
        position = position.after_move(answer.best_move);
    }
    require(engine.decisions().size() == plies && short_time > 0 && all > 0, "対局の記録が足りない");
}

/* {
  "責務": "test_tactical_route: 王手のある局面がユキムラだけへ割り当たることと、経路の規則を検証する",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_tactical_route() {
    const auto position = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K3R b - 1");
    require(is_tactical_position(position), "王手のある局面が戦術局面でない");
    require(!is_tactical_position(Position::startpos()), "初期局面が戦術局面になった");
    require(choose_route(Ms(5000), true, true) == RouteKind::Tactical, "戦術の経路でない");
    require(choose_route(Ms(5000), true, false) == RouteKind::All, "未登録なら All");
    ConnectedExpertEngine engine;
    engine.register_expert("baseline", stand_in);
    engine.register_expert(std::string(kYukimuraExpertId), stand_in);
    SearchLimits limits;
    limits.time_limit = Ms(5000);
    (void)engine.search(position, limits);
    require(engine.decisions().back().route == RouteKind::Tactical && engine.decisions().back().run.records.size() == 1,
            "戦術局面でユキムラだけに割り当たらない");
}

/* {
  "責務": "test_failures: 取消し・期限切れ・全失敗・非合法手・異尺度でも合法手と記録が残ることを検証する",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_failures() {
    const auto position = Position::startpos();
    SearchLimits limits;
    limits.time_limit = Ms(5000);

    ConnectedExpertEngine cancelled;
    cancelled.register_expert("a", stand_in);
    std::stop_source source;
    source.request_stop();
    cancelled.set_stop_token(source.get_token());
    (void)cancelled.search(position, limits);
    require(cancelled.decisions().back().used_fallback &&
                cancelled.decisions().back().run.records[0].stop == StopReason::Cancelled,
            "取消しが記録されない");

    ConnectedExpertEngine expired;
    expired.register_expert("a", stand_in);
    SearchLimits none;
    none.time_limit = Ms(0);
    (void)expired.search(position, none);
    require(expired.decisions().back().used_fallback &&
                expired.decisions().back().run.records[0].stop == StopReason::Deadline,
            "期限切れが記録されない");

    ConnectedExpertEngine broken;
    broken.register_expert("illegal", [](const Position&, const SearchLimits&, std::stop_token) {
        RootEvidence evidence;
        evidence.move = "1a1b";
        return evidence;
    });
    (void)broken.search(position, limits);
    require(broken.decisions().back().used_fallback &&
                broken.decisions().back().run.fusion.status == FusionStatus::AllFailed,
            "非合法手が全失敗にならない");

    ConnectedExpertEngine mixed;
    mixed.register_expert("cp", [](const Position&, const SearchLimits&, std::stop_token) {
        RootEvidence evidence;
        evidence.move = "7g7f";
        return evidence;
    });
    mixed.register_expert("wr", [](const Position&, const SearchLimits&, std::stop_token) {
        RootEvidence evidence;
        evidence.move = "2g2f";
        evidence.scale = ScoreScale::WinRate;
        evidence.bound = Bound::Exact;
        return evidence;
    });
    (void)mixed.search(position, limits);
    const auto& record = mixed.decisions().back();
    require(record.run.fusion.status == FusionStatus::MixedScale && record.run.by_scale.size() == 2 &&
                record.chosen_expert == "cp" && record.move == "7g7f",
            "異尺度で主 expert の尺度が選ばれない");
}

/* {
  "責務": "test_clock: 固定の時計で、超過した完了結果と全体の期限切れを検証する",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_clock() {
    std::chrono::steady_clock::time_point time{};
    RunOptions options;
    options.now = [&time] { return time; };
    const auto slow = [&time](const SearchLimits&, std::stop_token) {
        time += Ms(3000);
        RootEvidence evidence;
        evidence.move = "7g7f";
        return evidence;
    };
    const std::vector<ExpertEntry> experts{ExpertEntry{"slow", slow}, ExpertEntry{"next", slow}};
    const auto result = run_experts(BudgetInput{Ms(3000), std::nullopt, 1}, experts, options);
    require(result.records[0].stop == StopReason::Deadline && result.elapsed[0] == Ms(3000), "超過が期限切れでない");
    require(result.records[1].stop == StopReason::Deadline && result.records[1].move.empty(), "期限後に呼ばれた");
    require(select_root_evidence(result).has_value(), "途中結果が残らない");

    /* 1 個目の実行中に取り消すと、途中結果は残り、2 個目は呼ばれない。 */
    std::stop_source source;
    options.stop = source.get_token();
    const auto cancelling = [&source](const SearchLimits&, std::stop_token stop) {
        source.request_stop();
        RootEvidence evidence;
        evidence.move = "7g7f";
        evidence.stop = stop.stop_requested() ? StopReason::Cancelled : StopReason::Completed;
        return evidence;
    };
    const auto cancelled =
        run_experts(BudgetInput{Ms(3000), std::nullopt, 1},
                    std::vector<ExpertEntry>{ExpertEntry{"first", cancelling}, ExpertEntry{"second", slow}}, options);
    require(cancelled.records[0].stop == StopReason::Cancelled && !cancelled.records[0].move.empty() &&
                cancelled.records[1].stop == StopReason::Cancelled && cancelled.records[1].move.empty(),
            "実行中の取消しが伝わらない");
}

} /* namespace */

/* {
  "責務": "main: 接続の試験を順に実行する",
  "引数": {},
  "戻り値": "成功は 0、失敗は 1",
  "副作用": "結果を出力する",
  "エラー": "例外は 1 を返す"
} */
int main() {
    try {
        test_game();
        test_tactical_route();
        test_failures();
        test_clock();
    } catch (const std::exception& error) {
        std::cerr << "expert_connection_game_test: " << error.what() << '\n';
        return 1;
    }
    std::cout << "expert_connection_game_test: ok\n";
    return 0;
}
