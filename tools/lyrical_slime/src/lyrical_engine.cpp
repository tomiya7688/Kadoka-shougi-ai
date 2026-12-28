#include "kadoka/lyrical_slime/lyrical_engine.hpp"

#include "kadoka/repetition.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <numeric>
#include <sstream>
#include <stdexcept>
#include <unordered_map>
#include <utility>
#include <vector>

namespace kadoka::lyrical_slime {

namespace {

using Clock = std::chrono::steady_clock;

// 終局の勝ち負けの値。neural の出力（-1 から 1）より外側に置き、手数が短い勝ちを優先する。
constexpr float kMateValue = 2.0f;

// { "責務": { "Candidate": "着手と事前確率の組を表す" } }
struct Candidate {
    shogi::Move move{};
    float prior = 0.0f;
    bool tactical = false;
};

// { "責務": { "Evaluation": "1局面の value と、事前確率の降順に並んだ合法手を保持する" } }
struct Evaluation {
    float value = 0.0f;
    std::vector<Candidate> moves;
};

// { "責務": { "Stopped": "予算切れか取消で探索を打ち切る内部の合図" } }
struct Stopped {
    StopReason reason;
};

// { "責務": { "Node": "PUCT の1局面の訪問統計を保持する" } }
struct Node {
    bool expanded = false;
    float prior = 0.0f;
    float value_sum = 0.0f;
    std::uint32_t visits = 0;
    shogi::Move move{};
    std::vector<Candidate> pending;
    std::vector<std::unique_ptr<Node>> children;
};

/*
{
  "責務": { "Searcher": "1回の着手の探索状態（予算・評価の記憶・経路）を持ち、AlphaBeta と PUCT を実行する" }
}
*/
class Searcher {
  public:
    /*
    {
      "責務": { "Searcher": "予算と履歴を受け取る" },
      "引数": { "model": "モデル", "config": "探索の設定", "limits": "上限", "history": "末尾が根の局面列", "cancel": "取消の合図" }
    }
    */
    Searcher(const BoardMobileNet& model, const LyricalConfig& config, const shogi::SearchLimits& limits,
             std::vector<shogi::Position> history, const std::atomic<bool>* cancel)
        : model_(model), config_(config), limits_(limits), path_(std::move(history)), cancel_(cancel),
          start_(Clock::now()) {}

    /*
    {
      "責務": { "run": "段階と方式に従って着手を選ぶ" },
      "戻り値": "着手（合法手が無ければ空）",
      "処理": ["根を評価する", "Raw は policy 最上位、Integrated は1手先の value、Full は AlphaBeta か PUCT"]
    }
    */
    std::optional<shogi::Move> run() {
        const shogi::Position root = path_.back();
        ++trace_.nodes;
        // 根の評価は予算の確認前に行い、取消や極小の予算でも合法手を返せるようにする。
        const Evaluation& eval = evaluate(root, false);
        trace_.root_legal = eval.moves.size();
        std::optional<shogi::Move> best;
        if (eval.moves.empty()) {
            trace_.stop = StopReason::NoLegalMoves;
            trace_.value = -kMateValue;
        } else {
            best = eval.moves.front().move;
            trace_.value = eval.value;
            try {
                if (config_.tier == EvaluationTier::Raw) {
                    record_candidates({eval.moves.front()});
                } else if (config_.tier == EvaluationTier::Integrated) {
                    alpha_beta_root(candidates(eval, width_or_all(config_.root_width)), 1, 0, best);
                    trace_.completed_depth = 1;
                } else if (config_.search == SearchMode::AlphaBeta) {
                    run_alpha_beta(eval, best);
                } else {
                    run_puct(eval, best);
                }
            } catch (const Stopped& stopped) {
                trace_.stop = stopped.reason;
            }
        }
        trace_.unique_nodes = cache_.size();
        trace_.elapsed_seconds = std::chrono::duration<double>(Clock::now() - start_).count();
        return best;
    }

    // { "責務": { "trace": "探索の記録を返す" }, "戻り値": "記録" }
    const SearchTrace& trace() const {
        return trace_;
    }

  private:
    // { "責務": { "width_or_all": "0 を全合法手とする候補数へ変換する" }, "引数": { "width": "設定の幅" }, "戻り値": "候補数の上限" }
    static std::size_t width_or_all(int width) {
        return width == 0 ? static_cast<std::size_t>(-1) : static_cast<std::size_t>(width);
    }

    // { "責務": { "check_budget": "取消・時間・ノードの上限を確認する" }, "エラー": "超過していれば Stopped を投げる" }
    void check_budget() const {
        if (cancel_ != nullptr && cancel_->load()) {
            throw Stopped{StopReason::Cancelled};
        }
        if (limits_.time_limit && Clock::now() - start_ >= *limits_.time_limit) {
            throw Stopped{StopReason::TimeLimit};
        }
        if (limits_.node_limit && trace_.nodes >= *limits_.node_limit) {
            throw Stopped{StopReason::NodeLimit};
        }
    }

    /*
    {
      "責務": { "evaluate": "局面を neural 評価し、結果を記憶して返す" },
      "引数": { "position": "局面", "limited": "true なら評価回数の上限を確認する" },
      "戻り値": "value と事前確率順の合法手",
      "処理": ["手数を除く SFEN と反復回数で記憶を引く", "同点は seed と着手の添字から作る順で並べる"]
    }
    */
    const Evaluation& evaluate(const shogi::Position& position, bool limited) {
        std::string key = position.to_sfen();
        key.erase(key.rfind(' '));
        std::size_t repeats = 0;
        for (const shogi::Position& past : path_) {
            repeats += shogi::detail::same_position(past, position) ? 1 : 0;
        }
        key += '#' + std::to_string(std::min<std::size_t>(repeats, 4));
        if (const auto found = cache_.find(key); found != cache_.end()) {
            return found->second;
        }
        Evaluation eval;
        const std::vector<shogi::Move> legal = shogi::generate_legal_moves(position);
        if (!legal.empty()) {
            if (limited && trace_.neural_evals >= config_.eval_limit) {
                throw Stopped{StopReason::EvalLimit};
            }
            ++trace_.neural_evals;
            const PolicyValueOutput output = model_.forward(encode_planes(position, path_));
            eval.value = output.value;
            std::vector<std::pair<float, std::uint64_t>> scores;
            float peak = -INFINITY;
            for (const shogi::Move& move : legal) {
                const std::size_t index = action_index(move, position.side_to_move());
                const float logit = config_.use_policy ? output.policy_logits[index] : 0.0f;
                peak = std::max(peak, logit);
                scores.emplace_back(logit, (index + 1) * 0x9E3779B97F4A7C15ULL ^ config_.seed * 0xBF58476D1CE4E5B9ULL);
            }
            std::vector<std::size_t> order(legal.size());
            std::iota(order.begin(), order.end(), 0);
            std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return scores[a] > scores[b]; });
            float total = 0.0f;
            for (const std::size_t i : order) {
                const float prior = std::exp(scores[i].first - peak);
                total += prior;
                const bool capture = !position.at(legal[i].to).empty();
                eval.moves.push_back({legal[i], prior, capture || legal[i].promote});
            }
            for (Candidate& candidate : eval.moves) {
                candidate.prior /= total;
            }
        }
        return cache_.emplace(std::move(key), std::move(eval)).first->second;
    }

    /*
    {
      "責務": { "candidates": "policy 上位の候補に、設定に応じて駒取りと成りを足して返す" },
      "引数": { "eval": "局面の評価", "width": "policy 上位から取る数" },
      "戻り値": "候補の列"
    }
    */
    std::vector<Candidate> candidates(const Evaluation& eval, std::size_t width) const {
        std::vector<Candidate> result;
        for (std::size_t i = 0; i < eval.moves.size(); ++i) {
            if (i < width || (config_.include_tactical && eval.moves[i].tactical)) {
                result.push_back(eval.moves[i]);
            }
        }
        return result;
    }

    // { "責務": { "record_candidates": "根で調べる候補の数と戦術的な手の数を記録する" }, "引数": { "moves": "候補" } }
    void record_candidates(const std::vector<Candidate>& moves) {
        trace_.root_candidates = moves.size();
        trace_.tactical_branches = static_cast<std::size_t>(
            std::count_if(moves.begin(), moves.end(), [](const Candidate& c) { return c.tactical; }));
    }

    /*
    {
      "責務": { "repetition_value": "経路末尾が千日手なら手番側の値を返す" },
      "戻り値": "引き分けは0、連続王手は王手した側の負け。千日手でなければ空"
    }
    */
    std::optional<float> repetition_value() const {
        const shogi::RepetitionResult result = shogi::adjudicate_repetition(path_);
        const shogi::Color side = path_.back().side_to_move();
        switch (result.status) {
        case shogi::RepetitionStatus::None:
            return std::nullopt;
        case shogi::RepetitionStatus::Draw:
            return 0.0f;
        case shogi::RepetitionStatus::BlackLosesPerpetualCheck:
            return side == shogi::Color::Black ? -kMateValue : kMateValue;
        case shogi::RepetitionStatus::WhiteLosesPerpetualCheck:
            return side == shogi::Color::White ? -kMateValue : kMateValue;
        }
        return std::nullopt;
    }

    /*
    {
      "責務": { "negamax": "経路末尾の局面を αβ で評価する" },
      "引数": { "depth": "残り深さ", "alpha": "下限", "beta": "上限", "extra": "内側の候補の追加数", "ply": "根からの手数" },
      "戻り値": "手番側の値"
    }
    */
    float negamax(int depth, float alpha, float beta, std::size_t extra, int ply) {
        check_budget();
        ++trace_.nodes;
        if (const auto value = repetition_value()) {
            return *value;
        }
        const shogi::Position position = path_.back();
        const Evaluation& eval = evaluate(position, true);
        if (eval.moves.empty()) {
            return -kMateValue + static_cast<float>(ply) * 0.001f;
        }
        if (depth == 0) {
            return eval.value;
        }
        const std::size_t base = width_or_all(config_.inner_width);
        const std::size_t width = base == static_cast<std::size_t>(-1) ? base : base + extra;
        float best = -INFINITY;
        for (const Candidate& candidate : candidates(eval, width)) {
            path_.push_back(position.after_move(candidate.move));
            const float score = -negamax(depth - 1, -beta, -std::max(alpha, best), extra, ply + 1);
            path_.pop_back();
            best = std::max(best, score);
            if (best >= beta) {
                break;
            }
        }
        return best;
    }

    /*
    {
      "責務": { "alpha_beta_root": "根の候補を1深さ分調べ、全て終えた時だけ最善手を更新する" },
      "引数": { "moves": "根の候補", "depth": "深さ（1以上）", "extra": "内側の追加幅", "best": "最善手の出力先" },
      "戻り値": "上位2手の評価差（候補が1手なら無限大）"
    }
    */
    float alpha_beta_root(const std::vector<Candidate>& moves, int depth, std::size_t extra,
                          std::optional<shogi::Move>& best) {
        record_candidates(moves);
        const std::size_t base_size = path_.size();
        const shogi::Position root = path_.back();
        float first = -INFINITY;
        float second = -INFINITY;
        shogi::Move chosen = moves.front().move;
        try {
            for (const Candidate& candidate : moves) {
                path_.push_back(root.after_move(candidate.move));
                // 上位2手の差を知るため、窓の下限は2番手の値にする。
                const float score = -negamax(depth - 1, -INFINITY, -second, extra, 1);
                path_.pop_back();
                if (score > first) {
                    second = first;
                    first = score;
                    chosen = candidate.move;
                } else {
                    second = std::max(second, score);
                }
            }
        } catch (const Stopped&) {
            path_.erase(path_.begin() + static_cast<std::ptrdiff_t>(base_size), path_.end());
            throw;
        }
        best = chosen;
        trace_.value = first;
        return first - second;
    }

    /*
    {
      "責務": { "run_alpha_beta": "反復深化し、余った予算を根の幅と不確かな分岐へ配る" },
      "引数": { "eval": "根の評価", "best": "最善手の出力先" },
      "処理": ["1. 深さを max_depth まで増やす", "2. 根の幅を倍にして全合法手まで広げる", "3. 上位2手の差が小さければ内側の幅を広げる"]
    }
    */
    void run_alpha_beta(const Evaluation& eval, std::optional<shogi::Move>& best) {
        const int max_depth = limits_.depth_limit ? static_cast<int>(*limits_.depth_limit) : config_.max_depth;
        std::size_t width = width_or_all(config_.root_width);
        std::vector<Candidate> moves = candidates(eval, width);
        float gap = INFINITY;
        for (int depth = 1; depth <= max_depth; ++depth) {
            gap = alpha_beta_root(moves, depth, 0, best);
            trace_.completed_depth = static_cast<unsigned>(depth);
        }
        if (!config_.dynamic_widening || max_depth < 1) {
            return;
        }
        while (moves.size() < eval.moves.size()) {
            width = std::max<std::size_t>(width * 2, 1);
            moves = candidates(eval, width);
            gap = alpha_beta_root(moves, max_depth, 0, best);
        }
        if (gap < config_.uncertainty_margin && config_.inner_width != 0) {
            alpha_beta_root(moves, max_depth, static_cast<std::size_t>(config_.inner_width), best);
        }
    }

    /*
    {
      "責務": { "simulate": "PUCT の1回の降下と逆伝播を行う" },
      "引数": { "node": "経路末尾に対応するノード", "ply": "根からの手数" },
      "戻り値": "手番側の値"
    }
    */
    float simulate(Node& node, unsigned ply) {
        check_budget();
        float value = 0.0f;
        const shogi::Position position = path_.back();
        const std::optional<float> repeated = ply > 0 ? repetition_value() : std::nullopt;
        if (repeated) {
            value = std::clamp(*repeated, -1.0f, 1.0f);
        } else if (!node.expanded) {
            ++trace_.nodes;
            const Evaluation& eval = evaluate(position, true);
            node.expanded = true;
            node.pending = eval.moves;
            value = eval.moves.empty() ? -1.0f : eval.value;
        } else if (node.pending.empty() && node.children.empty()) {
            value = -1.0f;
        } else {
            widen(node, ply);
            Node* selected = nullptr;
            float top = -INFINITY;
            const float scale = config_.c_puct * std::sqrt(static_cast<float>(node.visits));
            for (const auto& child : node.children) {
                const float q = child->visits == 0 ? 0.0f : -child->value_sum / static_cast<float>(child->visits);
                const float score = q + scale * child->prior / static_cast<float>(1 + child->visits);
                if (score > top) {
                    top = score;
                    selected = child.get();
                }
            }
            path_.push_back(position.after_move(selected->move));
            value = -simulate(*selected, ply + 1);
            path_.pop_back();
        }
        ++node.visits;
        node.value_sum += value;
        trace_.completed_depth = std::max(trace_.completed_depth, ply);
        return value;
    }

    /*
    {
      "責務": { "widen": "訪問回数に応じて子を増やす（dynamic widening）" },
      "引数": { "node": "展開済みノード", "ply": "根からの手数" },
      "処理": ["幅は設定値。dynamic_widening なら訪問回数の平方根を足す", "戦術的な手は設定に応じて必ず子にする"]
    }
    */
    void widen(Node& node, unsigned ply) const {
        const std::size_t base = width_or_all(ply == 0 ? config_.root_width : config_.inner_width);
        std::size_t width = base;
        if (config_.dynamic_widening && base != static_cast<std::size_t>(-1)) {
            width += static_cast<std::size_t>(std::sqrt(static_cast<float>(node.visits)));
        }
        for (auto it = node.pending.begin(); it != node.pending.end();) {
            if (node.children.size() < width || (config_.include_tactical && it->tactical)) {
                auto child = std::make_unique<Node>();
                child->move = it->move;
                child->prior = it->prior;
                node.children.push_back(std::move(child));
                it = node.pending.erase(it);
            } else {
                ++it;
            }
        }
    }

    /*
    {
      "責務": { "run_puct": "PUCT を回し、訪問回数が最大の子を選ぶ" },
      "引数": { "eval": "根の評価", "best": "最善手の出力先" }
    }
    */
    void run_puct(const Evaluation& eval, std::optional<shogi::Move>& best) {
        Node root;
        root.expanded = true;
        root.visits = 1;
        root.pending = eval.moves;
        const std::size_t base_size = path_.size();
        const auto finish = [&] {
            const Node* top = nullptr;
            std::vector<Candidate> searched;
            for (const auto& child : root.children) {
                searched.push_back({child->move, child->prior, false});
                for (const Candidate& candidate : eval.moves) {
                    if (candidate.move.from == child->move.from && candidate.move.to == child->move.to &&
                        candidate.move.drop_piece == child->move.drop_piece &&
                        candidate.move.promote == child->move.promote) {
                        searched.back().tactical = candidate.tactical;
                    }
                }
                if (child->visits > 0 && (top == nullptr || child->visits > top->visits)) {
                    top = child.get();
                }
            }
            record_candidates(searched);
            if (top != nullptr) {
                best = top->move;
                trace_.value = -top->value_sum / static_cast<float>(top->visits);
            }
        };
        try {
            for (int i = 0; i < config_.simulations; ++i) {
                simulate(root, 0);
                ++trace_.simulations;
            }
        } catch (const Stopped&) {
            path_.erase(path_.begin() + static_cast<std::ptrdiff_t>(base_size), path_.end());
            finish();
            throw;
        }
        finish();
    }

    const BoardMobileNet& model_;
    const LyricalConfig& config_;
    const shogi::SearchLimits& limits_;
    std::vector<shogi::Position> path_;
    const std::atomic<bool>* cancel_;
    Clock::time_point start_;
    // 参照を返すので、要素の参照が再ハッシュで無効にならない unordered_map を使う。
    std::unordered_map<std::string, Evaluation> cache_;
    SearchTrace trace_;
};

constexpr std::array<PureEntry, 5> kPureEntries{{
    {"pure_mobilenet_policy_v1", EvaluationTier::Raw, LyricalScale::S, true},
    {"pure_mobilenet_value_v1", EvaluationTier::Integrated, LyricalScale::S, false},
    {"pure_board_mobilenet_v1", EvaluationTier::Integrated, LyricalScale::S, true},
    {"pure_mobilenet_search_first_v1", EvaluationTier::Full, LyricalScale::XS, true},
    {"pure_mobilenet_distilled_v1", EvaluationTier::Raw, LyricalScale::S, true},
}};

} // namespace

std::string_view stop_reason_name(StopReason reason) {
    switch (reason) {
    case StopReason::Completed:
        return "completed";
    case StopReason::EvalLimit:
        return "eval_limit";
    case StopReason::NodeLimit:
        return "node_limit";
    case StopReason::TimeLimit:
        return "time_limit";
    case StopReason::Cancelled:
        return "cancelled";
    case StopReason::NoLegalMoves:
        return "no_legal_moves";
    }
    return "invalid";
}

LyricalSlimeEngine::LyricalSlimeEngine(std::shared_ptr<const BoardMobileNet> model, LyricalConfig config)
    : model_(std::move(model)), config_(config) {
    if (!model_ || model_->config().input_channels != kFeaturePlanes ||
        model_->config().policy_channels != kActionChannels) {
        throw std::invalid_argument("lyrical slime のモデルの入出力が合いません");
    }
    if (config_.max_depth < 1 || config_.simulations < 1 || config_.eval_limit < 1 || config_.root_width < 0 ||
        config_.inner_width < 0 || !(config_.c_puct >= 0.0f) || !(config_.uncertainty_margin >= 0.0f)) {
        throw std::invalid_argument("lyrical slime の設定値が不正です");
    }
}

std::string LyricalSlimeEngine::name() const {
    return "lyrical_slime";
}

shogi::SearchResult LyricalSlimeEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    const std::array<shogi::Position, 1> history{position};
    return search(shogi::SearchRequest{position, limits, shogi::SearchHistoryView{history}});
}

shogi::SearchResult LyricalSlimeEngine::search(const shogi::SearchRequest& request) {
    const auto positions = request.history.positions;
    if (positions.empty() || !shogi::detail::same_position(positions.back(), request.position)) {
        throw std::invalid_argument("search request history must end at the searched position");
    }
    Searcher searcher(*model_, config_, request.limits, {positions.begin(), positions.end()}, cancel_);
    const std::optional<shogi::Move> best = searcher.run();
    trace_ = searcher.trace();
    shogi::SearchResult result;
    if (best) {
        result.best_move = *best;
    } else {
        result.action = shogi::EngineAction::Resign;
    }
    result.score_cp = static_cast<std::int32_t>(std::lround(trace_.value * 1000.0f)); // 換算倍率は仮の値 #400
    result.nodes = trace_.nodes;
    result.depth = trace_.completed_depth;
    result.info = "stop=" + std::string(stop_reason_name(trace_.stop)) +
                  " evals=" + std::to_string(trace_.neural_evals) + " root=" + std::to_string(trace_.root_candidates) +
                  "/" + std::to_string(trace_.root_legal);
    return result;
}

bool LyricalSlimeEngine::history_aware() const {
    return true;
}

void LyricalSlimeEngine::set_cancel_flag(const std::atomic<bool>* cancel) {
    cancel_ = cancel;
}

const SearchTrace& LyricalSlimeEngine::trace() const {
    return trace_;
}

best::Participant make_registry_participant(const LyricalConfig& config, const BoardMobileNetConfig& model_config,
                                            const std::string& model_id) {
    best::Participant participant;
    participant.kind = best::ParticipantKind::experimental;
    participant.family = "lyrical_slime";
    participant.layer = config.tier == EvaluationTier::Raw          ? best::LayerType::raw
                        : config.tier == EvaluationTier::Integrated ? best::LayerType::integrated
                                                                    : best::LayerType::full;
    participant.model_id = model_id;
    participant.model_version = "v1";
    participant.search_config_hash = best::compute_config_hash(std::map<std::string, std::string>{
        {"search", config.search == SearchMode::AlphaBeta ? "alphabeta" : "puct"},
        {"max_depth", std::to_string(config.max_depth)},
        {"simulations", std::to_string(config.simulations)},
        {"eval_limit", std::to_string(config.eval_limit)},
        {"root_width", std::to_string(config.root_width)},
        {"inner_width", std::to_string(config.inner_width)},
        {"dynamic_widening", std::to_string(config.dynamic_widening)},
        {"include_tactical", std::to_string(config.include_tactical)},
        {"use_policy", std::to_string(config.use_policy)},
        {"uncertainty_margin", std::to_string(config.uncertainty_margin)},
        {"c_puct", std::to_string(config.c_puct)},
        {"seed", std::to_string(config.seed)},
        {"width", std::to_string(model_config.width)},
        {"block_count", std::to_string(model_config.block_count)},
        {"expansion", std::to_string(model_config.expansion)},
        {"value_hidden", std::to_string(model_config.value_hidden)},
        {"activation", model_config.activation == BlockActivation::ReLU6 ? "relu6" : "hswish"},
        {"use_se", std::to_string(model_config.use_se)},
        {"se_reduction", std::to_string(model_config.se_reduction)},
    });
    participant.orchestrator_config_hash = best::compute_config_hash(std::map<std::string, std::string>{
        {"orchestrator", "none"},
    });
    participant.time_control_config_hash = best::compute_config_hash(std::map<std::string, std::string>{
        {"time_control", "search_limits"},
    });
    participant.id = best::participant_id(participant);
    return participant;
}

std::span<const PureEntry> pure_entries() {
    return kPureEntries;
}

std::unique_ptr<LyricalSlimeEngine> make_pure_engine(std::string_view id, std::uint64_t seed,
                                                     std::shared_ptr<const BoardMobileNet> model) {
    for (const PureEntry& entry : kPureEntries) {
        if (entry.id != id) {
            continue;
        }
        if (!model) {
            if (entry.id == "pure_mobilenet_distilled_v1") {
                throw std::invalid_argument("蒸留版には蒸留済みの重みが必要です");
            }
            model = std::make_shared<const BoardMobileNet>(engine_config(entry.scale), seed);
        }
        LyricalConfig config;
        config.tier = entry.tier;
        config.use_policy = entry.use_policy;
        config.seed = seed;
        // value のみの参照版は policy で絞れないので全合法手を調べる。
        if (!entry.use_policy) {
            config.root_width = 0;
        }
        return std::make_unique<LyricalSlimeEngine>(std::move(model), config);
    }
    throw std::invalid_argument("未知の参照版です");
}

std::string dashboard_json(std::string_view scale_label, const BoardMobileNet& model, const LyricalConfig& config,
                           const SearchTrace& trace, QuantizationMode quantization, std::string_view provenance) {
    for (const std::string_view text : {scale_label, provenance}) {
        for (const char c : text) {
            if (c == '"' || c == '\\' || static_cast<unsigned char>(c) < 0x20) {
                throw std::invalid_argument("dashboard の文字列に使えない文字があります");
            }
        }
    }
    const double per_second =
        trace.elapsed_seconds > 0.0 ? search_capacity(trace.neural_evals, trace.elapsed_seconds) : 0.0;
    const double latency_ms =
        trace.neural_evals > 0 ? trace.elapsed_seconds * 1000.0 / static_cast<double>(trace.neural_evals) : 0.0;
    const double sims_per_second =
        trace.elapsed_seconds > 0.0 ? static_cast<double>(trace.simulations) / trace.elapsed_seconds : 0.0;
    std::ostringstream out;
    out << "{\"model_size\":\"" << scale_label << "\",\"parameters\":" << model.parameter_count()
        << ",\"width\":" << model.config().width << ",\"depth\":" << model.config().block_count
        << ",\"ms_per_eval\":" << latency_ms << ",\"evals_per_second\":" << per_second
        << ",\"raw_rating\":null,\"full_rating\":null,\"exploration_gain\":null"
        << ",\"completed_depth\":" << trace.completed_depth << ",\"root_width\":" << trace.root_candidates
        << ",\"unique_nodes\":" << trace.unique_nodes << ",\"simulations_per_second\":" << sims_per_second
        << ",\"search\":\"" << (config.search == SearchMode::AlphaBeta ? "alphabeta" : "puct")
        << "\",\"quantization\":\""
        << (quantization == QuantizationMode::FP32   ? "fp32"
            : quantization == QuantizationMode::FP16 ? "fp16"
                                                     : "int8")
        << "\",\"provenance\":\"" << provenance << "\"}";
    return out.str();
}

} // namespace kadoka::lyrical_slime
