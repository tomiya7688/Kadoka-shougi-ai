#include "kadoka/information_gain/information_gain_engine.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::information_gain {

namespace {

// 時間上限を確認する間隔（ノード数）。時刻の取得を毎ノードでは行わない
constexpr std::uint64_t kClockCheckInterval = 256;

/* {
  "責務": { "SearchBudget": "1回の根手探索で使うノード数と時間の上限を保持する" },
  "フィールド": {
    "node_limit": "ノード数の上限",
    "nodes": "使ったノード数",
    "deadline": "時間上限の時刻（空なら時間制限なし）",
    "exhausted": "上限に達したか、中断されたか",
    "cancel": "中断の旗（空なら中断なし）"
  }
} */
struct SearchBudget {
    std::uint64_t node_limit = 0;
    std::uint64_t nodes = 0;
    std::optional<std::chrono::steady_clock::time_point> deadline{};
    bool exhausted = false;
    const std::atomic<bool>* cancel = nullptr;
};

/* {
  "責務": { "charge_node": "中断・時間・ノード上限を確認してノードを1つ数える" },
  "引数": { "budget": "探索の予算" },
  "戻り値": { "ok": "探索を続けてよければ真" },
  "副作用": "budget.nodes と budget.exhausted を書き換える",
  "エラー": "なし"
} */
bool charge_node(SearchBudget& budget) {
    if (budget.exhausted || budget.nodes >= budget.node_limit || (budget.cancel && budget.cancel->load())) {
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
  "責務": { "negamax": "固定深さのminimaxで局面の手番側の評価を求める（αβ剪定なし）" },
  "処理": [
    "上限に達していれば打ち切る",
    "ノードを数え、時間上限は一定間隔で確認する",
    "合法手が無ければ詰み点、深さ0なら評価関数の値を返す",
    "子の値の最大を返す"
  ],
  "引数": {
    "position": "局面",
    "depth": "残りの深さ",
    "ply": "根からの手数",
    "evaluator": "評価関数",
    "budget": "探索の予算"
  },
  "戻り値": { "score": "手番側の視点の評価値。予算切れの時は値が無意味なので budget.exhausted を見る" },
  "副作用": "budget.nodes と budget.exhausted を書き換える",
  "補足": ["tabu の同名関数と同じ仕様。共通化は別Issueで扱う（#555）"]
} */
int negamax(const shogi::Position& position, int depth, int ply, const alpha_beta::Evaluator& evaluator,
            SearchBudget& budget) {
    if (!charge_node(budget)) {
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
        const shogi::Position child = position.after_move(move);
        const int score = -negamax(child, depth - 1, ply + 1, evaluator, budget);
        if (budget.exhausted) {
            return 0;
        }
        if (score > best) {
            best = score;
        }
    }
    return best;
}

/* {
  "責務": { "tactical_order": "合法手を戦術手（駒取り・王手・成り）が先になるように並べる" },
  "引数": { "position": "局面", "moves": "並べる合法手" },
  "戻り値": { "ordered": "優先度の高い順の指し手（同点は元の順序）" },
  "処理": ["駒取りは取る駒の価値の順、王手、成りを加点して安定ソートする"],
  "副作用": "なし",
  "エラー": "なし"
} */
std::vector<shogi::Move> tactical_order(const shogi::Position& position, const std::vector<shogi::Move>& moves) {
    std::vector<std::pair<int, shogi::Move>> scored;
    scored.reserve(moves.size());
    for (const shogi::Move& move : moves) {
        const shogi::Position child = position.after_move(move);
        int priority = 0;
        const auto index = static_cast<std::size_t>((move.to.rank - 1) * 9 + (move.to.file - 1));
        const shogi::PieceType captured = position.board()[index].type;
        if (captured != shogi::PieceType::None) {
            priority += 100 + static_cast<int>(captured);
        }
        if (shogi::is_in_check(child, child.side_to_move())) {
            priority += 50;
        }
        if (move.promote) {
            priority += 20;
        }
        scored.emplace_back(priority, move);
    }
    std::stable_sort(scored.begin(), scored.end(),
                     [](const auto& lhs, const auto& rhs) { return lhs.first > rhs.first; });
    std::vector<shogi::Move> ordered;
    ordered.reserve(scored.size());
    for (const auto& entry : scored) {
        ordered.push_back(entry.second);
    }
    return ordered;
}

/* {
  "責務": { "RootBranch": "根手1つの展開状況（応手の一覧と次に読む位置）を保持する" },
  "フィールド": {
    "expanded": "応手を生成したか",
    "replies": "戦術順の相手の応手",
    "next": "次に読む応手の位置",
    "exhausted": "読み残しが無いか"
  }
} */
struct RootBranch {
    bool expanded = false;
    std::vector<shogi::Move> replies{};
    std::size_t next = 0;
    bool exhausted = false;
};

/* {
  "責務": { "make_info": "探索の結果を人間向けの1行の説明にする" },
  "引数": {
    "options": "探索の設定",
    "result": "情報獲得優先度の探索の結果",
    "fallback": "合法fallbackを返したか",
    "cancelled": "中断されたか"
  },
  "戻り値": { "info": "1行の説明" },
  "処理": ["設定・評価回数・停止理由を連結する。評価が無い時は stop=fallback とする"]
} */
std::string make_info(const InformationGainPriorityOptions& options, const SearchResult& result, bool fallback,
                      bool cancelled) {
    std::string stop = "expansion_limit";
    if (cancelled) {
        stop = "cancelled";
    } else if (fallback) {
        stop = "fallback";
    } else if (result.stop == StopReason::AllExhausted) {
        stop = "all_explored";
    } else if (result.stop == StopReason::BudgetExhausted || result.stop == StopReason::Cancelled) {
        stop = "budget_exhausted";
    }
    return std::string("information_gain_priority_search max_expansions=") + std::to_string(options.max_expansions) +
           " expansions=" + std::to_string(result.expansions) + " stop=" + stop;
}

} // namespace

/* {
  "責務": { "InformationGainPrioritySearchEngine": "探索の設定を保持して探索器を作る" },
  "引数": { "options": "探索の設定" },
  "戻り値": { "engine": "作った探索器" },
  "副作用": "なし",
  "エラー": "minimax_depth が1未満、default_node_limit が1未満、prior_variance が0以下または有限でない時は std::invalid_argument"
} */
InformationGainPrioritySearchEngine::InformationGainPrioritySearchEngine(InformationGainPriorityOptions options)
    : options_(options) {
    if (options_.minimax_depth < 1) {
        throw std::invalid_argument("minimax_depth must be at least 1");
    }
    if (options_.default_node_limit < 1) {
        throw std::invalid_argument("default_node_limit must be at least 1");
    }
    if (!std::isfinite(options_.prior_variance) || options_.prior_variance <= 0.0) {
        throw std::invalid_argument("prior_variance must be a positive finite value");
    }
}

/* {
  "責務": { "name": "Engine の表示名（識別子）を返す" },
  "戻り値": { "name": "information_gain_priority_search" },
  "副作用": "なし",
  "エラー": "なし"
} */
std::string InformationGainPrioritySearchEngine::name() const {
    return kInformationGainPriorityId;
}

/* {
  "責務": { "search": "局面の根手を情報獲得優先度の探索で選ぶ" },
  "処理": [
    "合法手を生成し、無ければ詰み相当の結果を返す",
    "根手を戦術順に並べ、1回の評価で未探索の応手を1つ読む（初回の展開は1ノードと数える）",
    "根手の値は読んだ応手の最小にし、未訪問の根手を先に調べる",
    "評価が1つも得られなければ合法手の先頭を返す（合法fallback）"
  ],
  "引数": {
    "position": "探索する局面（変更しない）",
    "limits": "探索の制限（node_limit・time_limit・depth_limit）"
  },
  "戻り値": { "result": "合法手・評価値（手番側の視点）・ノード数・深さ・説明" },
  "副作用": "なし（局面は変更しない）",
  "エラー": "なし"
} */
shogi::SearchResult InformationGainPrioritySearchEngine::search(const shogi::Position& position,
                                                                const shogi::SearchLimits& limits) {
    shogi::SearchResult out;
    const auto legal = shogi::generate_legal_moves(position);
    if (legal.empty()) {
        out.score_cp = -alpha_beta::kMateScore;
        out.info = "information_gain_priority_search no_legal_moves";
        return out;
    }

    const int depth = std::max(1, limits.depth_limit ? static_cast<int>(*limits.depth_limit) : options_.minimax_depth);
    SearchBudget budget;
    budget.node_limit =
        limits.node_limit ? *limits.node_limit : static_cast<std::uint64_t>(options_.default_node_limit);
    if (limits.time_limit) {
        budget.deadline = std::chrono::steady_clock::now() + *limits.time_limit;
    }
    budget.cancel = &cancel_;
    const alpha_beta::MaterialEvaluator evaluator;

    const auto root_moves = tactical_order(position, legal);
    std::vector<CandidateStats> candidates(root_moves.size());
    for (CandidateStats& candidate : candidates) {
        candidate.variance = options_.prior_variance;
    }
    std::vector<RootBranch> branches(root_moves.size());
    // 根手ごとの値（読んだ応手の最小）。run_search の Minimum と同じ値を持つ
    std::vector<std::optional<int>> scores(root_moves.size());

    const SampleFunction sample = [&](std::size_t index) -> std::optional<double> {
        if (budget.deadline && std::chrono::steady_clock::now() >= *budget.deadline) {
            return std::nullopt;
        }
        RootBranch& branch = branches[index];
        const shogi::Position child = position.after_move(root_moves[index]);
        if (!branch.expanded && depth > 1) {
            branch.replies = tactical_order(child, shogi::generate_legal_moves(child));
        }
        int value = 0;
        if (branch.replies.empty()) {
            // 深さ1か相手に合法手が無い場合は、子の局面だけで値が確定する
            value = -negamax(child, depth - 1, 1, evaluator, budget);
        } else {
            if (!branch.expanded && !charge_node(budget)) {
                return std::nullopt;
            }
            value = negamax(child.after_move(branch.replies[branch.next]), depth - 2, 2, evaluator, budget);
        }
        if (budget.exhausted) {
            return std::nullopt;
        }
        branch.expanded = true;
        ++branch.next;
        branch.exhausted = branch.next >= branch.replies.size();
        scores[index] = scores[index] ? std::min(*scores[index], value) : value;
        return static_cast<double>(value);
    };

    SearchConfig config;
    config.budget = static_cast<double>(options_.max_expansions);
    config.max_expansions = options_.max_expansions;
    config.prior_variance = options_.prior_variance;
    config.backup = Backup::Minimum;
    config.selection = options_.selection;
    config.unvisited_first = true;
    config.exhausted = [&](std::size_t index) { return branches[index].exhausted; };
    const SearchResult result = run_search(candidates, config, sample);

    out.nodes = budget.nodes;
    out.depth = static_cast<unsigned>(depth);
    if (result.best_index) {
        out.best_move = root_moves[*result.best_index];
        out.score_cp = *scores[*result.best_index];
    } else {
        // 評価が1つも得られなかった時は、合法手の先頭を返す（合法fallback）
        out.best_move = legal.front();
        out.score_cp = 0;
    }
    out.info = make_info(options_, result, !result.best_index, cancel_.load());
    return out;
}

/* {
  "責務": { "make_information_gain_participant": "設定とモデル版を持つ競技個体を作る" },
  "引数": { "options": "探索の設定" },
  "戻り値": { "participant": "設定hashとIDを設定した個体" },
  "副作用": "なし",
  "エラー": "なし"
} */
kadoka::best::Participant make_information_gain_participant(const InformationGainPriorityOptions& options) {
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::classical;
    participant.family = kInformationGainPriorityId;
    participant.layer = kadoka::best::LayerType::raw;
    participant.model_id = kInformationGainPriorityId;
    participant.model_version = "v1";
    participant.search_config_hash = kadoka::best::compute_config_hash({
        {"max_expansions", std::to_string(options.max_expansions)},
        {"minimax_depth", std::to_string(options.minimax_depth)},
        {"default_node_limit", std::to_string(options.default_node_limit)},
        {"prior_variance", std::to_string(options.prior_variance)},
        {"selection", options.selection == Selection::RoundRobin ? "round_robin" : "information_gain"},
    });
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = kadoka::best::compute_config_hash({{"limit", "node_limit_only"}});
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

} // namespace kadoka::information_gain
