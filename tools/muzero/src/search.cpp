#include "kadoka/muzero/search.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <random>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::muzero {
namespace {

/*
{
  "責務": { "Edge": "節点から出る行動1件" },
  "フィールド": { "action": "行動", "move": "実手（潜在木の内部では未使用）", "prior": "方策の確率", "child": "展開済みの子の添字。未展開は -1" }
}
*/
struct Edge {
    Action action{};
    Move move{};
    double prior{0.0};
    std::ptrdiff_t child{-1};
};

/*
{
  "責務": { "Node": "探索木の節点" },
  "フィールド": {
    "latent": "潜在探索の状態", "position": "既知ルール探索の局面", "reward": "親から来た行動の報酬",
    "value_sum": "この節点の手番から見た価値の合計", "visits": "訪問回数", "edges": "子の行動。終局では空"
  }
}
*/
struct Node {
    Latent latent;
    std::optional<Position> position;
    double reward{0.0};
    double value_sum{0.0};
    std::uint64_t visits{0};
    std::vector<Edge> edges;
};

/*
{
  "責務": { "set_priors": "各行動の logit を softmax して事前確率にする" },
  "引数": { "edges": "行動の列", "prediction": "予測" }
}
*/
void set_priors(std::vector<Edge>& edges, const Prediction& prediction) {
    double top = -std::numeric_limits<double>::infinity();
    for (const Edge& e : edges) {
        top = std::max<double>(top, prediction.logit(e.action));
    }
    double sum = 0.0;
    for (Edge& e : edges) {
        e.prior = std::exp(prediction.logit(e.action) - top);
        sum += e.prior;
    }
    for (Edge& e : edges) {
        e.prior /= sum;
    }
}

/*
{
  "責務": { "legal_edges": "局面の合法手を行動の列にする" },
  "引数": { "position": "局面" },
  "戻り値": { "edges": "事前確率は未設定" }
}
*/
std::vector<Edge> legal_edges(const Position& position) {
    std::vector<Edge> edges;
    for (const Move& move : generate_legal_moves(position)) {
        edges.push_back({encode_action(move, position.side_to_move()), move, 0.0, -1});
    }
    return edges;
}

/*
{
  "責務": { "latent_edges": "ルールを使わず、行動空間全体から方策上位を選ぶ" },
  "処理": ["行動空間として定義できない組（打ちの成り、同じ升への移動）だけを除く", "logit の上位 count 件を残して softmax する"],
  "引数": { "prediction": "予測", "count": "残す件数" },
  "戻り値": { "edges": "上位の行動" }
}
*/
std::vector<Edge> latent_edges(const Prediction& prediction, std::size_t count) {
    std::vector<std::pair<float, Action>> all;
    all.reserve(81 * 80 * 2 + 7 * 81);
    for (std::uint8_t from = 0; from < kFromSlots; ++from) {
        for (std::uint8_t to = 0; to < 81; ++to) {
            for (const bool promote : {false, true}) {
                if (from == to || (from >= 81 && promote)) {
                    continue;
                }
                const Action action{from, to, promote};
                all.emplace_back(prediction.logit(action), action);
            }
        }
    }
    count = std::min(count, all.size());
    std::partial_sort(all.begin(), all.begin() + static_cast<std::ptrdiff_t>(count), all.end(),
                      [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<Edge> edges;
    for (std::size_t i = 0; i < count; ++i) {
        edges.push_back({all[i].second, {}, 0.0, -1});
    }
    set_priors(edges, prediction);
    return edges;
}

} // namespace

PlanningEngine::PlanningEngine(std::shared_ptr<const RepresentationModel> representation,
                               std::shared_ptr<const DynamicsModel> dynamics,
                               std::shared_ptr<const PredictionModel> prediction, SearchConfig config)
    : representation_(std::move(representation)), dynamics_(std::move(dynamics)), prediction_(std::move(prediction)),
      config_(config) {
    if (!representation_ || !prediction_ || config_.simulations == 0 || config_.max_children == 0) {
        throw std::invalid_argument("invalid planning engine arguments");
    }
}

std::string PlanningEngine::name() const {
    return dynamics_ ? "muzero-latent" : "muzero-known-rules";
}

SearchOutcome PlanningEngine::plan(const Position& position, const SearchLimits& limits) const {
    const auto started = std::chrono::steady_clock::now();
    SearchOutcome out;
    std::vector<Node> nodes(1);
    nodes[0].edges = legal_edges(position);
    if (nodes[0].edges.empty()) {
        return out;
    }
    nodes[0].latent = representation_->represent(encode_observation(position));
    nodes[0].position = position;
    set_priors(nodes[0].edges, prediction_->predict(nodes[0].latent));

    const std::uint64_t budget = limits.node_limit.value_or(config_.simulations);
    std::vector<std::size_t> path;
    while (out.simulations < budget) {
        if (limits.time_limit && std::chrono::steady_clock::now() - started >= *limits.time_limit) {
            break;
        }
        path.assign(1, 0);
        double leaf = 0.0;
        while (true) {
            const std::size_t current = path.back();
            if (nodes[current].edges.empty()) {
                break; // 終局節点は追加の価値を持たない
            }
            std::size_t chosen = 0;
            double best = -std::numeric_limits<double>::infinity();
            const double total = std::sqrt(static_cast<double>(nodes[current].visits) + 1.0);
            for (std::size_t i = 0; i < nodes[current].edges.size(); ++i) {
                const Edge& edge = nodes[current].edges[i];
                // 勝敗の範囲は既知なので Q を [-1,1] から [0,1] へ写す。未訪問は引分(0.5)とする
                double q = 0.5;
                double visits = 0.0;
                if (edge.child >= 0) {
                    const Node& child = nodes[static_cast<std::size_t>(edge.child)];
                    visits = static_cast<double>(child.visits);
                    q = (std::clamp(child.reward - child.value_sum / visits, -1.0, 1.0) + 1.0) / 2.0;
                }
                const double score = q + config_.c_puct * edge.prior * total / (1.0 + visits);
                if (score > best) {
                    best = score;
                    chosen = i;
                }
            }
            const std::ptrdiff_t existing = nodes[current].edges[chosen].child;
            if (existing >= 0) {
                path.push_back(static_cast<std::size_t>(existing));
                continue;
            }
            // 展開: 潜在探索は dynamics、既知ルール探索は Core で次の状態を作る
            const Edge edge = nodes[current].edges[chosen];
            Node child;
            if (dynamics_) {
                Transition t = dynamics_->step(nodes[current].latent, edge.action);
                child.latent = std::move(t.latent);
                child.reward = t.reward;
                const Prediction p = prediction_->predict(child.latent);
                child.edges = latent_edges(p, config_.max_children);
                leaf = p.value;
            } else {
                child.position = nodes[current].position->after_move(edge.move);
                const TerminalPositionResult terminal = adjudicate_terminal_position(*child.position);
                out.rule_calls += 2;
                if (terminal.status != TerminalPositionStatus::Ongoing) {
                    // 終局させた手に報酬を与え、終局局面の価値は 0 とする
                    child.reward = !terminal.winner                                     ? 0.0
                                   : *terminal.winner == child.position->side_to_move() ? -1.0
                                                                                        : 1.0;
                    leaf = 0.0;
                } else {
                    const Prediction p =
                        prediction_->predict(representation_->represent(encode_observation(*child.position)));
                    child.edges = legal_edges(*child.position);
                    ++out.rule_calls;
                    set_priors(child.edges, p);
                    leaf = p.value;
                }
            }
            nodes[current].edges[chosen].child = static_cast<std::ptrdiff_t>(nodes.size());
            path.push_back(nodes.size());
            nodes.push_back(std::move(child));
            break;
        }
        for (std::size_t i = path.size(); i-- > 0;) {
            Node& node = nodes[path[i]];
            node.value_sum += leaf;
            ++node.visits;
            leaf = node.reward - leaf;
        }
        ++out.simulations;
    }

    std::uint64_t most = 0;
    double prior = -1.0;
    for (std::size_t i = 0; i < nodes[0].edges.size(); ++i) {
        const Edge& edge = nodes[0].edges[i];
        const std::uint64_t visits = edge.child < 0 ? 0 : nodes[static_cast<std::size_t>(edge.child)].visits;
        out.moves.push_back(edge.move);
        out.visits.push_back(visits);
        if (visits > most || (visits == most && edge.prior > prior)) {
            most = visits;
            prior = edge.prior;
            out.best = i;
        }
    }
    out.value = nodes[0].visits == 0 ? 0.0 : nodes[0].value_sum / static_cast<double>(nodes[0].visits);
    return out;
}

SearchResult PlanningEngine::search(const Position& position, const SearchLimits& limits) {
    const SearchOutcome outcome = plan(position, limits);
    SearchResult result;
    if (outcome.moves.empty()) {
        result.action = EngineAction::Resign;
        return result;
    }
    result.best_move = outcome.moves[outcome.best];
    result.score_cp = static_cast<std::int32_t>(std::lround(outcome.value * 1000.0)); // 仮の換算 #221
    result.nodes = outcome.simulations;
    result.info = name() + " rule_calls=" + std::to_string(outcome.rule_calls);
    return result;
}

namespace {

/*
{
  "責務": { "game_end": "Core の終局と千日手の判定" },
  "引数": { "history": "局面の履歴（末尾が現局面）" },
  "戻り値": { "winner": "終局していなければ空。引分は内側が空" }
}
*/
std::optional<std::optional<Color>> game_end(const std::vector<Position>& history) {
    const TerminalPositionResult terminal = adjudicate_terminal_position(history.back());
    if (terminal.status != TerminalPositionStatus::Ongoing) {
        return terminal.winner;
    }
    // 4回出現には13局面以上が必要
    if (history.size() >= 13) {
        const RepetitionStatus status = adjudicate_repetition(history).status;
        if (status == RepetitionStatus::Draw) {
            return std::optional<Color>{};
        }
        if (status != RepetitionStatus::None) {
            // 連続王手の反則は、反則した側の負け
            return std::optional<Color>{status == RepetitionStatus::BlackLosesPerpetualCheck ? Color::White
                                                                                             : Color::Black};
        }
    }
    return std::nullopt;
}

} // namespace

MatchReport play_match(Engine& first, Engine& second, std::uint32_t games, std::uint32_t opening_plies,
                       std::uint32_t max_ply, std::uint64_t seed, const SearchLimits& limits) {
    MatchReport report;
    for (std::uint32_t game = 0; game < games; ++game) {
        std::mt19937_64 random(seed + game / 2);
        std::vector<Position> history{Position::startpos()};
        for (std::uint32_t ply = 0; ply < opening_plies && !game_end(history); ++ply) {
            const std::vector<Move> moves = generate_legal_moves(history.back());
            history.push_back(history.back().after_move(moves[random() % moves.size()]));
        }
        const Color first_color = game % 2 == 0 ? Color::Black : Color::White;
        std::optional<std::optional<Color>> end;
        for (std::uint32_t ply = 0; !(end = game_end(history)) && ply < max_ply; ++ply) {
            const Position current = history.back();
            const bool is_first = current.side_to_move() == first_color;
            SideStats& stats = is_first ? report.first : report.second;
            const auto started = std::chrono::steady_clock::now();
            const SearchResult result =
                (is_first ? first : second).search(SearchRequest{current, limits, SearchHistoryView{history}});
            stats.elapsed += std::chrono::steady_clock::now() - started;
            stats.nodes += result.nodes;
            if (result.action != EngineAction::Move) {
                end = std::optional<Color>{opposite(current.side_to_move())};
                break;
            }
            const std::string usi = move_to_usi(result.best_move);
            const std::vector<Move> legal = generate_legal_moves(current);
            if (std::none_of(legal.begin(), legal.end(), [&](const Move& m) { return move_to_usi(m) == usi; })) {
                throw std::runtime_error("engine returned an illegal move: " + usi);
            }
            ++stats.moves;
            history.push_back(current.after_move(result.best_move));
        }
        if (!end || !*end) {
            ++report.draws;
        } else {
            ++(**end == first_color ? report.first : report.second).wins;
        }
    }
    return report;
}

std::vector<TrainingSample> self_play_samples(const PlanningEngine& actor, std::size_t unroll_steps,
                                              std::uint32_t max_ply, std::uint64_t seed) {
    std::mt19937_64 random(seed);
    std::vector<Position> history{Position::startpos()};
    std::vector<TrainingStep> steps;
    std::optional<std::optional<Color>> end;
    for (std::uint32_t ply = 0; !(end = game_end(history)) && ply < max_ply; ++ply) {
        const Position& current = history.back();
        const SearchOutcome outcome = actor.plan(current, {});
        TrainingStep step;
        std::uint64_t total = 0;
        for (const std::uint64_t v : outcome.visits) {
            total += v;
        }
        std::uint64_t ticket = random() % total;
        std::size_t chosen = 0;
        while (ticket >= outcome.visits[chosen]) {
            ticket -= outcome.visits[chosen++];
        }
        for (std::size_t i = 0; i < outcome.moves.size(); ++i) {
            step.actions.push_back(encode_action(outcome.moves[i], current.side_to_move()));
            step.policy.push_back(static_cast<float>(outcome.visits[i]) / static_cast<float>(total));
        }
        step.action = step.actions[chosen];
        steps.push_back(std::move(step));
        Position next = current.after_move(outcome.moves[chosen]);
        history.push_back(std::move(next));
    }
    const std::optional<Color> winner = end ? *end : std::optional<Color>{};
    // 終局まで進んだ場合は、終局局面（方策なし・価値0）も段に含め、最後の手に報酬を与える
    if (end && !steps.empty()) {
        if (winner) {
            steps.back().reward = *winner == history[history.size() - 2].side_to_move() ? 1.0F : -1.0F;
        }
        steps.emplace_back();
    }
    for (std::size_t i = 0; i + 1 < history.size() && winner; ++i) {
        steps[i].value = *winner == history[i].side_to_move() ? 1.0F : -1.0F;
    }
    std::vector<TrainingSample> samples;
    for (std::size_t i = 0; i + 1 < history.size(); ++i) {
        TrainingSample sample{encode_observation(history[i]), {}};
        for (std::size_t k = i; k < steps.size() && k <= i + unroll_steps; ++k) {
            sample.steps.push_back(steps[k]);
        }
        samples.push_back(std::move(sample));
    }
    return samples;
}

} // namespace kadoka::shogi::muzero
