#undef NDEBUG
#include "kadoka/movegen.hpp"
#include "kadoka/sequential_accept/sequential_accept.hpp"
#include "kadoka/sequential_accept/sequential_engine.hpp"
#include "kadoka/sequential_accept/sequential_league.hpp"

#include <atomic>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::sequential_accept;
namespace best = kadoka::best;

namespace {

/* {
  "責務": "same_move: Move に等値比較が無いため、全フィールドを比べる",
  "引数": {
    "lhs": "比較する一方の手",
    "rhs": "比較するもう一方の手"
  },
  "戻り値": "同じ手ならtrue"
} */
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

/* {
  "責務": "contains_move: 合法手の列に指定の手があるかを判定する",
  "引数": {
    "moves": "合法手の列",
    "move": "探す手"
  },
  "戻り値": "含まれればtrue"
} */
bool contains_move(const std::vector<Move>& moves, const Move& move) {
    for (const Move& candidate : moves) {
        if (same_move(candidate, move)) {
            return true;
        }
    }
    return false;
}

/* {
  "責務": "expect_throws: 関数が例外を投げることを確かめる",
  "引数": {
    "action": "試す処理"
  }
} */
template <typename Action> void expect_throws(Action&& action) {
    bool rejected = false;
    try {
        action();
    } catch (const std::exception&) {
        rejected = true;
    }
    assert(rejected);
}

/* {
  "責務": "always: 全候補に同じ評価値を返す判定器を作る",
  "引数": {
    "score": "返す評価値"
  },
  "戻り値": "判定器"
} */
AcceptJudge always(int score) {
    return [score](std::size_t, const RejectionHistory&) { return score; };
}

/* {
  "責務": "test_order_permutations: 順序が全位置を 1 回ずつ含むかを確かめる",
  "引数": {
    "count": "候補数"
  }
} */
void test_order_permutations() {
    for (const CandidateOrder order : {CandidateOrder::Canonical, CandidateOrder::Reverse, CandidateOrder::Seeded}) {
        const std::vector<std::size_t> positions = make_order(17, order, 42);
        assert(positions.size() == 17);
        std::set<std::size_t> seen(positions.begin(), positions.end());
        assert(seen.size() == 17);
        assert(*seen.rbegin() == 16);
    }
    const std::vector<std::size_t> canonical = make_order(4, CandidateOrder::Canonical, 0);
    assert((canonical == std::vector<std::size_t>{0, 1, 2, 3}));
    const std::vector<std::size_t> reversed = make_order(4, CandidateOrder::Reverse, 0);
    assert((reversed == std::vector<std::size_t>{3, 2, 1, 0}));
    /* Seeded は同じ seed なら同じ順序になる */
    assert(make_order(30, CandidateOrder::Seeded, 7) == make_order(30, CandidateOrder::Seeded, 7));
}

/* {
  "責務": "test_first_yes_stops: 最初の YES で止まり、以降の候補を見ないことを確かめる",
  "引数": {
    "": ""
  }
} */
void test_first_yes_stops() {
    SequentialConfig config;
    const SequentialTrace trace = run_sequential_accept(10, config, always(1000));
    assert(trace.reason == StopReason::Accepted);
    assert(trace.accepted_position == std::optional<std::size_t>(0));
    assert(trace.questions == 1);
    assert(trace.laps == 1);
    assert(trace.log.size() == 1 && trace.log.front().accepted);
}

/* {
  "責務": "test_all_no_restarts_from_head: 全 NO の後に先頭へ戻り、閾値を緩めて次の周回で受理することを確かめる",
  "引数": {
    "": ""
  }
} */
void test_all_no_restarts_from_head() {
    SequentialConfig config;
    config.base_threshold_cp = 0;
    config.lap_relax_cp = 100;
    /* 1 周目は閾値 0 で全て NO、2 周目は閾値 -100 なので -50 は YES */
    const AcceptJudge judge = [](std::size_t, const RejectionHistory&) { return -50; };
    const SequentialTrace trace = run_sequential_accept(5, config, judge);
    assert(trace.reason == StopReason::Accepted);
    assert(trace.laps == 2);
    assert(trace.rejections.rejected_count == 5);
    assert(trace.questions == 6);
    assert(trace.accepted_position == std::optional<std::size_t>(0));
    assert(trace.log[5].lap == 2 && trace.log[5].threshold_cp == -100);
}

/* {
  "責務": "test_lap_cap_and_question_cap: 周回と質問数の硬い上限で規定の停止理由になることを確かめる",
  "引数": {
    "": ""
  }
} */
void test_lap_cap_and_question_cap() {
    SequentialConfig config;
    config.max_laps = 3;
    const SequentialTrace lap_capped = run_sequential_accept(4, config, always(-1000000));
    assert(lap_capped.reason == StopReason::LapCap);
    assert(!lap_capped.accepted_position);
    assert(lap_capped.questions == 12);
    assert(lap_capped.laps == 3);

    SequentialConfig capped = config;
    capped.max_questions = 5;
    const SequentialTrace question_capped = run_sequential_accept(100, capped, always(-1000000));
    assert(question_capped.reason == StopReason::QuestionCap);
    assert(question_capped.questions == 5);
    assert(!question_capped.accepted_position);
    assert(question_capped.rejections.rejected_count == 5);
}

/* {
  "責務": "test_stop_check_and_empty: 停止確認と候補 0 件の扱いを確かめる",
  "引数": {
    "": ""
  }
} */
void test_stop_check_and_empty() {
    const SequentialConfig config;
    const StopCheck cancel = []() -> std::optional<StopReason> { return StopReason::Cancel; };
    const SequentialTrace cancelled = run_sequential_accept(3, config, always(1000), cancel);
    assert(cancelled.reason == StopReason::Cancel);
    assert(cancelled.questions == 0);
    assert(!cancelled.accepted_position);

    const SequentialTrace empty = run_sequential_accept(0, config, always(1000));
    assert(empty.reason == StopReason::NoCandidates);
    assert(empty.questions == 0);
}

/* {
  "責務": "test_seeded_first_question: Seeded 順序の最初の質問が make_order の先頭と一致することを確かめる",
  "引数": {
    "": ""
  }
} */
void test_seeded_first_question() {
    SequentialConfig config;
    config.order = CandidateOrder::Seeded;
    config.seed = 99;
    const SequentialTrace trace = run_sequential_accept(20, config, always(1000));
    const std::vector<std::size_t> order = make_order(20, CandidateOrder::Seeded, 99);
    assert(trace.log.front().position == order.front());
    assert(trace.accepted_position == std::optional<std::size_t>(order.front()));
}

/* {
  "責務": "test_decide_legal_and_deterministic: 開始局面で合法手を返し、同じ入力なら同じ手になることを確かめる",
  "引数": {
    "": ""
  }
} */
void test_decide_legal_and_deterministic() {
    const Position start = Position::startpos();
    const std::vector<Move> legal = generate_legal_moves(start);
    const std::atomic<bool> never{false};
    const SequentialConfig config;
    const SequentialDecision first = decide_sequential_move(start, SearchLimits{}, {}, config, never);
    const SequentialDecision second = decide_sequential_move(start, SearchLimits{}, {}, config, never);
    assert(contains_move(legal, first.result.best_move));
    assert(same_move(first.result.best_move, second.result.best_move));
    assert(first.result.info.find("pure_sequential_accept_reject_v1") != std::string::npos);
    assert(first.trace.reason == StopReason::Accepted);
    assert(first.trace.questions == first.result.nodes);
}

/* {
  "責務": "test_tie_takes_first_in_order: 同点の評価値では質問順で先に来た候補が YES になることを確かめる",
  "引数": {},
  "補足": ["同点の判定は順序（Reverse）に従い、候補番号の大小では決めない"]
} */
void test_tie_takes_first_in_order() {
    SequentialConfig config;
    config.order = CandidateOrder::Reverse;
    const SequentialTrace trace = run_sequential_accept(3, config, always(0));
    assert(trace.reason == StopReason::Accepted);
    assert(trace.accepted_position == std::optional<std::size_t>(2));
    assert(trace.questions == 1);
}

/* {
  "責務": "test_side_flip_decides_for_white: 後手番の局面でも合法手を返し、同じ入力なら同じ手になることを確かめる",
  "引数": {},
  "補足": ["開始局面の盤面を後手番（w）にした SFEN を使う"]
} */
void test_side_flip_decides_for_white() {
    const Position white = Position::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL w - 1");
    const std::vector<Move> legal = generate_legal_moves(white);
    const std::atomic<bool> never{false};
    const SequentialConfig config;
    const SequentialDecision first = decide_sequential_move(white, SearchLimits{}, {}, config, never);
    const SequentialDecision second = decide_sequential_move(white, SearchLimits{}, {}, config, never);
    assert(contains_move(legal, first.result.best_move));
    assert(same_move(first.result.best_move, second.result.best_move));
    assert(first.trace.reason == StopReason::Accepted);
}

/* {
  "責務": "test_limits_and_cancel_fallback: 質問数の上限・中断でも合法手（正準順の先頭）を返すことを確かめる",
  "引数": {
    "": ""
  }
} */
void test_limits_and_cancel_fallback() {
    const Position start = Position::startpos();
    const std::vector<Move> legal = generate_legal_moves(start);
    const std::atomic<bool> never{false};
    const std::atomic<bool> cancelled{true};
    const SequentialConfig config;

    SearchLimits node_one;
    node_one.node_limit = 0;
    const SequentialDecision capped = decide_sequential_move(start, node_one, {}, config, never);
    assert(capped.trace.reason == StopReason::QuestionCap);
    assert(contains_move(legal, capped.result.best_move));
    assert(capped.result.info.find("fallback=1") != std::string::npos);

    const SequentialDecision stopped = decide_sequential_move(start, SearchLimits{}, {}, config, cancelled);
    assert(stopped.trace.reason == StopReason::Cancel);
    assert(contains_move(legal, stopped.result.best_move));
}

/* {
  "責務": "test_engine_history_and_cancel: Engine の履歴つき要求と中断旗、履歴の不一致の拒否を確かめる",
  "引数": {
    "": ""
  }
} */
void test_engine_history_and_cancel() {
    const Position start = Position::startpos();
    SequentialAcceptEngine engine;
    assert(engine.name() == "pure_sequential_accept_reject_v1");
    assert(engine.history_aware());

    const std::vector<Position> history{start};
    const SearchResult result = engine.search(SearchRequest{start, SearchLimits{}, SearchHistoryView{history}});
    assert(contains_move(generate_legal_moves(start), result.best_move));

    expect_throws([&] { (void)engine.search(SearchRequest{start, SearchLimits{}, SearchHistoryView{}}); });
    const std::vector<Position> mismatch{
        Position::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL w - 1")};
    expect_throws([&] { (void)engine.search(SearchRequest{start, SearchLimits{}, SearchHistoryView{mismatch}}); });

    engine.request_cancel();
    assert(engine.cancel_requested());
    const SearchResult stopped = engine.search(start, SearchLimits{});
    assert(contains_move(generate_legal_moves(start), stopped.best_move));
    assert(stopped.info.find("stop=cancel") != std::string::npos);
    engine.clear_cancel();
    assert(!engine.cancel_requested());
}

/* {
  "責務": "test_registry_and_league: Registry への登録の一意性と、固定条件の対局で合法性を確かめる",
  "引数": {
    "": ""
  }
} */
void test_registry_and_league() {
    const SequentialConfig config;
    const best::Participant participant = make_sequential_participant(config);
    assert(participant.family == "pure_sequential_accept_reject_v1");
    assert(participant.model_id == "pure_sequential_accept_reject_v1");
    assert(!participant.id.value.empty());

    best::ParticipantRegistry registry;
    register_sequential_participant(registry, config);
    expect_throws([&] { register_sequential_participant(registry, config); });

    SequentialConfig reverse = config;
    reverse.order = CandidateOrder::Reverse;
    SequentialAcceptEngine first(config);
    SequentialAcceptEngine second(reverse);
    const std::vector<SequentialLeagueEntrant> entrants{{make_sequential_participant(config), &first},
                                                        {make_sequential_participant(reverse), &second}};
    kadoka::shogi::runtime::MatchLimits limits;
    limits.black_search.node_limit = 6;
    limits.white_search.node_limit = 6;
    limits.max_plies = 12;
    const SequentialLeagueRun run =
        run_sequential_league(entrants, kadoka::league::SchedulerOptions{}, limits, Position::startpos());
    assert(run.games.size() == 2);
    assert(run.registry_text.find("pure_sequential_accept_reject_v1") != std::string::npos);
    for (const SequentialLeagueGameLog& game : run.games) {
        assert(game.black_illegal == 0 && game.white_illegal == 0);
    }
    expect_throws([&] { (void)run_sequential_league({entrants.front()}, {}, limits, Position::startpos()); });
}

/* {
  "責務": "test_order_sensitivity: 順序の違いで手が変わる割合が [0,1",
  "引数": {
    "": ""
  }
} */
void test_order_sensitivity() {
    const std::vector<Position> positions{Position::startpos()};
    const SequentialConfig base;
    const double rate =
        measure_order_sensitivity(positions, base, CandidateOrder::Canonical, CandidateOrder::Reverse, SearchLimits{});
    assert(rate >= 0.0 && rate <= 1.0);
    assert(measure_order_sensitivity({}, base, CandidateOrder::Canonical, CandidateOrder::Reverse, {}) == 0.0);
}

} /* namespace */

int main() {
    test_order_permutations();
    test_first_yes_stops();
    test_all_no_restarts_from_head();
    test_lap_cap_and_question_cap();
    test_stop_check_and_empty();
    test_seeded_first_question();
    test_decide_legal_and_deterministic();
    test_tie_takes_first_in_order();
    test_side_flip_decides_for_white();
    test_limits_and_cancel_fallback();
    test_engine_history_and_cancel();
    test_registry_and_league();
    test_order_sensitivity();
    return 0;
}
