#include "kadoka/expert_connection/connected_engine.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace kadoka::expert_connection {

/* {
  "責務": "is_tactical_position: 手番が王手されている、または王手をかける合法手があるかを判定する",
  "処理": ["1: 王手されていれば true", "2: 合法手を1つずつ進めて相手の王手を確かめる"],
  "引数": { "position": "局面" },
  "戻り値": "戦術局面なら true",
  "副作用": "なし",
  "エラー": "なし"
} */
bool is_tactical_position(const kadoka::shogi::Position& position) {
    if (kadoka::shogi::is_in_check(position, position.side_to_move()))
        return true;
    const auto moves = kadoka::shogi::generate_legal_moves(position);
    return std::any_of(moves.begin(), moves.end(), [&position](const auto& move) {
        const auto next = position.after_move(move);
        return kadoka::shogi::is_in_check(next, next.side_to_move());
    });
}

/* {
  "責務": "choose_route: 残量と戦術局面かと高速 expert の有無から経路を決める",
  "処理": ["1: 未登録なら All", "2: 短時間なら ShortTime", "3: 戦術局面なら Tactical", "4: それ以外は All"],
  "引数": { "remaining": "1手の残量", "tactical": "戦術局面か", "has_fast_expert": "高速 expert の有無" },
  "戻り値": "経路",
  "副作用": "なし",
  "エラー": "なし"
} */
RouteKind choose_route(const std::chrono::milliseconds remaining, const bool tactical, const bool has_fast_expert) {
    if (!has_fast_expert)
        return RouteKind::All;
    if (remaining.count() <= kShortTimeMs)
        return RouteKind::ShortTime;
    return tactical ? RouteKind::Tactical : RouteKind::All;
}

/* {
  "責務": "register_expert: expert を登録する",
  "処理": ["1: 識別子と探索が空でなく、識別子が重複しないことを確かめる", "2: 追加する"],
  "引数": { "expert_id": "識別子", "search": "探索" },
  "戻り値": "なし",
  "副作用": "登録を追加する",
  "エラー": "不正な登録は std::invalid_argument"
} */
void ConnectedExpertEngine::register_expert(std::string expert_id, ExpertSearch search) {
    if (expert_id.empty() || !search)
        throw std::invalid_argument("expert の識別子と探索は空にできません");
    for (const auto& expert : experts_) {
        if (expert.id == expert_id)
            throw std::invalid_argument("expert の識別子が重複しています");
    }
    experts_.push_back(Registered{std::move(expert_id), std::move(search)});
}

/* {
  "責務": "set_stop_token: 取消しの通知を保持する",
  "引数": { "stop": "取消しの通知" },
  "戻り値": "なし",
  "副作用": "通知を置き換える",
  "エラー": "なし"
} */
void ConnectedExpertEngine::set_stop_token(std::stop_token stop) {
    stop_ = std::move(stop);
}

/* {
  "責務": "decisions: 判断の記録を返す",
  "引数": {},
  "戻り値": "記録の参照",
  "副作用": "なし",
  "エラー": "なし"
} */
const std::vector<DecisionRecord>& ConnectedExpertEngine::decisions() const {
    return decisions_;
}

/* {
  "責務": "name: Engine の名前を返す",
  "引数": {},
  "戻り値": "名前",
  "副作用": "なし",
  "エラー": "なし"
} */
std::string ConnectedExpertEngine::name() const {
    return "merry_slime_expert_connection";
}

/* {
  "責務": "search: 経路を決めて expert を呼び、根の証拠を記録して着手を返す",
  "処理": [
    "1: 合法手が無ければ投了",
    "2: 経路を決め、対象の expert の呼び出し口を作る（非合法な根手・不正な値は失敗にする）",
    "3: run_experts で呼び、選ぶ。選べなければ最初の合法手",
    "4: 記録する"
  ],
  "引数": { "position": "局面", "limits": "1手の制限" },
  "戻り値": "着手",
  "副作用": "expert を呼び、記録を追加する",
  "エラー": "時間制限が負なら std::invalid_argument"
} */
kadoka::shogi::SearchResult ConnectedExpertEngine::search(const kadoka::shogi::Position& position,
                                                          const kadoka::shogi::SearchLimits& limits) {
    kadoka::shogi::SearchResult answer;
    const auto moves = kadoka::shogi::generate_legal_moves(position);
    if (moves.empty()) {
        answer.action = kadoka::shogi::EngineAction::Resign;
        return answer;
    }

    const auto remaining = limits.time_limit.value_or(std::chrono::milliseconds(kDefaultRemainingMs));
    const bool has_fast = std::any_of(experts_.begin(), experts_.end(),
                                      [](const auto& expert) { return expert.id == kYukimuraExpertId; });

    DecisionRecord record;
    record.sfen = position.to_sfen();
    record.route = choose_route(remaining, is_tactical_position(position), has_fast);

    std::vector<ExpertEntry> entries;
    for (const auto& expert : experts_) {
        if (record.route != RouteKind::All && expert.id != kYukimuraExpertId)
            continue;
        entries.push_back(ExpertEntry{
            expert.id, [&expert, &position, &limits](const kadoka::shogi::SearchLimits& share, std::stop_token stop) {
                auto child = share;
                child.depth_limit = limits.depth_limit;
                auto evidence = expert.search(position, child, stop);
                /* Core の合法手に無い根手と不正な値は、この expert の失敗にする。 */
                const bool missing = evidence.move.empty() && evidence.stop == StopReason::Completed;
                const bool illegal =
                    !evidence.move.empty() && !kadoka::shogi::move_from_usi(position, evidence.move).has_value();
                if (missing || illegal || !std::isfinite(evidence.score))
                    throw std::runtime_error("expert の根の証拠が不正です");
                return evidence;
            }});
    }

    std::optional<RootEvidence> chosen;
    if (!entries.empty()) {
        RunOptions options;
        options.stop = stop_;
        record.run = run_experts(BudgetInput{remaining, limits.node_limit, entries.size()}, entries, options);
        chosen = select_root_evidence(record.run);
    }

    if (chosen) {
        /* 呼び出し口で合法性を確認済み。 */
        answer.best_move = *kadoka::shogi::move_from_usi(position, chosen->move);
        answer.depth = chosen->completed_depth;
        if (chosen->scale == ScoreScale::Centipawn) {
            constexpr double kLimit = std::numeric_limits<std::int32_t>::max();
            answer.score_cp = static_cast<std::int32_t>(std::clamp(chosen->score, -kLimit, kLimit));
        }
        record.chosen_expert = chosen->expert_id;
        answer.info = "expert " + chosen->expert_id;
    } else {
        answer.best_move = moves.front();
        record.used_fallback = true;
        answer.info = "expert fallback";
    }
    for (const auto& item : record.run.records)
        answer.nodes += item.nodes;
    record.move = kadoka::shogi::move_to_usi(answer.best_move);
    decisions_.push_back(std::move(record));
    return answer;
}

} /* namespace kadoka::expert_connection */
