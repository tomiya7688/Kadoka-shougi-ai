#include "kadoka/snail/snail_engine.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::snail {

namespace {

/* 時間上限を確認する間隔（ノード数）。時刻の取得を毎ノードでは行わない */
constexpr std::uint64_t kClockCheckInterval = 256;

/*
{
  "責務": "1回の根手探索で使うノード数と時間の上限を保持する",
  "フィールド": {
    "node_limit": "ノード数の上限",
    "nodes": "使ったノード数",
    "deadline": "時間上限の時刻（空なら時間制限なし）",
    "exhausted": "上限に達したか"
  }
}
*/
struct SearchBudget {
    std::uint64_t node_limit = 0;
    std::uint64_t nodes = 0;
    std::optional<std::chrono::steady_clock::time_point> deadline{};
    const std::atomic<bool>* cancel = nullptr;
    bool exhausted = false;
    bool cancelled = false;
};

/*
{
  "責務": "固定深さの minimax で局面の手番側の評価を求める（αβ剪定なし）",
  "処理": [
    "上限に達していれば打ち切る",
    "ノードを数え、時間上限を定期的に確かめる",
    "合法手が無ければ詰み点、深さ0なら評価関数の値",
    "子の値の最大を返す"
  ],
  "引数": { "position": "局面", "depth": "残りの深さ", "ply": "根からの手数", "evaluator": "評価関数", "budget": "予算" },
  "戻り値": { "score": "手番側の視点の評価値。予算切れの時は budget.exhausted を見る" }
}
*/
int negamax(const shogi::Position& position, int depth, int ply, const alpha_beta::Evaluator& evaluator,
            SearchBudget& budget) {
    if (budget.exhausted) {
        return 0;
    }
    /* 取り消しフラグが立っていれば、予算切れと同じく打ち切る（完了した評価だけで選ぶ） */
    if (budget.cancel != nullptr && budget.cancel->load()) {
        budget.cancelled = true;
        budget.exhausted = true;
        return 0;
    }
    if (budget.nodes >= budget.node_limit) {
        budget.exhausted = true;
        return 0;
    }
    ++budget.nodes;
    if (budget.deadline && budget.nodes % kClockCheckInterval == 0 &&
        std::chrono::steady_clock::now() >= *budget.deadline) {
        budget.exhausted = true;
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
        best = std::max(best, score);
    }
    return best;
}

/*
{
  "責務": "履歴の進展比から window の係数を求める（Progress Constraint）",
  "処理": [
    "進展を見ない設定、または履歴が2未満なら 1",
    "直近 progress_window 手の局面のうち、履歴に無い（新規の）局面の割合を求める",
    "割合が progress_min_ratio 以上なら 1、未満なら progress_decay"
  ],
  "引数": { "history": "履歴（末尾が根局面）", "options": "調整値" },
  "戻り値": { "factor": "0以上1以下の係数" }
}
*/
double window_progress_factor(const std::vector<shogi::Position>& history, const SnailOptions& options) {
    if (!options.terms.progress || history.size() < 2 || options.progress_window == 0) {
        return 1.0;
    }
    const std::size_t last = history.size() - 1;
    const std::size_t span = std::min(options.progress_window, last);
    std::size_t progress = 0;
    for (std::size_t k = last - span + 1; k <= last; ++k) {
        const bool seen =
            std::any_of(history.begin(), history.begin() + static_cast<std::ptrdiff_t>(k),
                        [&](const shogi::Position& past) { return shogi::detail::same_position(past, history[k]); });
        if (!seen) {
            ++progress;
        }
    }
    const double ratio = static_cast<double>(progress) / static_cast<double>(span);
    return ratio >= options.progress_min_ratio ? 1.0 : options.progress_decay;
}

/*
{
  "責務": "variant の項の組と設定の項の組の積集合を作る",
  "引数": { "objective": "目的関数の設定", "variant": "公式AIの variant" },
  "戻り値": { "objective": "有効な項だけを残した設定" }
}
*/
SnailOptions effective_objective(SnailOptions objective, SnailVariant variant) {
    const TermMask mask = terms_for(variant);
    objective.terms.long_bonus = objective.terms.long_bonus && mask.long_bonus;
    objective.terms.escape = objective.terms.escape && mask.escape;
    objective.terms.familiarity = objective.terms.familiarity && mask.familiarity;
    objective.terms.safe_delay = objective.terms.safe_delay && mask.safe_delay;
    objective.terms.progress = objective.terms.progress && mask.progress;
    return objective;
}

/*
{
  "責務": "既定の知識モデルを1つ用意する（空の指定の時に使う）",
  "戻り値": { "model": "NeutralKnowledgeModel の共有ポインタ" }
}
*/
std::shared_ptr<const OpponentKnowledgeModel> default_knowledge() {
    return std::make_shared<NeutralKnowledgeModel>();
}

} /* namespace */

/*
{
  "責務": "variant に対応する Registry ID を返す",
  "引数": { "variant": "公式AIの variant" },
  "戻り値": { "id": "Registry ID" }
}
*/
std::string_view snail_registry_id(SnailVariant variant) {
    switch (variant) {
    case SnailVariant::Full:
        return "snail_long_game_v1";
    case SnailVariant::LongWinDistance:
        return "pure_long_win_distance_v1";
    case SnailVariant::DomainEscape:
        return "pure_domain_escape_v1";
    case SnailVariant::FamiliarityDecay:
        return "pure_familiarity_decay_v1";
    case SnailVariant::SafeDelay:
        return "pure_safe_delay_v1";
    }
    return "snail_long_game_v1";
}

/*
{
  "責務": "探索の設定を保持して探索器を作る",
  "引数": { "options": "探索の設定" },
  "戻り値": { "engine": "作った探索器" },
  "エラー": { "std::invalid_argument": "目的関数の設定が範囲外、minimax_depth が1未満、default_node_limit が1未満" }
}
*/
SnailEngine::SnailEngine(SnailEngineOptions options) : options_(std::move(options)) {
    validate_options(options_.objective);
    if (options_.minimax_depth < 1) {
        throw std::invalid_argument("minimax_depth must be at least 1");
    }
    if (options_.default_node_limit < 1) {
        throw std::invalid_argument("default_node_limit must be at least 1");
    }
    if (!options_.knowledge) {
        options_.knowledge = default_knowledge();
    }
    objective_ = effective_objective(options_.objective, options_.variant);
}

/*
{
  "責務": "Engine の表示名（Registry ID）を返す",
  "戻り値": { "name": "variant に対応する Registry ID" }
}
*/
std::string SnailEngine::name() const {
    return std::string(snail_registry_id(options_.variant));
}

/*
{
  "責務": "履歴なしで根手を選ぶ。履歴は局面1つとして扱う",
  "引数": { "position": "探索する局面（変更しない）", "limits": "探索の制限" },
  "戻り値": { "result": "合法手・評価値・ノード数・深さ・説明" }
}
*/
shogi::SearchResult SnailEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    const std::vector<shogi::Position> history{position};
    return search(shogi::SearchRequest{position, limits, shogi::SearchHistoryView{history}});
}

/*
{
  "責務": "履歴つきで根手を選ぶ。千日手の判定と進展の判定に履歴を使う",
  "処理": [
    "合法手を生成する。無ければ詰みを返す",
    "各根手を minimax で評価し、千日手・連続王手・新規性・領域と知識の変化を調べる",
    "予算切れの時は完了した評価だけを使う",
    "select_snail_move で手を選ぶ。評価が無ければ最初の合法手を返す"
  ],
  "引数": { "request": "局面・制限・履歴" },
  "戻り値": { "result": "合法手・評価値・ノード数・深さ・説明" },
  "エラー": { "std::invalid_argument": "履歴の末尾が局面と一致しない" }
}
*/
shogi::SearchResult SnailEngine::search(const shogi::SearchRequest& request) {
    const shogi::Position& root = request.position;
    shogi::SearchResult out;
    const auto root_moves = shogi::generate_legal_moves(root);
    if (root_moves.empty()) {
        out.score_cp = -alpha_beta::kMateScore;
        out.info = std::string(snail_registry_id(options_.variant)) + " no_legal_moves";
        return out;
    }

    std::vector<shogi::Position> history(request.history.positions.begin(), request.history.positions.end());
    if (history.empty()) {
        history.push_back(root);
    } else if (!shogi::detail::same_position(history.back(), root)) {
        throw std::invalid_argument("search history must end at the searched position");
    }

    const int depth = request.limits.depth_limit ? std::max(1, static_cast<int>(*request.limits.depth_limit))
                                                 : options_.minimax_depth;
    SearchBudget budget;
    budget.node_limit = request.limits.node_limit ? *request.limits.node_limit
                                                  : static_cast<std::uint64_t>(options_.default_node_limit);
    if (request.limits.time_limit) {
        budget.deadline = std::chrono::steady_clock::now() + *request.limits.time_limit;
    }
    budget.cancel = options_.cancel;
    const alpha_beta::MaterialEvaluator evaluator;
    const OpponentKnowledgeModel& knowledge = *options_.knowledge;
    const int root_cp = evaluator.evaluate(root);
    const double root_affinity = knowledge.affinity(root);
    const double root_familiarity = knowledge.familiarity(root);

    std::vector<CandidateFacts> facts;
    facts.reserve(root_moves.size());
    for (std::size_t index = 0; index < root_moves.size(); ++index) {
        const shogi::Position child = root.after_move(root_moves[index]);
        CandidateFacts fact;
        fact.index = index;
        fact.root_cp = root_cp;
        fact.score_cp = -negamax(child, depth - 1, 1, evaluator, budget);
        if (budget.exhausted) {
            break;
        }

        std::vector<shogi::Position> with_child = history;
        with_child.push_back(child);
        const shogi::RepetitionResult repetition = shogi::adjudicate_repetition(with_child);
        fact.draw = repetition.status == shogi::RepetitionStatus::Draw;
        if (root.side_to_move() == shogi::Color::Black) {
            fact.perpetual_loss = repetition.status == shogi::RepetitionStatus::BlackLosesPerpetualCheck;
        } else {
            fact.perpetual_loss = repetition.status == shogi::RepetitionStatus::WhiteLosesPerpetualCheck;
        }
        fact.novel = !std::any_of(history.begin(), history.end(), [&](const shogi::Position& past) {
            return shogi::detail::same_position(past, child);
        });
        fact.structure_changed = material_structure_changed(root, child);
        fact.escape = root_affinity - knowledge.affinity(child);
        fact.familiarity_drop = root_familiarity - knowledge.familiarity(child);
        fact.king_safety_drop = king_safety_drop(root, child);
        facts.push_back(fact);
    }

    /* 詰みが見つかっているのに、詰みでない手を選ぶ手を延期扱いにする */
    const bool mate_found = std::any_of(facts.begin(), facts.end(), [](const CandidateFacts& fact) {
        return fact.score_cp >= alpha_beta::kMateScore / 2;
    });
    for (CandidateFacts& fact : facts) {
        fact.mate_postponed = mate_found && fact.score_cp < alpha_beta::kMateScore / 2;
    }

    out.nodes = budget.nodes;
    out.depth = static_cast<unsigned>(depth);
    const std::string id(snail_registry_id(options_.variant));
    const SelectionContext context{root.ply() + 1, window_progress_factor(history, objective_)};
    const std::optional<std::size_t> chosen = select_snail_move(facts, objective_, context);
    const std::string stop = budget.cancelled ? "cancel" : (budget.exhausted ? "budget_exhausted" : "completed");
    if (chosen) {
        const CandidateFacts& picked = facts[*chosen];
        out.best_move = root_moves[picked.index];
        out.score_cp = picked.score_cp;
        out.info = id + " stop=" + stop + " evaluated=" + std::to_string(facts.size()) +
                   " of=" + std::to_string(root_moves.size()) +
                   " window_factor=" + std::to_string(context.window_progress_factor) +
                   " pwin_proxy_cp=" + std::to_string(picked.score_cp);
    } else {
        /* 評価が1つも終わらなかった時は、合法手の先頭を返す（合法 fallback） */
        out.best_move = root_moves.front();
        out.score_cp = 0;
        out.info = id + " stop=fallback reason=" + stop + " evaluated=0 of=" + std::to_string(root_moves.size());
    }
    return out;
}

/*
{
  "責務": "履歴を使うことを示す",
  "戻り値": { "aware": "true" }
}
*/
bool SnailEngine::history_aware() const {
    return true;
}

/*
{
  "責務": "Registry に登録する Snail の競技個体を作る",
  "処理": [
    "family と model_id に variant の Registry ID を入れ、種別 classical・層 raw にする",
    "目的関数の調整値と探索設定を search_config_hash に入れる",
    "orchestrator と時間設定の hash を作り、個体 ID を生成する"
  ],
  "引数": { "variant": "公式AIの variant" },
  "戻り値": { "participant": "設定 hash と ID を設定した個体" }
}
*/
best::Participant make_snail_participant(SnailVariant variant) {
    const SnailEngineOptions defaults{};
    const SnailOptions objective = effective_objective(defaults.objective, variant);
    const std::string id(snail_registry_id(variant));

    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = id;
    participant.layer = best::LayerType::raw;
    participant.model_id = id;
    participant.model_version = "v1";
    participant.search_config_hash = best::compute_config_hash({
        {"epsilon_win_cp", std::to_string(objective.epsilon_win_cp)},
        {"alpha", std::to_string(objective.alpha)},
        {"tau_ply", std::to_string(objective.tau_ply)},
        {"advantage_max_drop_cp", std::to_string(objective.advantage_max_drop_cp)},
        {"draw_penalty", std::to_string(objective.draw_penalty)},
        {"escape_weight", std::to_string(objective.escape_weight)},
        {"familiarity_weight", std::to_string(objective.familiarity_weight)},
        {"progress_decay", std::to_string(objective.progress_decay)},
        {"progress_window", std::to_string(objective.progress_window)},
        {"progress_min_ratio", std::to_string(objective.progress_min_ratio)},
        {"term_long_bonus", objective.terms.long_bonus ? "on" : "off"},
        {"term_escape", objective.terms.escape ? "on" : "off"},
        {"term_familiarity", objective.terms.familiarity ? "on" : "off"},
        {"term_safe_delay", objective.terms.safe_delay ? "on" : "off"},
        {"term_progress", objective.terms.progress ? "on" : "off"},
        {"minimax_depth", std::to_string(defaults.minimax_depth)},
        {"default_node_limit", std::to_string(defaults.default_node_limit)},
        {"knowledge", "neutral_unconnected_issue_344"},
    });
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = best::compute_config_hash({{"limit", "node_or_time_limit"}});
    participant.id = best::participant_id(participant);
    return participant;
}

} /* namespace kadoka::snail */
