#include "kadoka/tadashi/tadashi_sanouta.hpp"

#include "kadoka/movegen.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::tadashi {
namespace {

// 盤上の移動の語彙数（移動元・移動先・成り）。
constexpr std::size_t kBoardMoveCount = 81 * 81 * 2;
// 行動特徴の番号の配置。
constexpr std::size_t kFromBase = 1;
constexpr std::size_t kToBase = 82;
constexpr std::size_t kPairBase = 163;
constexpr std::size_t kPromoteFeature = kPairBase + 81 * 81;
constexpr std::size_t kDropKindBase = kPromoteFeature + 1;
constexpr std::size_t kDropFlagFeature = kDropKindBase + 7;
// 観測の持ち駒の開始位置。
constexpr std::size_t kHandBase = 81 * kPieceClassCount;
constexpr std::size_t kHandCap = 18;
// チェックポイントの先頭行。
constexpr std::string_view kCheckpointHeader = "tadashi_sanouta_checkpoint v1";

static_assert(kFeatureCount == kDropFlagFeature + 1, "行動特徴の配置が一致しません");

// {
//   責務: [square_index: 升を 0..80 の番号へ変換する],
//   処理: [1: 筋と段から 9 * (筋 - 1) + (段 - 1) を求める],
//   引数: [square: 升],
//   戻り値: [0 以上 81 未満の番号],
//   副作用: [なし],
//   エラー: [不正な升は std::invalid_argument]
// }
std::size_t square_index(const shogi::Square& square) {
    if (!square.valid())
        throw std::invalid_argument("不正な升です");
    return static_cast<std::size_t>(square.file - 1) * 9 + static_cast<std::size_t>(square.rank - 1);
}

// {
//   責務: [square_from_index: 0..80 の番号を升へ戻す],
//   処理: [1: 商から筋、余りから段を求める],
//   引数: [index: 升の番号（0 以上 81 未満）],
//   戻り値: [升],
//   副作用: [なし],
//   エラー: [なし]
// }
shogi::Square square_from_index(std::size_t index) {
    return shogi::Square{static_cast<std::uint8_t>(index / 9 + 1), static_cast<std::uint8_t>(index % 9 + 1)};
}

// {
//   責務: [drop_kind: 打てる駒種（歩〜飛）を 0..6 の番号へ変換する],
//   処理: [1: 駒種の値から 1 を引く] [2: 歩〜飛の範囲外は拒否する],
//   引数: [piece: 打つ駒種],
//   戻り値: [0 以上 7 未満の番号],
//   副作用: [なし],
//   エラー: [打てない駒種は std::invalid_argument]
// }
std::size_t drop_kind(shogi::PieceType piece) {
    const auto value = static_cast<std::uint8_t>(piece);
    if (value < static_cast<std::uint8_t>(shogi::PieceType::Pawn) ||
        value > static_cast<std::uint8_t>(shogi::PieceType::Rook))
        throw std::invalid_argument("打てない駒種です");
    return static_cast<std::size_t>(value - 1);
}

// {
//   責務: [require_finite_positive: 値が有限で正であることを確かめる],
//   処理: [1: NaN・無限大・0 以下を拒否する],
//   引数: [value: 検査する値] [label: エラーメッセージの項目名],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [条件に合わなければ std::invalid_argument]
// }
void require_finite_positive(double value, const char* label) {
    if (!std::isfinite(value) || value <= 0.0)
        throw std::invalid_argument(std::string(label) + " は有限かつ正である必要があります");
}

// {
//   責務: [feature_table: 全行動語彙の特徴番号を一度だけ作って再利用する],
//   処理: [1: 初回に全行動の action_features を計算する] [2: 以後は同じ表を返す],
//   引数: [なし],
//   戻り値: [行動語彙の番号順の特徴表],
//   副作用: [初回のみ静的な表を作る],
//   エラー: [なし]
// }
const std::vector<ActionFeatures>& feature_table() {
    static const std::vector<ActionFeatures> table = [] {
        std::vector<ActionFeatures> built;
        built.reserve(kActionCount);
        for (std::size_t action = 0; action < kActionCount; ++action)
            built.push_back(action_features(action));
        return built;
    }();
    return table;
}

// {
//   責務: [softmax: logit を温度つき softmax の確率へ変換する],
//   処理: [1: logit を温度で割る] [2: 最大値を引いて指数を取る] [3: 総和で割る],
//   引数: [logits: 行動ごとの logit] [temperature: 温度（有限で正）],
//   戻り値: [確率の列（総和は 1）],
//   副作用: [なし],
//   エラー: [温度が不正なら std::invalid_argument]
// }
std::vector<double> softmax(const std::vector<double>& logits, double temperature) {
    require_finite_positive(temperature, "温度");
    double top = -std::numeric_limits<double>::infinity();
    for (const double logit : logits)
        top = std::max(top, logit / temperature);
    std::vector<double> probs(logits.size());
    double total = 0.0;
    for (std::size_t i = 0; i < logits.size(); ++i) {
        probs[i] = std::exp(logits[i] / temperature - top);
        total += probs[i];
    }
    for (double& p : probs)
        p /= total;
    return probs;
}

// {
//   責務: [sample_index: 確率の列に従って番号を1つ引く],
//   処理: [1: 一様乱数で累積確率を超える番号を選ぶ] [2: 丸め誤差は最後の番号にする],
//   引数: [probs: 確率の列（総和は 1）] [rng: 乱数源],
//   戻り値: [選ばれた番号],
//   副作用: [rng の状態を進める],
//   エラー: [なし]
// }
std::size_t sample_index(const std::vector<double>& probs, std::mt19937_64& rng) {
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    const double u = unit(rng);
    double cumulative = 0.0;
    for (std::size_t i = 0; i < probs.size(); ++i) {
        cumulative += probs[i];
        if (u < cumulative)
            return i;
    }
    return probs.size() - 1;
}

// {
//   責務: [contains_move: 合法手の列に提案手が含まれるかを判定する],
//   処理: [1: 各合法手と同じ着手かを比べる],
//   引数: [legal: 合法手の列] [move: 提案手],
//   戻り値: [含まれれば true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool contains_move(const std::vector<Move>& legal, const Move& move) {
    return std::any_of(legal.begin(), legal.end(), [&](const Move& m) { return same_move(m, move); });
}

// {
//   責務: [hand_count_value: 持ち駒数を観測用に 0..1 へ正規化する],
//   処理: [1: 上限で打ち切る] [2: 上限で割る],
//   引数: [count: 持ち駒数],
//   戻り値: [0 以上 1 以下の値],
//   副作用: [なし],
//   エラー: [なし]
// }
double hand_count_value(std::uint8_t count) {
    return static_cast<double>(std::min<std::size_t>(count, kHandCap)) / static_cast<double>(kHandCap);
}

} // namespace

bool same_move(const Move& lhs, const Move& rhs) noexcept {
    if (lhs.from.has_value() != rhs.from.has_value())
        return false;
    if (lhs.from.has_value() && !(*lhs.from == *rhs.from))
        return false;
    return lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

std::size_t encode_action(const Move& move) {
    if (move.is_drop()) {
        if (move.promote)
            throw std::invalid_argument("打ちは成れません");
        return kBoardMoveCount + drop_kind(move.drop_piece) * 81 + square_index(move.to);
    }
    if (move.drop_piece != shogi::PieceType::None)
        throw std::invalid_argument("移動に打つ駒種は指定できません");
    const std::size_t pair = square_index(*move.from) * 81 + square_index(move.to);
    return pair * 2 + (move.promote ? 1 : 0);
}

Move decode_action(std::size_t action) {
    if (action >= kActionCount)
        throw std::out_of_range("行動語彙の範囲外です");
    if (action < kBoardMoveCount) {
        const std::size_t pair = action / 2;
        Move move{};
        move.from = square_from_index(pair / 81);
        move.to = square_from_index(pair % 81);
        move.promote = (action % 2) == 1;
        return move;
    }
    const std::size_t rest = action - kBoardMoveCount;
    Move move{};
    move.drop_piece = static_cast<shogi::PieceType>(rest / 81 + 1);
    move.to = square_from_index(rest % 81);
    return move;
}

ActionFeatures action_features(std::size_t action) {
    if (action >= kActionCount)
        throw std::out_of_range("行動語彙の範囲外です");
    ActionFeatures features{};
    auto push = [&features](std::size_t index) { features.indices[features.count++] = index; };
    push(0);
    const Move move = decode_action(action);
    if (move.is_drop()) {
        push(kToBase + square_index(move.to));
        push(kDropKindBase + drop_kind(move.drop_piece));
        push(kDropFlagFeature);
        return features;
    }
    const std::size_t from = square_index(*move.from);
    const std::size_t to = square_index(move.to);
    push(kFromBase + from);
    push(kToBase + to);
    push(kPairBase + from * 81 + to);
    if (move.promote)
        push(kPromoteFeature);
    return features;
}

std::vector<double> observe(const Position& position) {
    std::vector<double> observation(kObservationDim, 0.0);
    const shogi::Color side = position.side_to_move();
    for (std::size_t index = 0; index < 81; ++index) {
        const shogi::Piece piece = position.at(square_from_index(index));
        if (piece.empty())
            continue;
        const auto type = static_cast<std::size_t>(piece.type);
        const std::size_t klass = piece.color == side ? type : 14 + type;
        observation[index * kPieceClassCount + klass] = 1.0;
    }
    for (std::size_t i = 0; i < 7; ++i) {
        const auto piece_type = static_cast<shogi::PieceType>(i + 1);
        observation[kHandBase + i] = hand_count_value(position.hand_count(side, piece_type));
        observation[kHandBase + 7 + i] = hand_count_value(position.hand_count(shogi::opposite(side), piece_type));
    }
    return observation;
}

std::vector<Move> LegalityReferee::legal_moves(const Position& position) const {
    return shogi::generate_legal_moves(position);
}

bool LegalityReferee::judge(const Position& position, const Move& move) const {
    const std::vector<Move> legal = legal_moves(position);
    return contains_move(legal, move);
}

Position random_walk_position(std::mt19937_64& rng, std::size_t plies, const LegalityReferee& referee) {
    Position position = Position::startpos();
    for (std::size_t step = 0; step < plies; ++step) {
        const std::vector<Move> legal = referee.legal_moves(position);
        if (legal.empty())
            break;
        std::uniform_int_distribution<std::size_t> pick(0, legal.size() - 1);
        position = position.after_move(legal[pick(rng)]);
    }
    return position;
}

TadashiPolicy::TadashiPolicy(std::uint64_t seed)
    : projection_(kHiddenDim * kObservationDim), feature_weights_(kFeatureCount * kHiddenDim),
      feature_bias_(kFeatureCount, 0.0) {
    std::mt19937_64 rng(seed);
    std::uniform_real_distribution<double> small(-0.05, 0.05);
    for (double& w : projection_)
        w = small(rng);
    for (double& w : feature_weights_)
        w = small(rng);
}

TadashiPolicy::Forward TadashiPolicy::forward(std::span<const double> observation) const {
    if (observation.size() != kObservationDim)
        throw std::invalid_argument("観測の次元が一致しません");
    Forward result;
    result.hidden.assign(kHiddenDim, 0.0);
    for (std::size_t j = 0; j < kObservationDim; ++j) {
        const double value = observation[j];
        if (value == 0.0)
            continue;
        for (std::size_t i = 0; i < kHiddenDim; ++i)
            result.hidden[i] += projection_[i * kObservationDim + j] * value;
    }
    result.feature_scores.assign(kFeatureCount, 0.0);
    for (std::size_t f = 0; f < kFeatureCount; ++f) {
        double score = feature_bias_[f];
        for (std::size_t i = 0; i < kHiddenDim; ++i)
            score += feature_weights_[f * kHiddenDim + i] * result.hidden[i];
        result.feature_scores[f] = score;
    }
    const auto& table = feature_table();
    result.logits.assign(kActionCount, 0.0);
    for (std::size_t a = 0; a < kActionCount; ++a) {
        double logit = 0.0;
        for (std::size_t k = 0; k < table[a].count; ++k)
            logit += result.feature_scores[table[a].indices[k]];
        result.logits[a] = logit;
    }
    return result;
}

void TadashiPolicy::update(std::span<const double> observation, std::size_t action, LegalityBit bit,
                           double learning_rate, double temperature) {
    if (observation.size() != kObservationDim)
        throw std::invalid_argument("観測の次元が一致しません");
    if (action >= kActionCount)
        throw std::out_of_range("行動語彙の範囲外です");
    require_finite_positive(learning_rate, "学習率");
    require_finite_positive(temperature, "温度");

    const double reward = legality_reward(bit);
    const Forward fwd = forward(observation);
    const std::vector<double> probs = softmax(fwd.logits, temperature);
    const auto& table = feature_table();

    // 特徴得点の勾配: d log π(a) / d s_f = (ψ_af - Σ_j π_j ψ_jf) / T に報酬を掛ける。
    std::vector<double> expected(kFeatureCount, 0.0);
    for (std::size_t j = 0; j < kActionCount; ++j)
        for (std::size_t k = 0; k < table[j].count; ++k)
            expected[table[j].indices[k]] += probs[j];
    std::vector<double> grad_scores(kFeatureCount, 0.0);
    for (std::size_t f = 0; f < kFeatureCount; ++f)
        grad_scores[f] = reward * (-expected[f]) / temperature;
    for (std::size_t k = 0; k < table[action].count; ++k)
        grad_scores[table[action].indices[k]] += reward / temperature;

    // 隠れ表現の勾配は、更新前の重みで求める。
    std::vector<double> grad_hidden(kHiddenDim, 0.0);
    for (std::size_t f = 0; f < kFeatureCount; ++f) {
        if (grad_scores[f] == 0.0)
            continue;
        for (std::size_t i = 0; i < kHiddenDim; ++i)
            grad_hidden[i] += feature_weights_[f * kHiddenDim + i] * grad_scores[f];
    }

    for (std::size_t f = 0; f < kFeatureCount; ++f) {
        feature_bias_[f] += learning_rate * grad_scores[f];
        for (std::size_t i = 0; i < kHiddenDim; ++i)
            feature_weights_[f * kHiddenDim + i] += learning_rate * grad_scores[f] * fwd.hidden[i];
    }
    for (std::size_t j = 0; j < kObservationDim; ++j) {
        const double value = observation[j];
        if (value == 0.0)
            continue;
        for (std::size_t i = 0; i < kHiddenDim; ++i)
            projection_[i * kObservationDim + j] += learning_rate * grad_hidden[i] * value;
    }
}

void TadashiPolicy::set_feature_bias(std::size_t feature, double value) {
    if (feature >= kFeatureCount)
        throw std::invalid_argument("特徴番号の範囲外です");
    if (!std::isfinite(value))
        throw std::invalid_argument("バイアスは有限である必要があります");
    feature_bias_[feature] = value;
}

std::size_t select_action(const TadashiPolicy& policy, std::span<const double> observation,
                          const SelectionConfig& selection, std::mt19937_64& rng) {
    const TadashiPolicy::Forward fwd = policy.forward(observation);
    if (selection.mode == SelectionMode::Greedy) {
        std::size_t best = 0;
        for (std::size_t a = 1; a < fwd.logits.size(); ++a)
            if (fwd.logits[a] > fwd.logits[best])
                best = a;
        return best;
    }
    return sample_index(softmax(fwd.logits, selection.temperature), rng);
}

namespace {

// {
//   責務: [learn_position: 1局面で予算の回数だけ提案し、合否で方策を更新する],
//   処理: [1: 合法手が無ければ何もしない] [2: 提案を引いて判定し更新する] [3: 件数と記録を加える],
//   引数: [policy: 方策] [referee: 判定器] [position: 局面] [index: 記録に残す局面番号] [config: 学習設定]
//         [rng: 乱数源] [stats: 件数の加算先] [log: 記録の追記先（nullptr 可）],
//   戻り値: [],
//   副作用: [policy・rng・stats・log を変更する],
//   エラー: [なし]
// }
void learn_position(TadashiPolicy& policy, const LegalityReferee& referee, const Position& position, std::size_t index,
                    const TrainConfig& config, std::mt19937_64& rng, TrainStats& stats,
                    std::vector<FeedbackRecord>* log) {
    // 終局局面は、提案に対する合否の基準がないので使わない。
    if (referee.legal_moves(position).empty())
        return;
    ++stats.positions;
    const SelectionConfig selection{SelectionMode::Sample, config.temperature};
    const std::vector<double> observation = observe(position);
    for (std::size_t q = 0; q < config.proposals_per_position; ++q) {
        const std::size_t action = select_action(policy, observation, selection, rng);
        const LegalityBit bit = to_legality_bit(referee.judge(position, decode_action(action)));
        policy.update(observation, action, bit, config.learning_rate, config.temperature);
        ++stats.steps;
        if (bit == LegalityBit::Legal)
            ++stats.legal_feedback;
        else
            ++stats.illegal_feedback;
        if (log != nullptr)
            log->push_back(FeedbackRecord{index, action, bit});
    }
}

} // namespace

std::vector<double> action_probabilities(const TadashiPolicy& policy, std::span<const double> observation,
                                         double temperature) {
    return softmax(policy.forward(observation).logits, temperature);
}

TrainStats train(TadashiPolicy& policy, const LegalityReferee& referee, const TrainConfig& config) {
    require_finite_positive(config.learning_rate, "学習率");
    require_finite_positive(config.temperature, "温度");
    if (config.curriculum_plies.empty())
        throw std::invalid_argument("curriculum_plies が空です");

    std::mt19937_64 rng(config.seed);
    TrainStats stats{};
    for (const std::size_t plies : config.curriculum_plies) {
        for (std::size_t p = 0; p < config.positions_per_stage; ++p) {
            const Position position = random_walk_position(rng, plies, referee);
            learn_position(policy, referee, position, p, config, rng, stats, nullptr);
        }
    }
    return stats;
}

TrainStats train_on_positions(TadashiPolicy& policy, const LegalityReferee& referee,
                              std::span<const Position> positions, const TrainConfig& config,
                              std::vector<FeedbackRecord>* log) {
    require_finite_positive(config.learning_rate, "学習率");
    require_finite_positive(config.temperature, "温度");

    std::mt19937_64 rng(config.seed);
    TrainStats stats{};
    for (std::size_t p = 0; p < positions.size(); ++p)
        learn_position(policy, referee, positions[p], p, config, rng, stats, log);
    return stats;
}

EvalStats evaluate(const TadashiPolicy& policy, const LegalityReferee& referee, std::span<const Position> positions,
                   const EvalConfig& config, std::mt19937_64& rng) {
    require_finite_positive(config.temperature, "温度");
    if (!std::isfinite(config.prediction_threshold) || config.prediction_threshold < 0.0)
        throw std::invalid_argument("予測の閾値は有限で 0 以上である必要があります");

    EvalStats stats{};
    for (const Position& position : positions) {
        const std::vector<Move> legal = referee.legal_moves(position);
        if (legal.empty())
            continue;
        ++stats.positions;
        std::vector<bool> is_legal(kActionCount, false);
        for (const Move& move : legal)
            is_legal[encode_action(move)] = true;
        stats.legal_total += legal.size();
        stats.illegal_total += kActionCount - legal.size();

        const std::vector<double> observation = observe(position);
        const std::vector<double> probs = softmax(policy.forward(observation).logits, config.temperature);
        for (std::size_t s = 0; s < config.samples_per_position; ++s) {
            const std::size_t action = sample_index(probs, rng);
            ++stats.proposals;
            if (is_legal[action])
                ++stats.legal_proposals;
        }
        for (std::size_t a = 0; a < kActionCount; ++a) {
            if (is_legal[a])
                stats.legal_mass += probs[a];
            const bool predicted = probs[a] >= config.prediction_threshold;
            if (predicted) {
                ++stats.predicted_total;
                if (is_legal[a])
                    ++stats.predicted_legal;
            } else if (!is_legal[a]) {
                ++stats.illegal_rejected;
            }
        }
    }
    if (stats.positions > 0)
        stats.legal_mass /= static_cast<double>(stats.positions);
    if (stats.proposals > 0)
        stats.legality_rate = static_cast<double>(stats.legal_proposals) / static_cast<double>(stats.proposals);
    if (stats.predicted_total > 0)
        stats.precision = static_cast<double>(stats.predicted_legal) / static_cast<double>(stats.predicted_total);
    if (stats.legal_total > 0)
        stats.recall = static_cast<double>(stats.predicted_legal) / static_cast<double>(stats.legal_total);
    if (stats.illegal_total > 0)
        stats.illegal_rejection_rate =
            static_cast<double>(stats.illegal_rejected) / static_cast<double>(stats.illegal_total);
    return stats;
}

MoveDecision decide_move(const TadashiPolicy& policy, const LegalityReferee& referee, const Position& position,
                         const LeagueConfig& config, std::mt19937_64& rng) {
    MoveDecision decision{};
    const std::vector<Move> legal = referee.legal_moves(position);
    if (legal.empty()) {
        decision.no_legal_move = true;
        return decision;
    }
    const std::vector<double> observation = observe(position);
    const std::size_t attempts = config.mode == LeagueMode::RawLegality ? 1 : 1 + config.retry_budget;
    for (std::size_t attempt = 0; attempt < attempts; ++attempt) {
        const std::size_t action = select_action(policy, observation, config.selection, rng);
        const Move move = decode_action(action);
        const bool legal_flag = contains_move(legal, move);
        decision.telemetry.push_back(ProposalRecord{action, legal_flag});
        if (legal_flag) {
            decision.move = move;
            return decision;
        }
    }
    if (config.mode == LeagueMode::RawLegality) {
        decision.forfeit = true;
        return decision;
    }
    // 予算超過の補いは、提案の合法率に数えず別に記録する。
    decision.move = legal.front();
    decision.fallback_used = true;
    return decision;
}

void accumulate_raw(RawStats& stats, const MoveDecision& decision) noexcept {
    stats.proposals += decision.telemetry.size();
    for (const ProposalRecord& record : decision.telemetry)
        if (record.legal)
            ++stats.legal;
    if (decision.forfeit)
        ++stats.forfeits;
    if (decision.fallback_used)
        ++stats.fallbacks;
}

std::string serialize_checkpoint(const TadashiPolicy& policy) {
    std::string text;
    auto append_values = [&text](const char* label, const std::vector<double>& values) {
        text += label;
        char buffer[64];
        for (const double value : values) {
            std::snprintf(buffer, sizeof(buffer), " %a", value);
            text += buffer;
        }
        text += "\n";
    };
    text += std::string(kCheckpointHeader) + "\n";
    text += "dims " + std::to_string(TadashiPolicy::kHiddenDim) + " " + std::to_string(kObservationDim) + " " +
            std::to_string(kFeatureCount) + "\n";
    append_values("projection", policy.projection());
    append_values("feature_weights", policy.feature_weights());
    append_values("feature_bias", policy.feature_bias());
    return text;
}

TadashiPolicy deserialize_checkpoint(std::string_view text) {
    std::istringstream input{std::string(text)};
    std::string word;
    std::string version;
    std::string tag;
    input >> word >> version;
    if (word != "tadashi_sanouta_checkpoint" || version != "v1")
        throw std::runtime_error("チェックポイントの形式が不正です");
    std::size_t hidden = 0;
    std::size_t observation = 0;
    std::size_t features = 0;
    input >> tag >> hidden >> observation >> features;
    if (tag != "dims" || hidden != TadashiPolicy::kHiddenDim || observation != kObservationDim ||
        features != kFeatureCount)
        throw std::runtime_error("チェックポイントの次元が一致しません");

    auto read_values = [&input](const char* label, std::vector<double>& values) {
        std::string name;
        input >> name;
        if (name != label)
            throw std::runtime_error(std::string("チェックポイントの項目が不正です: ") + label);
        for (double& value : values) {
            std::string token;
            if (!(input >> token))
                throw std::runtime_error("チェックポイントの値が不足しています");
            char* end = nullptr;
            value = std::strtod(token.c_str(), &end);
            if (end == token.c_str() || *end != '\0' || !std::isfinite(value))
                throw std::runtime_error("チェックポイントの値が不正です");
        }
    };
    TadashiPolicy policy(0);
    read_values("projection", policy.mutable_projection());
    read_values("feature_weights", policy.mutable_feature_weights());
    read_values("feature_bias", policy.mutable_feature_bias());
    return policy;
}

void save_checkpoint(const std::string& path, const TadashiPolicy& policy) {
    std::ofstream out(path, std::ios::binary);
    if (!out)
        throw std::runtime_error("チェックポイントを書けません: " + path);
    out << serialize_checkpoint(policy);
    if (!out)
        throw std::runtime_error("チェックポイントの書込みに失敗しました: " + path);
}

TadashiPolicy load_checkpoint(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in)
        throw std::runtime_error("チェックポイントを読めません: " + path);
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return deserialize_checkpoint(buffer.str());
}

} // namespace kadoka::tadashi
