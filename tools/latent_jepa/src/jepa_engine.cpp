#include "kadoka/latent_jepa/jepa_engine.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/best/manifest.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <map>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace kadoka::latent_jepa {
namespace {

using shogi::Color;
using shogi::Move;
using shogi::Position;

/* {
  "責務": {"mix": "splitmix64 で値を混ぜる"}, "引数": {"x": "入力"}, "戻り値": {"y": "混ぜた値"}
} */
std::uint64_t mix(std::uint64_t x) {
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31);
}

/* {
  "責務": {"oriented": "マスの番号を視点に合わせる"},
  "引数": {"square": "マス", "perspective": "視点"},
  "戻り値": {"index": "後手視点では180度回した番号"}
} */
std::size_t oriented(shogi::Square square, Color perspective) {
    /* Position::board の並び（段ごと、筋の順） */
    const std::size_t index = (square.rank - 1U) * 9U + (square.file - 1U);
    return perspective == Color::Black ? index : 80 - index;
}

/* {
  "責務": {"encode_move": "指し手の one-hot を書き込む"},
  "引数": {"out": "書込先（kMoveDim 件以上の空き）", "offset": "開始位置", "move": "指し手", "perspective": "視点"}
} */
void encode_move(std::vector<double>& out, std::size_t offset, const Move& move, Color perspective) {
    const std::size_t from =
        move.is_drop() ? 81 + static_cast<std::size_t>(move.drop_piece) - 1 : oriented(*move.from, perspective);
    out[offset + from] = 1.0;
    out[offset + 88 + oriented(move.to, perspective)] = 1.0;
    out[offset + 169] = move.promote ? 1.0 : 0.0;
}

/* {
  "責務": {"Sample": "WDL ヘッドの学習例"}, "フィールド": {"observation": "観測特徴", "label": "0勝ち 1引分 2負け"}
} */
struct Sample {
    std::vector<double> observation{};
    std::size_t label = 1;
};

/* {
  "責務": {"teacher_latent": "EMA 教師で観測を潜在にする（予測器の目標と同じ空間）"},
  "引数": {"core": "潜在予測器", "observation": "観測特徴"},
  "戻り値": {"latent": "latent_dim 件"}
} */
std::vector<double> teacher_latent(const LatentJepa& core, const std::vector<double>& observation) {
    const auto& weights = core.target_weights();
    const std::size_t input = core.config().input_dim;
    std::vector<double> latent(core.config().latent_dim, 0.0);
    for (std::size_t i = 0; i < input; ++i) {
        if (observation[i] == 0.0) {
            continue;
        }
        for (std::size_t d = 0; d < latent.size(); ++d) {
            latent[d] += weights[d * input + i] * observation[i];
        }
    }
    return latent;
}

/* {
  "責務": {"self_play_move": "自己対局の手を選ぶ"},
  "処理": ["詰ます手があれば選ぶ", "駒取りがあれば半分の確率でその中から選ぶ", "それ以外は一様"],
  "引数": {"position": "局面", "legal": "合法手（非空）", "state": "乱数の状態"},
  "戻り値": {"move": "選んだ手"}
} */
Move self_play_move(const Position& position, const std::vector<Move>& legal, std::uint64_t& state) {
    std::vector<Move> captures;
    for (const Move& move : legal) {
        const auto next = position.after_move(move);
        /* 全手の終局判定は重いので、王手の手だけを確認する */
        if (shogi::is_in_check(next, next.side_to_move()) &&
            shogi::adjudicate_terminal_position(next).status != shogi::TerminalPositionStatus::Ongoing) {
            return move;
        }
        if (!position.at(move.to).empty()) {
            captures.push_back(move);
        }
    }
    state = mix(state);
    const bool take = !captures.empty() && (state & 1U) != 0;
    const std::vector<Move>& pool = take ? captures : legal;
    state = mix(state);
    return pool[state % pool.size()];
}

/* {
  "責務": {"weights_text": "重みを hash 用の文字列にする"}, "引数": {"values": "重み"}, "戻り値": {"text": "17桁の列"}
} */
std::string weights_text(const std::vector<double>& values) {
    std::ostringstream out;
    out.precision(17);
    for (const double v : values) {
        out << v << ',';
    }
    return out.str();
}

/* {
  "責務": {"search_hash": "探索条件の hash を作る"}, "引数": {"config": "探索条件"}, "戻り値": {"hash": "sha256"}
} */
std::string search_hash(const JepaSearchConfig& config) {
    std::ostringstream temperature;
    temperature.precision(17);
    temperature << config.policy_temperature;
    return kadoka::best::compute_config_hash(
        {{"reply_limit", std::to_string(config.reply_limit)},
         {"aggregation", config.aggregation == ReplyAggregation::worst ? "worst" : "mean"},
         {"policy_temperature", temperature.str()},
         {"seed", std::to_string(config.seed)}});
}

} // namespace

std::vector<double> observation_features(const Position& position, Color perspective) {
    std::vector<double> out(kObservationDim, 0.0);
    for (std::size_t index = 0; index < 81; ++index) {
        const shogi::Piece& piece = position.board()[index];
        if (piece.empty()) {
            continue;
        }
        const std::size_t square = perspective == Color::Black ? index : 80 - index;
        const std::size_t side = piece.color == perspective ? 0 : 1;
        out[side * 81 * 14 + (static_cast<std::size_t>(piece.type) - 1) * 81 + square] = 1.0;
    }
    /* 歩・香・桂・銀・金・角・飛の最大枚数 */
    constexpr std::array<double, 7> kMaxHand{18, 4, 4, 4, 4, 2, 2};
    for (std::size_t side = 0; side < 2; ++side) {
        const Color color = side == 0 ? perspective : shogi::opposite(perspective);
        const auto& hand = color == Color::Black ? position.hands().black : position.hands().white;
        for (std::size_t kind = 0; kind < 7; ++kind) {
            out[81 * 14 * 2 + side * 7 + kind] = hand[kind] / kMaxHand[kind];
        }
    }
    return out;
}

std::vector<double> action_features(const Move& move, const Move* reply, Color perspective) {
    std::vector<double> out(kActionDim, 0.0);
    encode_move(out, 0, move, perspective);
    if (reply != nullptr) {
        encode_move(out, kMoveDim, *reply, perspective);
        out[2 * kMoveDim] = 1.0;
    }
    return out;
}

Wdl JepaModel::wdl(std::span<const double> latent) const {
    const std::size_t dim = core.config().latent_dim;
    if (latent.size() != dim) {
        throw std::invalid_argument("latent の件数が一致しません");
    }
    std::array<double, 3> logit{};
    for (std::size_t c = 0; c < 3; ++c) {
        logit[c] = value_weights[c * (dim + 1) + dim];
        for (std::size_t d = 0; d < dim; ++d) {
            logit[c] += value_weights[c * (dim + 1) + d] * latent[d];
        }
    }
    const double top = *std::max_element(logit.begin(), logit.end());
    double sum = 0.0;
    for (double& value : logit) {
        value = std::exp(value - top);
        sum += value;
    }
    return Wdl{logit[0] / sum, logit[1] / sum, logit[2] / sum};
}

std::size_t JepaModel::memory_bytes() const noexcept {
    return sizeof(double) * (core.encoder_weights().size() + core.predictor_weights().size() +
                             core.target_weights().size() + value_weights.size());
}

JepaModel train_model(const JepaRecipe& recipe) {
    if (recipe.games == 0 || recipe.max_plies == 0 || recipe.epochs == 0 || recipe.batch_size < 2 ||
        !std::isfinite(recipe.value_learning_rate) || recipe.value_learning_rate <= 0.0) {
        throw std::invalid_argument("recipe の値域が不正です");
    }
    LatentJepaConfig config;
    config.input_dim = kObservationDim;
    config.latent_dim = recipe.latent_dim;
    config.action_dim = kActionDim;
    config.seed = recipe.seed;
    config.variance_weight = recipe.variance_weight;
    config.covariance_weight = recipe.covariance_weight;
    JepaModel model{LatentJepa(config)};

    std::vector<Transition> transitions;
    std::vector<Sample> samples;
    std::uint64_t state = mix(recipe.seed);
    for (std::size_t game = 0; game < recipe.games; ++game) {
        std::vector<Position> positions{Position::startpos()};
        std::vector<Move> moves;
        std::optional<Color> winner;
        while (moves.size() < recipe.max_plies) {
            const Position& current = positions.back();
            const auto terminal = shogi::adjudicate_terminal_position(current);
            if (terminal.status != shogi::TerminalPositionStatus::Ongoing) {
                winner = terminal.winner;
                break;
            }
            if (shogi::adjudicate_repetition(positions).status != shogi::RepetitionStatus::None) {
                break;
            }
            const auto legal = shogi::generate_legal_moves(current);
            moves.push_back(self_play_move(current, legal, state));
            positions.push_back(current.after_move(moves.back()));
        }
        if (winner) {
            ++model.decisive_games;
        }
        for (std::size_t ply = 0; ply < moves.size(); ++ply) {
            const Color mover = positions[ply].side_to_move();
            const std::size_t label = !winner ? 1 : (*winner == mover ? 0 : 2);
            for (std::size_t span = 1; span <= 2 && ply + span <= moves.size(); ++span) {
                const Move* reply = span == 2 ? &moves[ply + 1] : nullptr;
                Transition t{observation_features(positions[ply], mover), action_features(moves[ply], reply, mover),
                             observation_features(positions[ply + span], mover)};
                samples.push_back(Sample{t.next_observation, label});
                transitions.push_back(std::move(t));
            }
        }
    }
    if (transitions.size() < 2) {
        throw std::invalid_argument("学習に使える遷移が2件未満です");
    }
    model.transitions = transitions.size();

    for (std::size_t epoch = 0; epoch < recipe.epochs; ++epoch) {
        /* Fisher-Yates で順を決定的に入れ替える。端数の1件は落とす */
        for (std::size_t i = transitions.size() - 1; i > 0; --i) {
            state = mix(state);
            const std::size_t j = state % (i + 1);
            std::swap(transitions[i], transitions[j]);
            std::swap(samples[i], samples[j]);
        }
        const std::span<const Transition> all(transitions);
        for (std::size_t begin = 0; begin + 1 < all.size(); begin += recipe.batch_size) {
            model.core.train_step(all.subspan(begin, std::min(recipe.batch_size, all.size() - begin)));
        }
    }

    const std::size_t dim = recipe.latent_dim;
    model.value_weights.assign(3 * (dim + 1), 0.0);
    for (std::size_t epoch = 0; epoch < recipe.epochs; ++epoch) {
        for (const Sample& sample : samples) {
            const auto latent = teacher_latent(model.core, sample.observation);
            const Wdl p = model.wdl(latent);
            const std::array<double, 3> probability{p.win, p.draw, p.loss};
            for (std::size_t c = 0; c < 3; ++c) {
                const double step = recipe.value_learning_rate * (probability[c] - (sample.label == c ? 1.0 : 0.0));
                for (std::size_t d = 0; d < dim; ++d) {
                    model.value_weights[c * (dim + 1) + d] -= step * latent[d];
                }
                model.value_weights[c * (dim + 1) + dim] -= step;
            }
        }
    }

    std::ostringstream numbers;
    numbers.precision(17);
    numbers << recipe.value_learning_rate << ',' << recipe.variance_weight << ',' << recipe.covariance_weight;
    model.recipe_hash = kadoka::best::compute_config_hash({{"schema", "kadoka.latent_jepa.recipe.v1"},
                                                           {"seed", std::to_string(recipe.seed)},
                                                           {"games", std::to_string(recipe.games)},
                                                           {"max_plies", std::to_string(recipe.max_plies)},
                                                           {"epochs", std::to_string(recipe.epochs)},
                                                           {"batch_size", std::to_string(recipe.batch_size)},
                                                           {"latent_dim", std::to_string(recipe.latent_dim)},
                                                           {"weights", numbers.str()}});
    model.model_hash = kadoka::best::compute_config_hash({{"encoder", weights_text(model.core.encoder_weights())},
                                                          {"predictor", weights_text(model.core.predictor_weights())},
                                                          {"target", weights_text(model.core.target_weights())},
                                                          {"value", weights_text(model.value_weights)}});
    return model;
}

JepaEngine::JepaEngine(JepaModel model, const JepaSearchConfig& config) : model_(std::move(model)), config_(config) {
    if (!std::isfinite(config.policy_temperature) || config.policy_temperature <= 0.0) {
        throw std::invalid_argument("policy_temperature は正の有限値である必要があります");
    }
}

std::string JepaEngine::name() const {
    return "latent_jepa";
}

shogi::SearchResult JepaEngine::search(const Position& position, const shogi::SearchLimits& limits) {
    return run(position, limits, {});
}

bool JepaEngine::history_aware() const {
    return true;
}

shogi::SearchResult JepaEngine::search(const shogi::SearchRequest& request) {
    return run(request.position, request.limits, request.history.positions);
}

void JepaEngine::set_cancel(std::function<bool()> cancel) {
    cancel_ = std::move(cancel);
}

const std::vector<PolicyEntry>& JepaEngine::policy() const noexcept {
    return policy_;
}

shogi::SearchResult JepaEngine::run(const Position& position, const shogi::SearchLimits& limits,
                                    std::span<const Position> history) {
    const auto start = std::chrono::steady_clock::now();
    policy_.clear();
    shogi::SearchResult result;
    const auto legal = shogi::generate_legal_moves(position);
    if (legal.empty()) {
        result.action = shogi::EngineAction::Resign;
        return result;
    }
    result.best_move = legal.front();

    const auto stopped = [&] {
        return (cancel_ && cancel_()) || (limits.node_limit && result.nodes >= *limits.node_limit) ||
               (limits.time_limit && std::chrono::steady_clock::now() - start >= *limits.time_limit);
    };
    const Color mover = position.side_to_move();
    const auto root = observation_features(position, mover);
    std::vector<double> latent;
    std::vector<Position> line(history.begin(), history.end());
    if (line.empty()) {
        line.push_back(position);
    }

    /* Core が確定できる結果（詰み・反復）を mover 視点の値で返す。line の末尾が判定対象 */
    const auto decided = [&](const Position& next) -> std::optional<double> {
        /* 詰みは王手の局面だけを確認する。王手でない合法手なしは応手の列挙で扱う */
        if (shogi::is_in_check(next, next.side_to_move())) {
            const auto terminal = shogi::adjudicate_terminal_position(next);
            if (terminal.status != shogi::TerminalPositionStatus::Ongoing) {
                return terminal.winner == mover ? 1.0 : -1.0;
            }
        }
        const auto repetition = shogi::adjudicate_repetition(line).status;
        if (repetition == shogi::RepetitionStatus::Draw) {
            return 0.0;
        }
        if (repetition == shogi::RepetitionStatus::BlackLosesPerpetualCheck) {
            return mover == Color::Black ? -1.0 : 1.0;
        }
        if (repetition == shogi::RepetitionStatus::WhiteLosesPerpetualCheck) {
            return mover == Color::White ? -1.0 : 1.0;
        }
        return std::nullopt;
    };
    const auto predicted_value = [&](const Move& move, const Move* reply) {
        ++result.nodes;
        const Wdl p = model_.wdl(model_.core.predict(latent, action_features(move, reply, mover)));
        return p.win - p.loss;
    };

    std::vector<PolicyEntry> shallow;
    bool shallow_complete = false;
    if (!stopped()) {
        latent = model_.core.encode(root);
        shallow_complete = true;
        for (const Move& move : legal) {
            if (stopped()) {
                shallow_complete = false;
                break;
            }
            const Position next = position.after_move(move);
            line.push_back(next);
            const auto known = decided(next);
            shallow.push_back(PolicyEntry{move, known ? *known : predicted_value(move, nullptr), 0.0, 1});
            line.pop_back();
        }
    }

    std::vector<PolicyEntry> deep;
    const bool want_deep = !limits.depth_limit || *limits.depth_limit >= 2;
    if (shallow_complete && want_deep) {
        /* 浅い評価の高い順に深く読む */
        auto ordered = shallow;
        std::stable_sort(ordered.begin(), ordered.end(),
                         [](const PolicyEntry& a, const PolicyEntry& b) { return a.score > b.score; });
        bool complete = true;
        for (const PolicyEntry& entry : ordered) {
            if (stopped()) {
                complete = false;
                break;
            }
            const Position next = position.after_move(entry.move);
            line.push_back(next);
            if (const auto known = decided(next)) {
                deep.push_back(PolicyEntry{entry.move, *known, 0.0, 1});
                line.pop_back();
                continue;
            }
            const auto replies = shogi::generate_legal_moves(next);
            if (replies.empty()) {
                /* 合法手の無い相手は負け */
                deep.push_back(PolicyEntry{entry.move, 1.0, 0.0, 1});
                line.pop_back();
                continue;
            }
            /* 駒取りを先にし、残りは seed で決まる順にする */
            std::vector<std::pair<std::uint64_t, std::size_t>> order;
            for (std::size_t i = 0; i < replies.size(); ++i) {
                const std::uint64_t quiet = next.at(replies[i].to).empty() ? 1ULL << 63 : 0;
                order.emplace_back(quiet | (mix(config_.seed ^ mix(i + 1)) >> 1), i);
            }
            std::sort(order.begin(), order.end());
            if (config_.reply_limit != 0 && order.size() > config_.reply_limit) {
                order.resize(config_.reply_limit);
            }
            double worst = std::numeric_limits<double>::infinity();
            double sum = 0.0;
            std::size_t count = 0;
            for (const auto& [key, i] : order) {
                if (stopped()) {
                    complete = false;
                    break;
                }
                const Position after = next.after_move(replies[i]);
                line.push_back(after);
                const auto known = decided(after);
                const double value = known ? *known : predicted_value(entry.move, &replies[i]);
                line.pop_back();
                worst = std::min(worst, value);
                sum += value;
                ++count;
            }
            line.pop_back();
            if (!complete || count == 0) {
                complete = false;
                break;
            }
            const double score =
                config_.aggregation == ReplyAggregation::worst ? worst : sum / static_cast<double>(count);
            deep.push_back(PolicyEntry{entry.move, score, 0.0, count});
        }
        if (!complete) {
            deep.clear();
        }
    }

    const bool use_deep = !deep.empty();
    policy_ = use_deep ? std::move(deep) : std::move(shallow);
    result.depth = use_deep ? 2U : (policy_.empty() ? 0U : 1U);
    if (!policy_.empty()) {
        const auto best =
            std::max_element(policy_.begin(), policy_.end(),
                             [](const PolicyEntry& a, const PolicyEntry& b) { return a.score < b.score; });
        result.best_move = best->move;
        result.score_cp = static_cast<std::int32_t>(std::lround(best->score * 1000.0));
        double total = 0.0;
        const double top = best->score;
        for (PolicyEntry& entry : policy_) {
            entry.probability = std::exp((entry.score - top) / config_.policy_temperature);
            total += entry.probability;
        }
        for (PolicyEntry& entry : policy_) {
            entry.probability /= total;
        }
    }
    result.info = "latent_jepa model=" + model_.model_hash;
    return result;
}

kadoka::best::ParticipantId register_jepa_participant(kadoka::best::ParticipantRegistry& registry,
                                                      const JepaModel& model, const JepaSearchConfig& config) {
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::experimental;
    participant.family = "latent_jepa";
    participant.layer = kadoka::best::LayerType::raw;
    /* token には colon を使えないため、"sha256:" を除いた値を使う */
    participant.model_id = "latent-jepa-" + model.model_hash.substr(7);
    participant.model_version = "recipe-" + model.recipe_hash.substr(7);
    participant.search_config_hash = search_hash(config);
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = kadoka::best::compute_config_hash({{"limit", "node_or_time_limit"}});
    participant.id = kadoka::best::participant_id(participant);
    const auto id = participant.id;
    registry.register_participant(std::move(participant));
    return id;
}

} // namespace kadoka::latent_jepa
