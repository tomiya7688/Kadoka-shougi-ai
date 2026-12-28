#include "kadoka/mine_fox/fox_engine.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::mine_fox {

namespace {

/*
{
  "責務": { "json_escape": "JSON 文字列に入れる値をエスケープする" },
  "引数": { "text": "元の文字列" },
  "戻り値": { "escaped": "引用符・バックスラッシュ・制御文字を処理した文字列" }
}
*/
std::string json_escape(const std::string& text) {
    std::string out;
    for (const char c : text) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += c;
        } else if (static_cast<unsigned char>(c) < 0x20) {
            out += ' ';
        } else {
            out += c;
        }
    }
    return out;
}

/*
{
  "責務": { "reason_name": "選択理由を trace 用の名前にする" },
  "引数": { "reason": "選択理由" },
  "戻り値": { "name": "exploit または explore" }
}
*/
const char* reason_name(SelectionReason reason) {
    return reason == SelectionReason::Exploit ? "exploit" : "explore";
}

/*
{
  "責務": { "same_move": "Move の全フィールドが等しいかを返す" },
  "引数": { "lhs": "一方", "rhs": "他方" },
  "戻り値": { "same": "等しければ true" }
}
*/
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

/*
{
  "責務": { "mover_outcome": "先手視点の結果を、指した側視点の値 [0,1] に変える" },
  "引数": { "black_result": "先手視点。勝ち 1・引分 0.5・負け 0", "mover": "指した側" },
  "戻り値": { "outcome": "指した側から見た値" }
}
*/
double mover_outcome(double black_result, Color mover) {
    return mover == Color::Black ? black_result : 1.0 - black_result;
}

} // namespace

/*
{
  "責務": { "trace_to_json": "trace を1行の JSON 文字列へ変換する" },
  "引数": { "trace": "変換する trace" },
  "戻り値": { "json": "JSON 文字列" }
}
*/
std::string trace_to_json(const FoxTrace& trace) {
    std::string out = "{\"position_key\":\"" + json_escape(trace.position_key) + "\"";
    out += ",\"state_value\":" + std::to_string(trace.state_value);
    out += ",\"state_visits\":" + std::to_string(trace.state_visits);
    out += ",\"candidates\":[";
    for (std::size_t index = 0; index < trace.candidates.size(); ++index) {
        const TraceCandidate& c = trace.candidates[index];
        if (index > 0) {
            out += ",";
        }
        out += "{\"move\":\"" + json_escape(c.move_usi) + "\",\"q\":" + std::to_string(c.q) +
               ",\"visits\":" + std::to_string(c.visits) + ",\"uncertainty\":" + std::to_string(c.uncertainty) +
               ",\"confidence\":" + std::to_string(c.confidence) +
               ",\"exploration_bonus\":" + std::to_string(c.exploration_bonus) + "}";
    }
    out += "],\"selected_move\":\"" + json_escape(trace.selected_move) + "\"";
    out += std::string(",\"reason\":\"") + reason_name(trace.reason) + "\"";
    out += ",\"model_version\":\"" + json_escape(trace.model_version) + "\"";
    out += ",\"generation\":" + std::to_string(trace.generation) + "}";
    return out;
}

/*
{
  "責務": { "FoxEngine": "store と設定を受けて Engine を作る" },
  "引数": { "store": "経験表", "config": "プレイ設定" },
  "エラー": { "std::invalid_argument": "store が null、または設定が不正" }
}
*/
FoxEngine::FoxEngine(std::shared_ptr<ExperienceStore> store, FoxEngineConfig config)
    : store_(std::move(store)), config_(config), policy_(config.exploration), rng_(config.seed) {
    if (!store_ || !(config_.confidence_k > 0.0)) {
        throw std::invalid_argument("invalid fox engine config");
    }
}

/*
{
  "責務": { "name": "Registry ID と同じ個体名を返す" },
  "戻り値": { "name": "lonely_fox_kon" }
}
*/
std::string FoxEngine::name() const {
    return std::string(kFoxRegistryId);
}

/*
{
  "責務": { "last_trace": "直近の trace を返す" },
  "戻り値": { "trace": "trace" }
}
*/
const FoxTrace& FoxEngine::last_trace() const noexcept {
    return last_trace_;
}

/*
{
  "責務": { "store": "共有している経験表を返す" },
  "戻り値": { "store": "経験表" }
}
*/
const std::shared_ptr<ExperienceStore>& FoxEngine::store() const noexcept {
    return store_;
}

/*
{
  "責務": { "search": "合法手のみから1手を選ぶ" },
  "引数": { "position": "対象局面", "limits": "使わない" },
  "戻り値": { "result": "選んだ手と評価値" },
  "副作用": { "rng_": "進む", "last_trace_": "更新される" }
}
*/
SearchResult FoxEngine::search(const Position& position, const SearchLimits&) {
    SearchResult result;
    const TerminalPositionResult terminal = adjudicate_terminal_position(position);
    if (terminal.status != TerminalPositionStatus::Ongoing) {
        result.info = "lonely_fox_kon stop=terminal";
        return result;
    }
    const std::vector<Move> moves = generate_legal_moves(position);
    if (moves.empty()) {
        result.info = "lonely_fox_kon stop=no_legal_moves";
        return result;
    }
    const std::string key = make_position_key(position);
    const Blended state = store_->state_value(key, config_.weights, config_.confidence_k);
    std::vector<CandidateScore> candidates;
    candidates.reserve(moves.size());
    for (const Move& move : moves) {
        CandidateScore candidate;
        candidate.move_usi = move_to_usi(move);
        const Blended q = store_->action_value(key, candidate.move_usi, config_.weights, config_.confidence_k);
        candidate.q = q.value;
        candidate.visits = q.effective_visits;
        candidate.confidence = q.confidence;
        candidate.uncertainty = q.uncertainty;
        candidates.push_back(std::move(candidate));
    }
    const ExplorationDecision decision = policy_.decide(candidates, state.confidence, rng_);

    FoxTrace trace;
    trace.position_key = key;
    trace.state_value = state.value;
    trace.state_visits = state.effective_visits;
    for (const CandidateScore& c : candidates) {
        trace.candidates.push_back({c.move_usi, c.q, c.visits, c.uncertainty, c.confidence, c.bonus});
    }
    trace.selected_move = candidates[decision.index].move_usi;
    trace.reason = decision.reason;
    trace.model_version = store_->model_version();
    trace.generation = store_->generation();
    last_trace_ = std::move(trace);

    result.best_move = moves[decision.index];
    result.depth = 1;
    result.nodes = moves.size();
    result.score_cp = static_cast<std::int32_t>(
        std::lround((candidates[decision.index].q - 0.5) * 2.0 * static_cast<double>(config_.score_scale_cp)));
    result.info = std::string("lonely_fox_kon reason=") + reason_name(decision.reason);
    return result;
}

/*
{
  "責務": { "run_self_play": "コン同士で対局し、終局から store を学習する" },
  "引数": { "store": "経験表", "config": "設定", "opening": "開始局面" },
  "戻り値": { "report": "集計" },
  "副作用": { "store": "学習され、世代が進む" },
  "エラー": { "std::invalid_argument": "設定が不正" }
}
*/
SelfPlayReport run_self_play(const std::shared_ptr<ExperienceStore>& store, const SelfPlayConfig& config,
                             const Position& opening) {
    if (!store || config.games == 0 || config.max_plies == 0) {
        throw std::invalid_argument("invalid self play config");
    }
    TabularReturnLearner learner(config.learner);
    SelfPlayReport report;
    for (std::uint32_t game = 0; game < config.games; ++game) {
        FoxEngineConfig black_config = config.engine;
        FoxEngineConfig white_config = config.engine;
        black_config.seed = config.seed + static_cast<std::uint64_t>(game) * 2 + store->generation() * 1000003ULL;
        white_config.seed = black_config.seed + 1;
        FoxEngine black(store, black_config);
        FoxEngine white(store, white_config);

        std::vector<Position> history{opening};
        std::vector<PositionExperience> trajectory;
        std::vector<Color> movers;
        double black_result = 0.5;
        bool terminal_reached = false;
        for (std::uint32_t ply = 0; ply < config.max_plies; ++ply) {
            const Position& current = history.back();
            const TerminalPositionResult terminal = adjudicate_terminal_position(current);
            if (terminal.status != TerminalPositionStatus::Ongoing) {
                if (terminal.winner) {
                    black_result = *terminal.winner == Color::Black ? 1.0 : 0.0;
                } else if (terminal.loser) {
                    black_result = *terminal.loser == Color::Black ? 0.0 : 1.0;
                }
                terminal_reached = true;
                break;
            }
            if (history.size() >= 13) {
                const RepetitionStatus repeated = adjudicate_repetition(history).status;
                if (repeated == RepetitionStatus::Draw) {
                    terminal_reached = true;
                    break;
                }
                if (repeated == RepetitionStatus::BlackLosesPerpetualCheck) {
                    black_result = 0.0;
                    terminal_reached = true;
                    break;
                }
                if (repeated == RepetitionStatus::WhiteLosesPerpetualCheck) {
                    black_result = 1.0;
                    terminal_reached = true;
                    break;
                }
            }
            FoxEngine& engine = current.side_to_move() == Color::Black ? black : white;
            const SearchResult chosen = engine.search(current, SearchLimits{});
            const std::vector<Move> legal = generate_legal_moves(current);
            const bool is_legal = std::any_of(legal.begin(), legal.end(),
                                              [&](const Move& move) { return same_move(move, chosen.best_move); });
            if (!is_legal) {
                throw std::logic_error("fox engine returned an illegal move");
            }
            Position next = current.after_move(chosen.best_move);
            PositionExperience experience;
            experience.position_key = engine.last_trace().position_key;
            for (const Move& move : legal) {
                experience.legal_actions.push_back(move_to_usi(move));
            }
            experience.selected_action = move_to_usi(chosen.best_move);
            experience.next_position_key = make_position_key(next);
            experience.source = ExperienceSource::SelfPlay;
            experience.model_version = store->model_version();
            trajectory.push_back(std::move(experience));
            movers.push_back(current.side_to_move());
            history.push_back(std::move(next));
        }
        (void)terminal_reached; // 打ち切りも引分（black_result=0.5）として扱う
        for (std::size_t index = 0; index < trajectory.size(); ++index) {
            trajectory[index].outcome = mover_outcome(black_result, movers[index]);
        }
        if (!trajectory.empty()) {
            trajectory.back().terminal = true;
        }
        learner.learn(*store, trajectory);
        std::vector<std::string> moves_played;
        for (const PositionExperience& experience : trajectory) {
            moves_played.push_back(experience.selected_action);
        }
        report.game_moves.push_back(std::move(moves_played));

        ++report.games;
        report.plies += trajectory.size();
        if (black_result > 0.5) {
            ++report.black_wins;
        } else if (black_result < 0.5) {
            ++report.white_wins;
        } else {
            ++report.draws;
        }
    }
    store->advance_generation();
    const StoreMetrics metrics = store->metrics();
    report.positions_after = metrics.positions;
    report.aggregation_ratio = metrics.aggregation_ratio;
    return report;
}

} // namespace kadoka::shogi::mine_fox
