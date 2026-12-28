#include "kadoka/linear_eval/pv_search.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <optional>
#include <stdexcept>
#include <utility>

namespace kadoka::linear_eval {
namespace {

/* {
  "責務": ["kMate: PV 抽出で使う詰み点の基準（共通探索と同じ）"]
} */
constexpr double kMate = alpha_beta::kMateScore;

/* {
  "責務": ["Line: 探索の値と、その値になった末端局面を保持する"],
  "フィールド": ["value: 手番側の視点の値", "leaf: 末端局面", "terminal: 詰み・千日手で決まった末端か"]
} */
struct Line {
    double value = 0.0;
    shogi::Position leaf;
    bool terminal = false;
};

/* {
  "責務": ["LeafSearch: PV 末端を返す固定深さの αβ 探索"],
  "フィールド": ["weights: 重み", "spec: 特徴の指定", "path: 対局開始から現局面までの局面列", "node_limit: 局面数の上限",
                 "nodes: 訪れた局面数", "aborted: 上限で打ち切ったか"]
} */
struct LeafSearch {
    const LinearEvaluator& weights;
    const FeatureSpec& spec;
    std::vector<shogi::Position> path;
    std::uint64_t node_limit;
    std::uint64_t nodes = 0;
    bool aborted = false;

    /* {
      "責務": ["run: path の末尾を手番側の視点で探索する"],
      "処理": ["1: 千日手と合法手なしを終局にする 2: 深さ0は線形評価 3: 子を negamax して最善の末端を引き継ぐ"],
      "引数": ["depth: 残りの深さ", "alpha: 下限", "beta: 上限", "ply: 根からの手数"],
      "戻り値": ["値と末端"],
      "副作用": ["nodes と aborted を更新し、path は呼び出し前に戻す"]
    } */
    Line run(const int depth, double alpha, const double beta, const int ply) {
        const shogi::Position position = path.back();
        if (++nodes > node_limit) {
            aborted = true;
            return {0.0, position, true};
        }
        const shogi::RepetitionResult repetition = shogi::adjudicate_repetition(path);
        if (repetition.status == shogi::RepetitionStatus::Draw) {
            return {0.0, position, true};
        }
        if (repetition.status != shogi::RepetitionStatus::None) {
            const bool black_loses = repetition.status == shogi::RepetitionStatus::BlackLosesPerpetualCheck;
            const bool mover_loses = black_loses == (position.side_to_move() == shogi::Color::Black);
            return {mover_loses ? -kMate + ply : kMate - ply, position, true};
        }
        const std::vector<shogi::Move> moves = shogi::generate_legal_moves(position);
        if (moves.empty()) {
            return {-kMate + ply, position, true};
        }
        if (depth <= 0) {
            const double black = weights.evaluate(extract_features(position, spec));
            return {position.side_to_move() == shogi::Color::Black ? black : -black, position, false};
        }
        std::optional<Line> best;
        for (const shogi::Move& move : moves) {
            path.push_back(position.after_move(move));
            Line child = run(depth - 1, -beta, -alpha, ply + 1);
            path.pop_back();
            child.value = -child.value;
            if (!best || child.value > best->value) {
                best = child;
            }
            alpha = std::max(alpha, child.value);
            if (alpha >= beta || aborted) {
                break;
            }
        }
        return *best;
    }
};

/* {
  "責務": ["is_mate: 値が詰み点の帯にあるかを判定する"],
  "引数": ["value: 値"],
  "戻り値": ["詰み値なら true"]
} */
bool is_mate(const double value) {
    return std::fabs(value) >= kMate / 2;
}

} /* namespace */

LinearSearchEvaluator::LinearSearchEvaluator(const LinearEvaluator& weights, const FeatureSpec& spec)
    : weights_(&weights), spec_(spec) {
    if (weights.feature_count() != linear_eval::feature_count(spec)) {
        throw std::invalid_argument("重みの個数が特徴数と一致しません");
    }
}

int LinearSearchEvaluator::evaluate(const shogi::Position& position) const {
    const double black = weights_->evaluate(extract_features(position, spec_));
    const double own = position.side_to_move() == shogi::Color::Black ? black : -black;
    return static_cast<int>(std::lround(std::clamp(own, -kMate / 4, kMate / 4)));
}

TrainingSample extract_sample(const LinearEvaluator& weights, const FeatureSpec& spec,
                              const std::span<const shogi::Position> history, const shogi::Move& teacher_move,
                              const ExtractionConfig& config) {
    if (history.empty() || config.depth < 1 || config.node_limit == 0 || config.max_alternatives == 0) {
        throw std::invalid_argument("抽出の履歴または条件が不正です");
    }
    const shogi::Position& root = history.back();
    const double root_sign = root.side_to_move() == shogi::Color::Black ? 1.0 : -1.0;
    const std::string teacher_usi = shogi::move_to_usi(teacher_move);
    const std::vector<shogi::Move> moves = shogi::generate_legal_moves(root);
    TrainingSample sample;
    sample.depth = config.depth;
    bool teacher_found = false;
    bool teacher_mate = false;
    for (const shogi::Move& move : moves) {
        LeafSearch search{weights, spec, {history.begin(), history.end()}, config.node_limit};
        search.path.push_back(root.after_move(move));
        const Line line = search.run(config.depth - 1, -2 * kMate, 2 * kMate, 1);
        if (search.aborted) {
            sample.excluded = ExclusionReason::incomplete;
            return sample;
        }
        CandidateLeaf leaf{move, extract_features(line.leaf, spec), -line.value};
        for (SparseFeatureEntry& entry : leaf.features) {
            entry.value *= root_sign;
        }
        const bool is_teacher = shogi::move_to_usi(move) == teacher_usi;
        if (is_teacher) {
            teacher_found = true;
            teacher_mate = is_mate(leaf.value) || line.terminal;
            sample.teacher = std::move(leaf);
        } else {
            ++sample.legal_alternatives;
            if (!is_mate(leaf.value) && !line.terminal) {
                sample.alternatives.push_back(std::move(leaf));
            }
        }
    }
    std::stable_sort(sample.alternatives.begin(), sample.alternatives.end(),
                     [](const CandidateLeaf& a, const CandidateLeaf& b) { return a.value > b.value; });
    if (sample.alternatives.size() > config.max_alternatives) {
        sample.alternatives.resize(config.max_alternatives);
    }
    if (!teacher_found) {
        sample.excluded = ExclusionReason::illegal_teacher;
    } else if (teacher_mate) {
        sample.excluded = ExclusionReason::mate_score;
    } else if (sample.legal_alternatives == 0) {
        sample.excluded = ExclusionReason::no_alternative;
    } else if (sample.alternatives.empty()) {
        sample.excluded = ExclusionReason::mate_score;
    }
    return sample;
}

KirikawaEngine::KirikawaEngine(LinearEvaluator weights, const FeatureSpec& spec, const int max_depth)
    : weights_(std::move(weights)), spec_(spec), max_depth_(max_depth) {
    if (weights_.feature_count() != linear_eval::feature_count(spec_) || max_depth_ < 1) {
        throw std::invalid_argument("重みの個数または深さ上限が不正です");
    }
}

std::string KirikawaEngine::name() const {
    return "kirikawa_minami";
}

shogi::SearchResult KirikawaEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    shogi::SearchResult result;
    const std::vector<shogi::Move> moves = shogi::generate_legal_moves(position);
    if (moves.empty()) {
        result.action = shogi::EngineAction::Resign;
        result.info = "no_legal_moves";
        return result;
    }
    alpha_beta::SearchOptions options;
    options.max_depth =
        static_cast<int>(std::min<unsigned>(limits.depth_limit.value_or(static_cast<unsigned>(max_depth_)), 64U));
    options.max_depth = std::max(options.max_depth, 1);
    if (limits.node_limit) {
        options.node_limit = static_cast<std::int64_t>(std::clamp<std::uint64_t>(*limits.node_limit, 1, 1ULL << 40U));
    }
    if (limits.time_limit) {
        options.time_limit_ms = std::max<std::int64_t>(limits.time_limit->count(), 1);
    }
    const LinearSearchEvaluator evaluator(weights_, spec_);
    const alpha_beta::SearchResult found = alpha_beta::AlphaBetaSearch(evaluator).search(position, options);
    result.best_move = found.best_move.value_or(moves.front());
    result.score_cp = found.score;
    result.nodes = found.nodes;
    result.depth = static_cast<unsigned>(found.depth_reached);
    result.info = found.depth_reached < options.max_depth ? "stopped_by_limit" : "depth_completed";
    return result;
}

best::Participant make_kirikawa_participant(const FeatureSpec& spec, const std::string& model_version,
                                            const int max_depth) {
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = "kirikawa_minami";
    participant.layer = best::LayerType::raw;
    participant.model_id = "kirikawa_minami_linear";
    participant.model_version = model_version;
    participant.search_config_hash = best::compute_config_hash(std::map<std::string, std::string>{
        {"search", "alpha_beta"}, {"features", feature_version(spec)}, {"max_depth", std::to_string(max_depth)}});
    participant.orchestrator_config_hash =
        best::compute_config_hash(std::map<std::string, std::string>{{"orchestrator", "none"}});
    participant.time_control_config_hash =
        best::compute_config_hash(std::map<std::string, std::string>{{"time_control", "search_limits"}});
    participant.id = best::participant_id(participant);
    const std::vector<std::string> errors = best::validate_participant(participant);
    if (!errors.empty()) {
        throw std::invalid_argument("桐川南の参加者情報が不正です: " + errors.front());
    }
    return participant;
}

} /* namespace kadoka::linear_eval */
