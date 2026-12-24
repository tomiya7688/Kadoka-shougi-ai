#include "kadoka/express_lemon/express_lemon.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <optional>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::express_lemon {

namespace {

// 時間上限を確認する間隔（ノード数）。時刻の取得を毎ノードでは行わない
constexpr std::uint64_t kClockCheckInterval = 256;

// 勝ちの評価値とみなす下限の余裕（詰み点からこの値以内なら詰みが読めたとみなす）
constexpr int kProvenMarginCp = 1000;

// 残り手数の分布の sigmoid の尺度（暫定 #343）
constexpr double kDistributionScalePlies = 6.0;

/* {
  "責務": ["Budget: 1回の探索で使うノード数と時間の上限を保持する"],
  "フィールド": ["node_limit: ノード数の上限", "nodes: 使ったノード数", "deadline: 時間上限の時刻（空なら無し）", "exhausted: 上限に達したか"]
} */
struct Budget {
    std::uint64_t node_limit = 0;
    std::uint64_t nodes = 0;
    std::optional<std::chrono::steady_clock::time_point> deadline{};
    bool exhausted = false;
};

/* {
  "責務": ["spend: ノードを1つ使えるかを確かめて数える"],
  "処理": ["1: 既に尽きていれば拒否する", "2: 上限に達していれば尽きたとして拒否する", "3: 数を増やす", "4: 一定間隔で時刻上限を確かめる"],
  "引数": ["budget: 予算"],
  "戻り値": ["ok: 使えたなら true"],
  "副作用": ["budget.nodes と budget.exhausted を書き換える"],
  "エラー": ["なし"]
} */
bool spend(Budget& budget) {
    if (budget.exhausted) {
        return false;
    }
    if (budget.nodes >= budget.node_limit) {
        budget.exhausted = true;
        return false;
    }
    ++budget.nodes;
    if (budget.deadline && budget.nodes % kClockCheckInterval == 0 &&
        std::chrono::steady_clock::now() >= *budget.deadline) {
        budget.exhausted = true;
        return false;
    }
    return true;
}

/* {
  "責務": ["splitmix: 同点の順序を seed と候補番号から決める擬似乱数を作る"],
  "引数": ["value: 混ぜる値"],
  "戻り値": ["mixed: 混ぜた値"],
  "処理": ["1: splitmix64 の混合を行う"]
} */
std::uint64_t splitmix(std::uint64_t value) {
    value += 0x9E3779B97F4A7C15ULL;
    value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
    value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
    return value ^ (value >> 31);
}

/* {
  "責務": ["sigmoid: 実数を0から1の区間へ滑らかに写す"],
  "引数": ["x: 実数"],
  "戻り値": ["y: 1 / (1 + exp(-x))"]
} */
double sigmoid(double x) {
    return 1.0 / (1.0 + std::exp(-x));
}

/* {
  "責務": ["negamax: 固定深さのminimaxで局面の手番側の評価を求める（αβ剪定なし）"],
  "処理": ["1: 予算を使えなければ打ち切る", "2: 合法手が無ければ詰み点", "3: 深さ0なら評価関数の値", "4: 子の値の最大を返す"],
  "引数": ["position: 局面", "depth: 残りの深さ", "ply: 根からの手数", "evaluator: 評価関数", "budget: 探索の予算"],
  "戻り値": ["score: 手番側の視点の評価値。予算切れの時は budget.exhausted を見る"],
  "副作用": ["budget を書き換える"],
  "エラー": ["なし"]
} */
int negamax(const shogi::Position& position, int depth, int ply, const alpha_beta::MaterialEvaluator& evaluator,
            Budget& budget) {
    if (!spend(budget)) {
        return 0;
    }
    const auto moves = shogi::generate_legal_moves(position);
    if (moves.empty()) {
        return -alpha_beta::kMateScore + ply;
    }
    if (depth <= 0) {
        return evaluator.evaluate(position);
    }
    int best = -alpha_beta::kMateScore - 1;
    for (const auto& move : moves) {
        const int score = -negamax(position.after_move(move), depth - 1, ply + 1, evaluator, budget);
        if (budget.exhausted) {
            return 0;
        }
        best = std::max(best, score);
    }
    return best;
}

/* {
  "責務": ["mate_impl: 手番側が攻め手として、攻め手数以内の詰みを予算内で探す"],
  "処理": ["1: 攻め手数が1未満なら無し", "2: 各合法手について即詰みなら1手とする", "3: 攻め手数が残れば全応手の後の詰みを調べ、最大値を取る", "4: 最短を返す"],
  "引数": ["position: 手番側が攻め手の局面", "moves_left: 攻め手数の上限", "budget: 探索の予算"],
  "戻り値": ["plies: 局面からの詰み手数。確定しなければ無し"],
  "副作用": ["budget を書き換える"],
  "エラー": ["なし。予算切れは無しとして budget.exhausted で示す"]
} */
std::optional<int> mate_impl(const shogi::Position& position, int moves_left, Budget& budget);

/* {
  "責務": ["defender_replies_mate: 相手番の局面で、全ての応手の後に攻め手が詰ませられるかを調べる"],
  "処理": ["1: 合法応手が無ければ無し", "2: 各応手の後で攻め手の詰みを調べる", "3: 応手を含めた手数の最大を返す"],
  "引数": ["child: 相手番の局面", "attacker_moves_left: 応手の後の攻め手数の上限", "budget: 探索の予算"],
  "戻り値": ["plies: 相手番の局面からの詰み手数。確定しなければ無し"],
  "副作用": ["budget を書き換える"],
  "エラー": ["なし"]
} */
std::optional<int> defender_replies_mate(const shogi::Position& child, int attacker_moves_left, Budget& budget) {
    const auto replies = shogi::generate_legal_moves(child);
    if (replies.empty()) {
        return std::nullopt;
    }
    int worst = 0;
    for (const auto& reply : replies) {
        const std::optional<int> sub = mate_impl(child.after_move(reply), attacker_moves_left, budget);
        if (budget.exhausted || !sub) {
            return std::nullopt;
        }
        worst = std::max(worst, *sub + 1);
    }
    return worst;
}

std::optional<int> mate_impl(const shogi::Position& position, int moves_left, Budget& budget) {
    if (moves_left < 1) {
        return std::nullopt;
    }
    const shogi::Color attacker = position.side_to_move();
    std::optional<int> best;
    for (const auto& move : shogi::generate_legal_moves(position)) {
        if (!spend(budget)) {
            return std::nullopt;
        }
        const shogi::Position child = position.after_move(move);
        const shogi::TerminalPositionResult terminal = shogi::adjudicate_terminal_position(child);
        int candidate = 0;
        if (terminal.status != shogi::TerminalPositionStatus::Ongoing && terminal.winner &&
            *terminal.winner == attacker) {
            candidate = 1;
        } else if (moves_left > 1) {
            const std::optional<int> after = defender_replies_mate(child, moves_left - 1, budget);
            if (budget.exhausted) {
                return std::nullopt;
            }
            if (!after) {
                continue;
            }
            candidate = 1 + *after;
        } else {
            continue;
        }
        if (!best || candidate < *best) {
            best = candidate;
        }
    }
    return best;
}

/* {
  "責務": ["terminal_name: 終局の種類を説明用の英字の名前にする"],
  "引数": ["kind: 終局の種類"],
  "戻り値": ["name: 説明用の名前"]
} */
std::string terminal_name(TerminalKind kind) {
    switch (kind) {
    case TerminalKind::Ongoing:
        return "ongoing";
    case TerminalKind::BoardCheckmate:
        return "board_checkmate";
    case TerminalKind::BoardNoLegalMoves:
        return "board_no_legal_moves";
    case TerminalKind::RepetitionDraw:
        return "repetition_draw";
    case TerminalKind::PerpetualCheckLoss:
        return "perpetual_check_loss";
    case TerminalKind::Resignation:
        return "resignation";
    }
    return "ongoing";
}

/* {
  "責務": ["fill_distribution: 根手の勝ちに限った残り手数の分布を作る"],
  "処理": ["1: 詰みが確定していれば確定手数の指示分布にする", "2: 確定していなければ長い尾を持つ推定にする", "3: 10・20・40手以内の確率と尾を作る"],
  "引数": ["trace: 根手の結果（proven_win と mate_plies と forcingness を読む）", "long_tail_plies: 推定の目安（暫定 #343）"],
  "戻り値": ["なし"],
  "副作用": ["trace.win_distance を書き換える"],
  "エラー": ["なし"]
} */
void fill_distribution(CandidateTrace& trace, double long_tail_plies) {
    double expected = 0.0;
    if (trace.proven_win) {
        expected = static_cast<double>(std::max<std::uint32_t>(1, trace.mate_plies));
    } else {
        expected = std::max(1.0, long_tail_plies * (1.0 - trace.forcingness));
    }
    auto within = [&](double limit) -> double {
        if (trace.proven_win) {
            return expected <= limit ? 1.0 : 0.0;
        }
        return sigmoid((limit - expected) / kDistributionScalePlies);
    };
    trace.win_distance.p_within_10 = within(10.0);
    trace.win_distance.p_within_20 = within(20.0);
    trace.win_distance.p_within_40 = within(40.0);
    trace.win_distance.p_long_tail = 1.0 - trace.win_distance.p_within_40;
    trace.win_distance.expected_plies = expected;
}

/* {
  "責務": ["evaluate_candidate: 根手1つについて終局・千日手・詰み・minimaxで結果の頭を作る"],
  "処理": ["1: 履歴があれば千日手を Core で判定する", "2: 盤上の終局を Core で判定する", "3: 予算内で minimax の値を求める", "4: 詰み探索で勝ちを確定できるか調べる", "5: 勝率・応手数・強制度・分布を作る"],
  "引数": ["root: 根の局面", "move: 根手", "history: 履歴（has_history の時だけ読む）", "has_history: 履歴があるか", "options: 設定", "evaluator: 評価関数", "minimax: minimax の予算"],
  "戻り値": ["trace: 根手の結果。予算切れなら evaluated が偽"],
  "副作用": ["minimax の予算を書き換える"]
} */
CandidateTrace evaluate_candidate(const shogi::Position& root, const shogi::Move& move,
                                  std::span<const shogi::Position> history, bool has_history,
                                  const ExpressOptions& options, const alpha_beta::MaterialEvaluator& evaluator,
                                  Budget& minimax) {
    CandidateTrace trace;
    trace.move = move;
    const shogi::Color mover = root.side_to_move();
    const shogi::Position child = root.after_move(move);

    if (has_history) {
        std::vector<shogi::Position> path(history.begin(), history.end());
        path.push_back(child);
        const shogi::RepetitionResult repetition = shogi::adjudicate_repetition(path);
        if (repetition.status == shogi::RepetitionStatus::Draw) {
            trace.evaluated = true;
            trace.terminal = TerminalKind::RepetitionDraw;
            trace.outcome = {0.0, 1.0, 0.0};
            fill_distribution(trace, options.long_tail_plies);
            return trace;
        }
        if (repetition.status == shogi::RepetitionStatus::BlackLosesPerpetualCheck ||
            repetition.status == shogi::RepetitionStatus::WhiteLosesPerpetualCheck) {
            const shogi::Color loser = repetition.status == shogi::RepetitionStatus::BlackLosesPerpetualCheck
                                           ? shogi::Color::Black
                                           : shogi::Color::White;
            trace.evaluated = true;
            trace.terminal = TerminalKind::PerpetualCheckLoss;
            if (loser == mover) {
                trace.outcome = {0.0, 0.0, 1.0};
            } else {
                // 連続王手の千日手での勝ちは手数を持たないため、確定した1手勝ちとして扱う（暫定 #343）
                trace.proven_win = true;
                trace.mate_plies = 1;
                trace.outcome = {1.0, 0.0, 0.0};
            }
            fill_distribution(trace, options.long_tail_plies);
            return trace;
        }
    }

    const shogi::TerminalPositionResult terminal = shogi::adjudicate_terminal_position(child);
    if (terminal.status != shogi::TerminalPositionStatus::Ongoing) {
        trace.evaluated = true;
        trace.terminal = terminal.status == shogi::TerminalPositionStatus::Checkmate ? TerminalKind::BoardCheckmate
                                                                                     : TerminalKind::BoardNoLegalMoves;
        if (terminal.winner && *terminal.winner == mover) {
            trace.proven_win = true;
            trace.mate_plies = 1;
            trace.outcome = {1.0, 0.0, 0.0};
        } else if (terminal.winner) {
            trace.outcome = {0.0, 0.0, 1.0};
        } else {
            trace.outcome = {0.0, 1.0, 0.0};
        }
        trace.material_cp =
            trace.proven_win ? alpha_beta::kMateScore - 1 : (terminal.winner ? -alpha_beta::kMateScore + 1 : 0);
        fill_distribution(trace, options.long_tail_plies);
        return trace;
    }

    const int value = -negamax(child, options.minimax_depth - 1, 1, evaluator, minimax);
    if (minimax.exhausted) {
        return trace;
    }
    trace.evaluated = true;
    trace.material_cp = value;

    // 詰み点に近い評価値は、minimax の範囲内で詰みが確定した勝ちとみなす
    if (value >= alpha_beta::kMateScore - kProvenMarginCp) {
        trace.proven_win = true;
        trace.mate_plies = static_cast<std::uint32_t>(std::max(1, alpha_beta::kMateScore - value));
    }

    // 詰み探索: 根手の後に相手の全応手に対して攻め手が詰ませられるかを、根手ごとの予算で調べる
    if (options.mate_attacker_moves > 1 && !trace.proven_win) {
        Budget mate{options.mate_node_limit, 0, minimax.deadline, false};
        const std::optional<int> after = defender_replies_mate(child, options.mate_attacker_moves - 1, mate);
        trace.compute_nodes += mate.nodes;
        if (!mate.exhausted && after) {
            trace.proven_win = true;
            trace.mate_plies = static_cast<std::uint32_t>(1 + *after);
        }
    }

    const auto replies = shogi::generate_legal_moves(child);
    trace.opponent_replies = static_cast<std::uint32_t>(replies.size());
    trace.forcingness = 1.0 / (1.0 + static_cast<double>(replies.size()));
    trace.survival_horizon = std::log2(1.0 + static_cast<double>(replies.size()));
    const int static_root = -evaluator.evaluate(child);
    trace.route_variance = std::abs(static_cast<double>(value) - static_cast<double>(static_root)) / 100.0;

    const double p_win = trace.proven_win ? 1.0 : sigmoid(static_cast<double>(value) / options.win_score_scale_cp);
    trace.outcome = {p_win, 0.0, 1.0 - p_win};
    fill_distribution(trace, options.long_tail_plies);
    return trace;
}

/* {
  "責務": ["run_search: 根の局面から特急レモン号の根手を選び、説明つきの結果を作る"],
  "処理": ["1: 合法手が無ければ終局を示す", "2: 各根手を予算内で評価する", "3: select_candidate で選ぶ", "4: 評価が無ければ合法手の先頭を返す"],
  "引数": ["options: 設定", "root: 根の局面", "limits: 制限", "history: 履歴", "has_history: 履歴があるか"],
  "戻り値": ["result: 選んだ手・評価値・ノード数・深さ・停止理由と固有trace"],
  "副作用": ["なし（局面は変更しない）"],
  "エラー": ["なし"]
} */
shogi::SearchResult run_search(const ExpressOptions& options, const shogi::Position& root,
                               const shogi::SearchLimits& limits, std::span<const shogi::Position> history,
                               bool has_history) {
    shogi::SearchResult out;
    out.depth = static_cast<unsigned>(limits.depth_limit ? *limits.depth_limit : options.minimax_depth);
    const std::string head = std::string("express_lemon ") + std::string(registry_id(options.mode)) +
                             " version=" + kExpressLemonVersion + " seed=" + std::to_string(options.seed);

    const auto legal = shogi::generate_legal_moves(root);
    if (legal.empty()) {
        out.score_cp = -alpha_beta::kMateScore;
        out.info = head + " terminal=board_no_legal_moves stop=terminal";
        return out;
    }

    Budget minimax{limits.node_limit ? *limits.node_limit : options.default_node_limit, 0, std::nullopt, false};
    if (limits.time_limit) {
        minimax.deadline = std::chrono::steady_clock::now() + *limits.time_limit;
    }
    const alpha_beta::MaterialEvaluator evaluator;
    const int depth = static_cast<int>(out.depth);
    ExpressOptions effective = options;
    effective.minimax_depth = depth;

    std::vector<CandidateTrace> traces;
    traces.reserve(legal.size());
    bool cut = false;
    std::uint64_t mate_nodes = 0;
    for (const auto& move : legal) {
        if (minimax.exhausted || (minimax.deadline && std::chrono::steady_clock::now() >= *minimax.deadline)) {
            cut = true;
            break;
        }
        const std::uint64_t nodes_before = minimax.nodes;
        CandidateTrace trace = evaluate_candidate(root, move, history, has_history, effective, evaluator, minimax);
        trace.compute_nodes += minimax.nodes - nodes_before;
        if (!trace.evaluated) {
            cut = true;
            break;
        }
        mate_nodes += trace.compute_nodes - (minimax.nodes - nodes_before);
        traces.push_back(trace);
    }
    // 報告するノード数は minimax と詰み探索の合計（詰み探索は別の予算で数えるため加える）
    out.nodes = minimax.nodes + mate_nodes;

    const std::optional<std::size_t> chosen = select_candidate(traces, effective);
    if (!chosen) {
        out.best_move = legal.front();
        out.score_cp = 0;
        out.info = head + " stop=fallback";
        return out;
    }
    const CandidateTrace& picked = traces[*chosen];
    out.best_move = picked.move;
    out.score_cp = picked.proven_win ? alpha_beta::kMateScore - static_cast<std::int32_t>(picked.mate_plies)
                                     : static_cast<std::int32_t>(picked.material_cp);

    std::ostringstream text;
    text << std::fixed << std::setprecision(3) << head << " candidates=" << traces.size() << "/" << legal.size()
         << " p_win=" << picked.outcome.p_win << " expected_plies=" << picked.win_distance.expected_plies
         << " proven_win=" << (picked.proven_win ? 1 : 0) << " mate_plies=" << picked.mate_plies
         << " forcingness=" << picked.forcingness << " opponent_replies=" << picked.opponent_replies
         << " terminal=" << terminal_name(picked.terminal) << " nodes=" << out.nodes
         << " candidate_nodes=" << picked.compute_nodes
         << " stop=" << (cut ? "budget_exhausted" : "complete");
    out.info = text.str();
    return out;
}

} // namespace

/* {
  "責務": ["registry_id: 選択方式に対応する Registry ID を返す"],
  "引数": ["mode: 選択方式"],
  "戻り値": ["id: Registry ID"],
  "副作用": ["なし"],
  "エラー": ["なし"]
} */
std::string_view registry_id(ExpressMode mode) {
    switch (mode) {
    case ExpressMode::Express:
        return "express_lemon_v1";
    case ExpressMode::SafeExpress:
        return "express_lemon_safe_v1";
    case ExpressMode::NoSpeedControl:
        return "express_lemon_no_speed_v1";
    case ExpressMode::PureWinDistanceValue:
        return "pure_win_distance_value_v1";
    case ExpressMode::PureLexicographicSpeed:
        return "pure_lexicographic_speed_v1";
    case ExpressMode::PureForcingness:
        return "pure_forcingness_v1";
    case ExpressMode::PureSurvivalHorizon:
        return "pure_survival_horizon_v1";
    }
    return "express_lemon_v1";
}

/* {
  "責務": ["classify_terminal: 局面の終局の種類を、盤上の終局と投了を分けて返す"],
  "引数": ["position: 判定する局面", "resigned: 棋譜が投了で終わったか"],
  "戻り値": ["kind: 終局の種類"],
  "副作用": ["なし"],
  "エラー": ["なし"]
} */
TerminalKind classify_terminal(const shogi::Position& position, bool resigned) {
    if (resigned) {
        return TerminalKind::Resignation;
    }
    switch (shogi::adjudicate_terminal_position(position).status) {
    case shogi::TerminalPositionStatus::Checkmate:
        return TerminalKind::BoardCheckmate;
    case shogi::TerminalPositionStatus::NoLegalMoves:
        return TerminalKind::BoardNoLegalMoves;
    case shogi::TerminalPositionStatus::Ongoing:
        break;
    }
    return TerminalKind::Ongoing;
}

/* {
  "責務": ["find_forced_mate: 手番側が攻め手として、攻め手数以内の詰みを予算付きで調べる"],
  "引数": ["position: 手番側が攻め手の局面", "attacker_moves: 攻め手の上限", "budget: 残りのノード数"],
  "戻り値": ["plies: 詰みまでの手数。確定しなければ無し"],
  "副作用": ["budget を使った分だけ減らす"],
  "エラー": ["なし"]
} */
std::optional<int> find_forced_mate(const shogi::Position& position, int attacker_moves, std::uint64_t& budget) {
    Budget work{budget, 0, std::nullopt, false};
    const std::optional<int> result = mate_impl(position, attacker_moves, work);
    budget = work.node_limit - work.nodes;
    if (work.exhausted) {
        return std::nullopt;
    }
    return result;
}

/* {
  "責務": ["select_candidate: 根手の評価から、選択方式に従って1手を選ぶ"],
  "処理": ["1: 評価済みの候補だけを見る", "2: 方式ごとの許容帯を決める", "3: 方式ごとの順序の最小を取る", "4: 同点は seed から作る順序で決める"],
  "引数": ["candidates: 根手の評価", "options: 選択方式と閾値"],
  "戻り値": ["index: 選んだ候補の番号。評価済みが無ければ無し"],
  "副作用": ["なし"],
  "エラー": ["なし"]
} */
std::optional<std::size_t> select_candidate(const std::vector<CandidateTrace>& candidates,
                                            const ExpressOptions& options) {
    std::vector<std::size_t> pool;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        if (candidates[i].evaluated) {
            pool.push_back(i);
        }
    }
    if (pool.empty()) {
        return std::nullopt;
    }
    double max_p = 0.0;
    for (const std::size_t i : pool) {
        max_p = std::max(max_p, candidates[i].outcome.p_win);
    }

    const bool safe = options.mode == ExpressMode::SafeExpress;
    const double floor = safe ? options.safe_win_floor : options.win_confidence_floor;
    const double epsilon = safe ? 0.0 : options.epsilon_win;
    const bool express_like = options.mode == ExpressMode::Express || safe;
    // 速度を比べるのは、最大勝率が下限以上の時だけ（負けや互角では速度報酬を与えない）
    const bool speed_allowed = max_p >= floor;
    const double band_floor = express_like && speed_allowed ? std::max(max_p - epsilon, floor) : max_p - epsilon;

    using Key = std::array<double, 5>;
    std::optional<std::size_t> best;
    Key best_key{};
    for (const std::size_t i : pool) {
        const CandidateTrace& c = candidates[i];
        if (options.mode != ExpressMode::PureWinDistanceValue && c.outcome.p_win < band_floor) {
            continue;
        }
        const double tie = static_cast<double>(splitmix(options.seed ^ (static_cast<std::uint64_t>(i) + 1)) & 0xFFFFF);
        const double plies = c.win_distance.expected_plies;
        Key key{};
        switch (options.mode) {
        case ExpressMode::Express:
        case ExpressMode::SafeExpress:
            if (speed_allowed) {
                key = {plies, -c.forcingness, c.route_variance, -c.outcome.p_win, tie};
            } else {
                key = {-c.outcome.p_win, -static_cast<double>(c.material_cp), 0.0, 0.0, tie};
            }
            break;
        case ExpressMode::NoSpeedControl:
            key = {-c.outcome.p_win, -static_cast<double>(c.material_cp), 0.0, 0.0, tie};
            break;
        case ExpressMode::PureWinDistanceValue:
            key = {-(c.outcome.p_win - options.pure_speed_weight * plies), 0.0, 0.0, 0.0, tie};
            break;
        case ExpressMode::PureLexicographicSpeed:
            key = {plies, -c.outcome.p_win, 0.0, 0.0, tie};
            break;
        case ExpressMode::PureForcingness:
            key = {-c.outcome.p_win, -c.forcingness, 0.0, 0.0, tie};
            break;
        case ExpressMode::PureSurvivalHorizon:
            key = {-c.outcome.p_win, c.survival_horizon, 0.0, 0.0, tie};
            break;
        }
        if (!best || key < best_key) {
            best = i;
            best_key = key;
        }
    }
    return best;
}

/* {
  "責務": ["ExpressLemonEngine: 設定を保持して探索器を作る"],
  "引数": ["options: 特急レモン号の設定"],
  "戻り値": ["engine: 作った探索器"],
  "副作用": ["なし"],
  "エラー": ["minimax_depth が1未満、ノード上限が0、mate_attacker_moves が1未満、win_score_scale_cp が正でない、勝率の閾値が0から1の外ならinvalid_argument"]
} */
ExpressLemonEngine::ExpressLemonEngine(ExpressOptions options) : options_(options) {
    if (options_.minimax_depth < 1) {
        throw std::invalid_argument("minimax_depth must be at least 1");
    }
    if (options_.default_node_limit == 0 || options_.mate_node_limit == 0) {
        throw std::invalid_argument("node limits must be at least 1");
    }
    if (options_.mate_attacker_moves < 1) {
        throw std::invalid_argument("mate_attacker_moves must be at least 1");
    }
    if (!(options_.win_score_scale_cp > 0.0)) {
        throw std::invalid_argument("win_score_scale_cp must be positive");
    }
    const bool floor_ok = options_.win_confidence_floor >= 0.0 && options_.win_confidence_floor <= 1.0 &&
                          options_.safe_win_floor >= 0.0 && options_.safe_win_floor <= 1.0;
    if (!floor_ok) {
        throw std::invalid_argument("win floors must be in [0, 1]");
    }
}

/* {
  "責務": ["name: Engineの表示名（Registry ID）を返す"],
  "戻り値": ["name: 選択方式に対応する Registry ID"],
  "副作用": ["なし"],
  "エラー": ["なし"]
} */
std::string ExpressLemonEngine::name() const {
    return std::string(registry_id(options_.mode));
}

/* {
  "責務": ["search: 履歴無しで根手を選ぶ（千日手は判定しない）"],
  "引数": ["position: 探索する局面（変更しない）", "limits: 探索の制限"],
  "戻り値": ["result: 探索結果"],
  "副作用": ["なし"],
  "エラー": ["なし"]
} */
shogi::SearchResult ExpressLemonEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    return run_search(options_, position, limits, std::span<const shogi::Position>{}, false);
}

/* {
  "責務": ["history_aware: 千日手判定のため履歴を使うことを示す"],
  "戻り値": ["aware: 常に true"],
  "副作用": ["なし"],
  "エラー": ["なし"]
} */
bool ExpressLemonEngine::history_aware() const {
    return true;
}

/* {
  "責務": ["search: 履歴つきで根手を選ぶ。千日手を Core で判定する"],
  "処理": ["1: 履歴が空、または末尾が局面と一致しなければ拒否する", "2: 履歴を使って探索する"],
  "引数": ["request: 局面・制限・履歴"],
  "戻り値": ["result: 探索結果"],
  "副作用": ["なし"],
  "エラー": ["std::invalid_argument: 履歴が空、または末尾が局面と一致しない"]
} */
shogi::SearchResult ExpressLemonEngine::search(const shogi::SearchRequest& request) {
    if (request.history.positions.empty()) {
        throw std::invalid_argument("search request history must not be empty");
    }
    if (!shogi::detail::same_position(request.history.positions.back(), request.position)) {
        throw std::invalid_argument("search request history must end at the searched position");
    }
    return run_search(options_, request.position, request.limits, request.history.positions, true);
}

/* {
  "責務": ["relabel_counterfactual: 実戦の手と別手の結果から速さのラベルを作る"],
  "処理": ["1: 実戦の手の勝率が下限未満なら NotWinning", "2: 下限以上の手の最短を求める（無ければ実戦の手を基準にする）", "3: 最短の手が下限未満で安全な勝ちより短ければ罠の有無を立てる", "4: 実戦の手と安全な最短の差を求め、差が正なら SlowWin、そうでなければ FastestSafe"],
  "引数": ["played: 実戦の手の結果", "alternatives: 別手の結果", "floor: 勝率の下限"],
  "戻り値": ["relabel: ラベルと差"],
  "副作用": ["なし"],
  "エラー": ["なし"]
} */
CounterfactualRelabel relabel_counterfactual(const CounterfactualCandidate& played,
                                             const std::vector<CounterfactualCandidate>& alternatives, double floor) {
    CounterfactualRelabel result;
    if (played.p_win < floor) {
        result.label = SpeedLabel::NotWinning;
        return result;
    }
    std::optional<std::uint32_t> best_safe;
    std::optional<CounterfactualCandidate> shortest;
    for (const auto& alternative : alternatives) {
        if (!shortest || alternative.plies < shortest->plies) {
            shortest = alternative;
        }
        if (alternative.p_win >= floor && (!best_safe || alternative.plies < *best_safe)) {
            best_safe = alternative.plies;
        }
    }
    if (!best_safe) {
        best_safe = played.plies;
    }
    result.gap_plies = static_cast<int>(played.plies) - static_cast<int>(*best_safe);
    result.trap_shorter_exists = shortest && shortest->p_win < floor && shortest->plies < *best_safe;
    result.label = result.gap_plies > 0 ? SpeedLabel::SlowWin : SpeedLabel::FastestSafe;
    return result;
}

namespace {

/* {
  "責務": ["summarize: 勝ち手数の中央値と90パーセンタイルを最近傍順位で求める"],
  "引数": ["plies: 勝ち手数の列"],
  "戻り値": ["summary: 中央値と90パーセンタイル（空なら0）"]
} */
std::pair<double, double> summarize_plies(std::vector<std::uint32_t> plies) {
    if (plies.empty()) {
        return {0.0, 0.0};
    }
    std::sort(plies.begin(), plies.end());
    const auto rank = [&plies](double q) {
        const auto n = static_cast<double>(plies.size());
        const auto index = static_cast<std::size_t>(std::max(1.0, std::ceil(q * n))) - 1;
        return static_cast<double>(plies[index]);
    };
    return {rank(0.5), rank(0.9)};
}

/* {
  "責務": ["score_of: 対局集計の勝率（勝ち+引き分けの半分を対局数で割る）を求める"],
  "引数": ["sample: 対局集計"],
  "戻り値": ["score: 勝率。対局が無ければ0"]
} */
double score_of(const GateSample& sample) {
    const double games = static_cast<double>(sample.wins) + sample.draws + sample.losses;
    if (games <= 0.0) {
        return 0.0;
    }
    return (static_cast<double>(sample.wins) + 0.5 * static_cast<double>(sample.draws)) / games;
}
} // namespace

/* {
  "責務": ["evaluate_promotion_gate: 候補と基準の対局集計から、勝率を守ったまま勝ち手数が短くなったかを判定する"],
  "処理": ["1: 対局数が足りなければ不合格", "2: 勝率の低下が許容内か調べる", "3: 大敗率が上限以内か調べる", "4: 勝ち手数の中央値と90パーセンタイルが基準より短いか調べる"],
  "引数": ["candidate: 候補の集計", "baseline: 基準の集計", "thresholds: 閾値"],
  "戻り値": ["verdict: 判定結果と数値"],
  "副作用": ["なし"],
  "エラー": ["なし"]
} */
GateVerdict evaluate_promotion_gate(const GateSample& candidate, const GateSample& baseline,
                                    const GateThresholds& thresholds) {
    GateVerdict verdict;
    verdict.candidate_score = score_of(candidate);
    verdict.baseline_score = score_of(baseline);
    const auto cand_games = candidate.wins + candidate.draws + candidate.losses;
    const auto base_games = baseline.wins + baseline.draws + baseline.losses;
    const auto cand_summary = summarize_plies(candidate.win_plies);
    const auto base_summary = summarize_plies(baseline.win_plies);
    verdict.candidate_median_plies = cand_summary.first;
    verdict.candidate_p90_plies = cand_summary.second;
    verdict.baseline_median_plies = base_summary.first;
    verdict.baseline_p90_plies = base_summary.second;

    if (cand_games < thresholds.min_games || base_games < thresholds.min_games) {
        verdict.reason = "対局数が閾値未満";
    } else if (verdict.candidate_score < verdict.baseline_score - thresholds.score_tolerance) {
        verdict.reason = "勝率の低下が許容を超える";
    } else if (static_cast<double>(candidate.catastrophic_losses) / static_cast<double>(cand_games) >
               thresholds.max_catastrophic_loss_rate) {
        verdict.reason = "大敗率が上限を超える";
    } else if (candidate.win_plies.empty() || baseline.win_plies.empty()) {
        verdict.reason = "勝ち手数が無い";
    } else if (!(verdict.candidate_median_plies < verdict.baseline_median_plies &&
                 verdict.candidate_p90_plies <= verdict.baseline_p90_plies)) {
        verdict.reason = "勝ち手数が基準より短くなっていない";
    } else {
        verdict.pass = true;
        verdict.reason = "合格";
    }
    return verdict;
}

/* {
  "責務": ["make_express_lemon_participant: Registryに登録する特急レモン号の競技個体を作る"],
  "処理": ["1: family・層・種別・モデル参照を設定する", "2: 設定の各値から hash を作る", "3: 個体のIDを計算する"],
  "引数": ["options: 個体の設定"],
  "戻り値": ["participant: 設定hashとIDを設定した個体"],
  "副作用": ["なし"],
  "エラー": ["なし"]
} */
kadoka::best::Participant make_express_lemon_participant(const ExpressOptions& options) {
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::classical;
    participant.family = std::string(registry_id(options.mode));
    participant.layer = kadoka::best::LayerType::raw;
    participant.model_id = participant.family;
    participant.model_version = kExpressLemonVersion;
    participant.search_config_hash = kadoka::best::compute_config_hash({
        {"seed", std::to_string(options.seed)},
        {"epsilon_win", std::to_string(options.epsilon_win)},
        {"win_confidence_floor", std::to_string(options.win_confidence_floor)},
        {"safe_win_floor", std::to_string(options.safe_win_floor)},
        {"win_score_scale_cp", std::to_string(options.win_score_scale_cp)},
        {"long_tail_plies", std::to_string(options.long_tail_plies)},
        {"pure_speed_weight", std::to_string(options.pure_speed_weight)},
        {"minimax_depth", std::to_string(options.minimax_depth)},
        {"default_node_limit", std::to_string(options.default_node_limit)},
        {"mate_attacker_moves", std::to_string(options.mate_attacker_moves)},
        {"mate_node_limit", std::to_string(options.mate_node_limit)},
    });
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = kadoka::best::compute_config_hash({{"limit", "node_limit_only"}});
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

} // namespace kadoka::express_lemon
