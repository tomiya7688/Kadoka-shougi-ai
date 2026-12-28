#include "kadoka/specialty/flow_decision.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <stdexcept>
#include <utility>

namespace kadoka::specialty {
namespace {

// {
//   責務: [sign_of: 側を先手視点の符号にする],
//   引数: [color: 側],
//   戻り値: [sign: 先手は1、後手は-1]
// }
double sign_of(shogi::Color color) noexcept {
    return color == shogi::Color::Black ? 1.0 : -1.0;
}

// {
//   責務: [band_of: 値を無風の幅で -1・0・1 の向きにする],
//   引数: [value: 流れの値] [band: 無風の幅],
//   戻り値: [direction: -1・0・1]
// }
int band_of(double value, double band) noexcept {
    return value > band ? 1 : (value < -band ? -1 : 0);
}

// {
//   責務: [own_streak: ある側の直近の手が続けて事象を起こした回数を数える],
//   引数: [records: 記録の列] [color: 側],
//   戻り値: [streak: 連続回数]
// }
int own_streak(const std::vector<PlyRecord>& records, shogi::Color color) noexcept {
    int streak = 0;
    for (auto it = records.rbegin(); it != records.rend(); ++it) {
        if (it->mover != color)
            continue;
        if (!it->signals.eventful())
            break;
        ++streak;
    }
    return streak;
}

// {
//   責務: [cause_of: 転換点の原因を分類する（未来の結果を要する犠牲の成否は分類しない）],
//   引数: [record: 転換した手の記録] [params: 設定],
//   戻り値: [cause: 原因名]
// }
std::string cause_of(const PlyRecord& record, const FlowParams& params) {
    const MoveSignals& s = record.signals;
    const double own_eval = sign_of(record.mover) * record.eval_delta;
    if (own_eval <= -params.blunder)
        return "blunder";
    if (s.evasion)
        return "king_escape";
    if (s.promote)
        return "promotion";
    if (s.major_capture)
        return "major_exchange";
    if (s.capture)
        return "capture";
    if (s.check)
        return "attack";
    if (record.eval_delta != 0.0)
        return "evaluation_reversal";
    return "fade";
}

} // namespace

// {
//   責務: [validate: 設定の範囲を検査する],
//   引数: [なし],
//   戻り値: [なし],
//   エラー: [不正なら invalid_argument]
// }
void FlowParams::validate() const {
    meter.validate();
    for (const double v : {eval_weight, neutral_band, surge, blunder, torrent, lambda, mu}) {
        if (!std::isfinite(v) || v < 0.0)
            throw std::invalid_argument("flow parameter must be finite and non-negative");
    }
    if (window == 0)
        throw std::invalid_argument("window must be positive");
}

// {
//   責務: [signals_of: 手の信号を求める],
//   引数: [before: 指す前の局面] [move: 指し手],
//   戻り値: [signals: 信号]
// }
MoveSignals signals_of(const shogi::Position& before, shogi::Move move) {
    using shogi::PieceType;
    const shogi::Color mover = before.side_to_move();
    const shogi::Position after = before.after_move(move);
    MoveSignals s;
    const shogi::Piece target = before.at(move.to);
    s.capture = !target.empty();
    s.major_capture = target.type == PieceType::Bishop || target.type == PieceType::Rook ||
                      target.type == PieceType::Horse || target.type == PieceType::Dragon;
    s.check = shogi::is_in_check(after, shogi::opposite(mover));
    s.promote = move.promote;
    s.drop = move.is_drop();
    s.evasion = shogi::is_in_check(before, mover);
    s.piece = move.is_drop() ? move.drop_piece : before.at(*move.from).type;
    // 先手は段が増える方向、後手は段が減る方向が後退
    if (move.from)
        s.retreat = mover == shogi::Color::Black ? move.to.rank > move.from->rank : move.to.rank < move.from->rank;
    return s;
}

// {
//   責務: [flow_timeline: 記録から流れの値の列を作る],
//   引数: [records: 記録の列] [params: 設定],
//   戻り値: [timeline: 値の列]
// }
std::vector<double> flow_timeline(const std::vector<PlyRecord>& records, const FlowParams& params) {
    std::vector<double> timeline;
    timeline.reserve(records.size());
    double value = 0.0;
    for (const PlyRecord& r : records) {
        double contribution = 0.0;
        if (r.signals.capture)
            contribution += params.meter.capture_weight;
        if (r.signals.check)
            contribution += params.meter.check_weight;
        if (r.signals.promote)
            contribution += params.meter.promotion_weight;
        value =
            std::clamp(params.meter.alpha * value + sign_of(r.mover) * contribution + params.eval_weight * r.eval_delta,
                       -1.0, 1.0);
        timeline.push_back(value);
    }
    return timeline;
}

// {
//   責務: [detect_turning_points: 転換点を抽出する],
//   引数: [records: 記録の列] [params: 設定],
//   戻り値: [points: 転換点]
// }
std::vector<TurningPoint> detect_turning_points(const std::vector<PlyRecord>& records, const FlowParams& params) {
    const std::vector<double> timeline = flow_timeline(records, params);
    std::vector<TurningPoint> points;
    int last_direction = 0;
    double previous = 0.0;
    for (std::size_t i = 0; i < timeline.size(); ++i) {
        const double value = timeline[i];
        const int direction = band_of(value, params.neutral_band);
        const bool reversed = direction != 0 && last_direction != 0 && direction != last_direction;
        const double change = std::abs(value - previous);
        if (reversed || change >= params.surge)
            points.push_back({static_cast<std::uint32_t>(i), cause_of(records[i], params), previous, value, change});
        if (direction != 0)
            last_direction = direction;
        previous = value;
    }
    return points;
}

// {
//   責務: [flow_state_of: 視点側の流れの状態を作る],
//   引数: [records: 記録の列] [perspective: 視点の側] [params: 設定],
//   戻り値: [state: 流れの状態]
// }
FlowState flow_state_of(const std::vector<PlyRecord>& records, shogi::Color perspective, const FlowParams& params) {
    params.validate();
    FlowState state;
    const std::vector<double> timeline = flow_timeline(records, params);
    if (timeline.empty()) {
        state.narrative_tags = {"calm"};
        return state;
    }
    const double sign = sign_of(perspective);
    const std::size_t begin = timeline.size() > params.window ? timeline.size() - params.window : 0;
    state.value = sign * timeline.back();
    state.magnitude = std::abs(state.value);
    const int direction = band_of(state.value, params.neutral_band);
    state.direction = direction > 0   ? FlowDirection::Ours
                      : direction < 0 ? FlowDirection::Opponent
                                      : FlowDirection::Neutral;
    for (std::size_t i = timeline.size(); direction != 0 && i-- > 0;) {
        if (band_of(sign * timeline[i], params.neutral_band) != direction)
            break;
        ++state.persistence;
    }
    double low = state.value;
    double high = state.value;
    double changes = 0.0;
    int events = 0;
    int balance = 0;
    for (std::size_t i = begin; i < timeline.size(); ++i) {
        low = std::min(low, sign * timeline[i]);
        high = std::max(high, sign * timeline[i]);
        changes += std::abs(timeline[i] - (i == 0 ? 0.0 : timeline[i - 1]));
        if (records[i].signals.eventful()) {
            ++events;
            balance += records[i].mover == perspective ? 1 : -1;
        }
    }
    const auto window = static_cast<double>(params.window);
    state.confidence = events / window;
    state.initiative = balance / window;
    state.volatility = changes / static_cast<double>(timeline.size() - begin);
    state.streak_length = own_streak(records, perspective) - own_streak(records, shogi::opposite(perspective));
    state.comeback_pressure = low < 0.0 ? std::clamp(state.value - low, 0.0, 1.0) : 0.0;
    state.collapse_risk = high > 0.0 ? std::clamp(high - state.value, 0.0, 1.0) : 0.0;
    const std::vector<TurningPoint> points = detect_turning_points(records, params);
    if (!points.empty())
        state.last_turning_point = points.back();
    state.narrative_tags = {direction > 0 ? "tailwind" : (direction < 0 ? "headwind" : "calm")};
    if (state.volatility >= params.torrent)
        state.narrative_tags.emplace_back("torrent");
    if (!points.empty() && points.back().ply + 1 == records.size())
        state.narrative_tags.emplace_back("turned");
    return state;
}

// {
//   責務: [on_game_start: 履歴を初期化する],
//   引数: [start: 使わない],
//   戻り値: [なし]
// }
void FlowHistory::on_game_start(const shogi::Position&) {
    records_.clear();
    last_eval_.reset();
}

// {
//   責務: [on_transition: 評価なしで記録する],
//   引数: [before: 指す前の局面] [move: 採用手] [after: 使わない],
//   戻り値: [なし]
// }
void FlowHistory::on_transition(const shogi::Position& before, shogi::Move move, const shogi::Position&) {
    observe(before, move, std::nullopt);
}

// {
//   責務: [observe: 採用手と評価を記録する],
//   引数: [before: 指す前の局面] [move: 採用手] [black_eval: 先手視点の評価],
//   戻り値: [なし],
//   エラー: [範囲外の評価は invalid_argument]
// }
void FlowHistory::observe(const shogi::Position& before, shogi::Move move, std::optional<double> black_eval) {
    if (black_eval && (!std::isfinite(*black_eval) || std::abs(*black_eval) > 1.0))
        throw std::invalid_argument("black_eval must be within [-1,1]");
    PlyRecord record{before.side_to_move(), signals_of(before, move), 0.0};
    if (black_eval && last_eval_)
        record.eval_delta = *black_eval - *last_eval_;
    if (black_eval)
        last_eval_ = black_eval;
    records_.push_back(record);
}

// {
//   責務: [digest: 履歴の要約値を返す],
//   引数: [なし],
//   戻り値: [digest: FNV-1a の64bit値]
// }
std::uint64_t FlowHistory::digest() const noexcept {
    std::uint64_t hash = 14695981039346656037ULL;
    // 1要素を FNV-1a で混ぜる
    const auto mix = [&hash](std::uint64_t v) { hash = (hash ^ v) * 1099511628211ULL; };
    for (const PlyRecord& r : records_) {
        const MoveSignals& s = r.signals;
        mix(static_cast<std::uint64_t>(r.mover));
        mix(static_cast<std::uint64_t>(s.capture) | (static_cast<std::uint64_t>(s.check) << 1U) |
            (static_cast<std::uint64_t>(s.promote) << 2U) | (static_cast<std::uint64_t>(s.drop) << 3U) |
            (static_cast<std::uint64_t>(s.retreat) << 4U) | (static_cast<std::uint64_t>(s.evasion) << 5U) |
            (static_cast<std::uint64_t>(s.major_capture) << 6U));
        mix(static_cast<std::uint64_t>(s.piece));
        mix(static_cast<std::uint64_t>(std::llround(r.eval_delta * 1e9)));
    }
    return hash;
}

// {
//   責務: [decision_state: 探索状態のキーを作る],
//   引数: [position: 局面] [history: 履歴],
//   戻り値: [state: キー]
// }
DecisionState decision_state(const shogi::Position& position, const FlowHistory& history) {
    return {position.to_sfen(), history.digest()};
}

// {
//   責務: [flow_trajectory_score: 読み筋の流れの割引和を求める],
//   引数: [history: 履歴] [position: 局面] [line: 読み筋] [perspective: 視点] [gamma: 割引率] [params: 設定],
//   戻り値: [score: 割引和],
//   エラー: [gamma が範囲外なら invalid_argument]
// }
double flow_trajectory_score(const FlowHistory& history, const shogi::Position& position,
                             const std::vector<shogi::Move>& line, shogi::Color perspective, double gamma,
                             const FlowParams& params) {
    params.validate();
    if (!std::isfinite(gamma) || gamma < 0.0 || gamma > 1.0)
        throw std::invalid_argument("gamma must be within [0,1]");
    FlowHistory future = history;
    shogi::Position current = position;
    for (const shogi::Move& move : line) {
        future.observe(current, move, std::nullopt);
        current = current.after_move(move);
    }
    const std::vector<double> timeline = flow_timeline(future.records(), params);
    double score = 0.0;
    double weight = 1.0;
    for (std::size_t i = history.records().size(); i < timeline.size(); ++i) {
        score += weight * sign_of(perspective) * timeline[i];
        weight *= gamma;
    }
    return score;
}

// {
//   責務: [flow_mode: 行動原理を決める],
//   引数: [state: 流れの状態],
//   戻り値: [mode: 行動原理]
// }
FlowMode flow_mode(const FlowState& state) noexcept {
    if (state.direction == FlowDirection::Ours)
        return FlowMode::Continue;
    return state.direction == FlowDirection::Opponent ? FlowMode::Reset : FlowMode::Neutral;
}

// {
//   責務: [flow_compatibility: 適合度を求める],
//   引数: [state: 流れの状態] [signals: 信号],
//   戻り値: [compatibility: [-1,1]]
// }
double flow_compatibility(const FlowState& state, const MoveSignals& signals) noexcept {
    double fit = 0.0;
    switch (flow_mode(state)) {
    case FlowMode::Continue:
        // 強制力（王手・駒取りは各0.5、成りは0.25）を [-1,1] へ写す
        fit = 2.0 * std::min(1.0, 0.5 * signals.check + 0.5 * signals.capture + 0.25 * signals.promote) - 1.0;
        break;
    case FlowMode::Reset:
        fit = signals.capture ? 1.0 : ((signals.check || signals.promote) ? -1.0 : 0.0);
        break;
    case FlowMode::Neutral:
        break;
    }
    return std::clamp(state.magnitude, 0.0, 1.0) * fit;
}

// {
//   責務: [superstition_of: 迷信を判定する],
//   引数: [records: 記録の列] [mover: 手番] [signals: 候補手の信号],
//   戻り値: [superstition: 点数と根拠]
// }
Superstition superstition_of(const std::vector<PlyRecord>& records, shogi::Color mover, const MoveSignals& signals) {
    std::vector<const PlyRecord*> own;
    std::vector<const PlyRecord*> other;
    for (auto it = records.rbegin(); it != records.rend(); ++it)
        (it->mover == mover ? own : other).push_back(&*it);
    Superstition result;
    if (signals.eventful() && own_streak(records, mover) >= 3)
        result.reasons.emplace_back("good_things_come_in_threes");
    if (own.size() >= 2 && own[0]->signals.eventful() && own[1]->signals.eventful() &&
        own[0]->signals.piece == signals.piece && own[1]->signals.piece == signals.piece)
        result.reasons.emplace_back("hot_piece");
    if (signals.eventful() && !own.empty() && own[0]->signals.eventful() && sign_of(mover) * own[0]->eval_delta >= 0.0)
        result.reasons.emplace_back("last_gamble_worked");
    if (signals.eventful() && other.size() >= 2 && other[0]->signals.retreat && other[1]->signals.retreat)
        result.reasons.emplace_back("opponent_backing_off");
    result.score = static_cast<double>(result.reasons.size()) / 4.0;
    return result;
}

// {
//   責務: [select_flow_move: 候補を採点して選ぶ],
//   引数: [candidates: 候補] [state: 流れの状態] [records: 記録] [mover: 手番] [params: 設定] [limits: 予算と取消],
//   戻り値: [decision: 結果],
//   エラー: [不正な設定や値は invalid_argument]
// }
FlowDecision select_flow_move(const std::vector<FlowCandidate>& candidates, const FlowState& state,
                              const std::vector<PlyRecord>& records, shogi::Color mover, const FlowParams& params,
                              const FlowLimits& limits) {
    params.validate();
    FlowDecision decision;
    decision.state = state;
    decision.mode = flow_mode(state);
    decision.stop_reason = candidates.empty() ? "no_candidates" : "selected";
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        if (limits.cancelled && limits.cancelled()) {
            decision.stop_reason = "cancelled";
            break;
        }
        if (limits.max_candidates != 0 && i >= limits.max_candidates) {
            decision.stop_reason = "budget";
            break;
        }
        const FlowCandidate& c = candidates[i];
        if (!std::isfinite(c.board_value) || std::abs(c.board_value) > 1.0)
            throw std::invalid_argument("board_value must be within [-1,1]");
        FlowCandidateScore score;
        score.compatibility = flow_compatibility(state, c.signals);
        score.superstition = superstition_of(records, mover, c.signals);
        score.total = c.board_value + params.lambda * score.compatibility + params.mu * score.superstition.score;
        decision.scores.push_back(score);
        if (!decision.selected || score.total > decision.scores[*decision.selected].total)
            decision.selected = i;
        if (!decision.off_selected || c.board_value > candidates[*decision.off_selected].board_value)
            decision.off_selected = i;
    }
    return decision;
}

// {
//   責務: [choose_flow_move: 合法手から流れに従う1手を選ぶ],
//   引数: [position: 局面] [history: 履歴] [evaluate: 評価関数] [params: 設定] [limits: 予算と取消],
//   戻り値: [decision と候補],
//   エラー: [evaluate が空なら invalid_argument]
// }
std::pair<FlowDecision, std::vector<FlowCandidate>>
choose_flow_move(const shogi::Position& position, const FlowHistory& history,
                 const std::function<double(const shogi::Position&)>& evaluate, const FlowParams& params,
                 const FlowLimits& limits) {
    if (!evaluate)
        throw std::invalid_argument("evaluate must be set");
    std::vector<FlowCandidate> candidates;
    for (const shogi::Move& move : shogi::generate_legal_moves(position))
        candidates.push_back({move, signals_of(position, move), evaluate(position.after_move(move))});
    const shogi::Color mover = position.side_to_move();
    FlowDecision decision = select_flow_move(candidates, flow_state_of(history.records(), mover, params),
                                             history.records(), mover, params, limits);
    return {std::move(decision), std::move(candidates)};
}

} // namespace kadoka::specialty
