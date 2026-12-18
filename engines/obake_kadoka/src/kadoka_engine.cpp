#include "kadoka/obake_kadoka/kadoka_engine.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/obake_kadoka/kadoka_move_util.hpp"

#include <exception>
#include <utility>

namespace kadoka::shogi::obake_kadoka {
namespace {

/* {
  "責務": { "is_initial_position": "局面が対局の初期局面かを判定する（新しい対局の合図）" },
  "処理": ["手数が初期局面と同じかを見る", "盤面・持ち駒・手番が初期局面と一致するかを見る"],
  "引数": { "position": "判定する局面" },
  "戻り値": { "initial": "初期局面なら true" },
  "補足": ["Engine::search は履歴を受け取らないため、初期局面の出現で対局の開始を判断する"]
} */
bool is_initial_position(const Position& position) {
    const Position start = Position::startpos();
    return position.ply() == start.ply() && detail::same_position(position, start);
}

/* {
  "責務": { "was_accepted": "直前の提案が Core に受理されて今の局面になったかを判定する" },
  "処理": [
    "直前の局面に提案の手を適用した結果を作る",
    "今の局面と盤面・持ち駒・手番が一致するかを比べる",
    "適用できない時は受理とみなさない"
  ],
  "引数": { "pending": "直前の提案", "position": "今の局面" },
  "戻り値": { "accepted": "受理されたと判断できれば true" },
  "補足": ["適用の失敗は例外として扱わず、判断不能（受理扱いにしない）とする"]
} */
bool was_accepted(const Position& previous, const Move& move, const Position& position) {
    try {
        const Position next = previous.after_move(move);
        return detail::same_position(next, position);
    } catch (const std::exception&) {
        return false;
    }
}

/* {
  "責務": { "is_drop_mate": "歩打ちが打ち歩詰め（王手で相手に合法手が無い）かを、Core の合法手判定で調べる" },
  "処理": [
    "歩を打つ手を局面に適用する",
    "適用後の局面で相手の合法手を Core（generate_legal_moves）で数える",
    "王手で合法手が無ければ打ち歩詰めとする"
  ],
  "引数": { "position": "打つ前の局面", "move": "候補の歩打ち" },
  "戻り値": { "mate": "打ち歩詰めなら true" },
  "エラー": { "なし": "適用できない手は打ち歩詰めとみなさない（false）" },
  "補足": ["Core の合法手判定は、王手をかける歩打ちだけに使う（探索全体の合法手生成は使わない）"]
} */
bool is_drop_mate(const Position& position, const Move& move) {
    try {
        const Position next = position.after_move(move);
        return generate_legal_moves(next).empty();
    } catch (const std::exception&) {
        return false;
    }
}

} // namespace

KadokaEngine::KadokaEngine(KadokaConfig config) : config_(std::move(config)), rng_(config_.seed) {
    validate_kadoka_config(config_);
}

std::string KadokaEngine::name() const {
    return "obake_kadoka";
}

SearchResult KadokaEngine::search(const Position& position, const SearchLimits& limits) {
    // 時間と深さは使わない。時間切れは Runtime の共通処理が扱う
    static_cast<void>(limits);

    // 直前の提案と同じ局面が来たら、Runtime がその手を拒否して同じ手番で再計算を求めている
    const bool rejected = pending_.has_value() && detail::same_position(pending_->position, position);

    trace_ = KadokaThoughtTrace{};
    trace_.engine_version = kKadokaVersion;
    trace_.seed = config_.seed;

    if (rejected) {
        ++stats_.illegal;
        if (config_.episode_memory_enabled) {
            memory_.record_rejected(pending_->candidate);
        }
        retry_.reject(pending_->move);
        rejected_log_.push_back(KadokaRejectedRecord{
            stats_.games - 1U,
            pending_->cycle,
            retry_.retry_index(),
            pending_->position.ply(),
            move_usi(pending_->move),
        });
        trace_.memory_update = "illegal";
    } else {
        // 最初の呼び出しが途中の局面でも、対局は一度始まったものとして扱う
        if (is_initial_position(position) || stats_.games == 0U) {
            start_game();
        } else if (pending_.has_value() && was_accepted(pending_->position, pending_->move, position)) {
            // 直前の提案が受理され、局面が進んだ
            ++stats_.accepted;
            if (config_.episode_memory_enabled) {
                memory_.record_accepted(pending_->candidate);
            }
            trace_.memory_update = "accepted";
        }
        pending_.reset();
        retry_.begin_position(position);
    }

    ++cycle_;
    trace_.decision_cycle = cycle_;
    trace_.retry_index = retry_.retry_index();
    for (const Move& move : retry_.rejected_moves()) {
        trace_.rejected_usi.push_back(move_usi(move));
    }

    // 知覚から候補を作り、この局面で拒否済みの手を除く
    // 同じ局面で拒否を受けた後は、遮蔽を見直して見落としを使わない（Core の判定で気づいた形）
    KadokaConfig perceive_config = config_;
    if (retry_.retry_index() > 0U) {
        perceive_config.occlusion_miss_per_10000 = 0U;
    }
    const KadokaPerception perception(position);
    const std::vector<KadokaCandidate> generated =
        KadokaCandidateGenerator{}.generate(perception, rng_, perceive_config);
    trace_.candidate_count = generated.size();
    std::vector<KadokaCandidate> remaining;
    remaining.reserve(generated.size());
    for (const KadokaCandidate& candidate : generated) {
        if (!retry_.is_rejected(candidate.move)) {
            remaining.push_back(candidate);
        }
    }

    if (remaining.empty()) {
        // 候補が尽きたら、同じ手を繰り返さないために投了を返す
        ++stats_.resigns;
        trace_.reasons.push_back(KadokaReason::NoCandidate);
        pending_.reset();
        SearchResult resign{};
        resign.action = EngineAction::Resign;
        resign.info = trace_.summary();
        return resign;
    }

    // 王手をかける歩打ちだけ、Core の合法手判定で打ち歩詰めかを確かめる
    for (KadokaCandidate& candidate : remaining) {
        if (candidate.drop && candidate.piece == PieceType::Pawn && candidate.gives_check) {
            candidate.drop_mate = is_drop_mate(position, candidate.move);
        }
    }

    // 無駄な推論はこの手番だけに影響し、記憶へは書き込まない
    const KadokaDistractionOutcome distraction = KadokaDistraction{}.roll(rng_, config_);
    if (distraction.occurred) {
        ++stats_.distractions;
    }
    trace_.distraction_reasons = distraction.reasons;

    const KadokaDecision decision = KadokaBrain{}.choose(remaining, memory_, config_, rng_, distraction);
    if (decision.memory_hit) {
        ++stats_.memory_hits;
    }
    ++stats_.proposals;

    trace_.selected_usi = move_usi(decision.candidate.move);
    trace_.reasons = decision.reasons;
    trace_.eligible_before = decision.eligible_before;
    trace_.eligible_after = decision.eligible_after;
    trace_.candidate_limit_before = decision.limit_before;
    trace_.candidate_limit_after = decision.limit_after;
    trace_.exploration_budget_before = decision.budget_before;
    trace_.exploration_budget_after = decision.budget_after;
    trace_.distraction_affected_selection = decision.distraction_affected;
    trace_.memory_hit = decision.memory_hit;
    trace_.memory_preference = decision.memory_preference;

    pending_ = Pending{position, decision.candidate.move, decision.candidate, cycle_};

    SearchResult result{};
    result.best_move = decision.candidate.move;
    result.score_cp = decision.score;
    result.nodes = remaining.size();
    result.depth = 1;
    result.action = EngineAction::Move;
    result.info = trace_.summary();
    return result;
}

void KadokaEngine::start_game() {
    // 対局をまたぐ記憶は持たない。乱数も seed から作り直して同じ列にする
    memory_.reset();
    rng_ = KadokaRandom(config_.seed);
    retry_ = KadokaRetryState{};
    pending_.reset();
    cycle_ = 0;
    ++stats_.games;
}

} // namespace kadoka::shogi::obake_kadoka
