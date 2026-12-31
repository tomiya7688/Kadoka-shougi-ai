#include "kadoka/tatsumaki/learning.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <map>
#include <span>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace kadoka::shogi::tatsumaki {

namespace {

// {
//   責務: [is_negative: 状態が領域の外（OUTSIDE・BROKEN）かを判定する（親和度の学習の負例）],
//   引数: [state: Territory State],
//   戻り値: [negative: 負例なら true]
// }
bool is_negative(TerritoryState state) {
    return state == TerritoryState::Outside || state == TerritoryState::Broken;
}

// {
//   責務: [check_options: 親和度の学習の条件が範囲内かを確かめる],
//   引数: [options: 確かめる条件],
//   エラー: [std::invalid_argument: 差・出現率が 0〜1 の外、または anchor の上限が 0]
// }
void check_options(const AffinityFitOptions& options) {
    if (!(options.min_gap >= 0.0 && options.min_gap <= 1.0) ||
        !(options.min_positive_rate >= 0.0 && options.min_positive_rate <= 1.0)) {
        throw std::invalid_argument("affinity fit rates must be within [0, 1]");
    }
    if (options.max_anchors == 0) {
        throw std::invalid_argument("affinity fit max_anchors must be positive");
    }
}

} // namespace

std::vector<TrainingSample> label_game(const GameRecord& game, Color side, const AffinityModel& model,
                                       const TerritoryThresholds& thresholds) {
    if (game.history.empty()) {
        throw std::invalid_argument("game history must not be empty");
    }
    std::vector<TrainingSample> samples;
    samples.reserve(game.history.size());
    for (std::size_t index = 0; index < game.history.size(); ++index) {
        const std::span<const Position> prefix(game.history.data(), index + 1);
        const TerritoryTrace trace = classify_territory(prefix, side, model, thresholds);
        TrainingSample sample;
        sample.position = game.history[index];
        sample.side = side;
        sample.ply = index;
        sample.state = trace.state;
        sample.bucket = bucket_of(trace.state);
        sample.provenance = make_provenance(trace, game.branch_id, game.opponent_family);
        samples.push_back(std::move(sample));
    }
    return samples;
}

std::vector<TrainingSample> build_dataset(const std::vector<GameRecord>& games, Color side, const AffinityModel& model,
                                          const TerritoryThresholds& thresholds) {
    std::vector<TrainingSample> samples;
    for (const GameRecord& game : games) {
        std::vector<TrainingSample> labeled = label_game(game, side, model, thresholds);
        samples.insert(samples.end(), std::make_move_iterator(labeled.begin()), std::make_move_iterator(labeled.end()));
    }
    return samples;
}

std::array<std::size_t, 7> count_by_bucket(const std::vector<TrainingSample>& samples) {
    std::array<std::size_t, 7> counts{};
    for (const TrainingSample& sample : samples) {
        ++counts[static_cast<std::size_t>(sample.bucket)];
    }
    return counts;
}

MixtureSelection select_mixture(const std::vector<TrainingSample>& samples, const std::vector<MixtureShare>& shares,
                                std::size_t total) {
    // 同じ bucket の混合比が2つあると、件数の割り振りが曖昧になるため拒否する
    for (std::size_t i = 0; i < shares.size(); ++i) {
        for (std::size_t j = i + 1; j < shares.size(); ++j) {
            if (shares[i].bucket == shares[j].bucket) {
                throw std::invalid_argument("mixture buckets must be unique");
            }
        }
    }
    const std::vector<std::size_t> counts = allocate_mixture(shares, total);
    MixtureSelection selection;
    selection.requested = counts;
    selection.shortfall.assign(shares.size(), 0);
    for (std::size_t i = 0; i < shares.size(); ++i) {
        std::size_t taken = 0;
        for (const TrainingSample& sample : samples) {
            if (taken == counts[i]) {
                break;
            }
            if (sample.bucket == shares[i].bucket) {
                selection.samples.push_back(sample);
                ++taken;
            }
        }
        selection.shortfall[i] = counts[i] - taken;
    }
    return selection;
}

AffinityModel fit_affinity_model(const std::vector<TrainingSample>& samples, Color side,
                                 const AffinityFitOptions& options) {
    check_options(options);

    // 駒種（歩=1〜飛=7。成駒と玉は含めない）・筋・段 の順に並ぶ鍵
    using Key = std::tuple<int, int, int>;
    std::map<Key, std::pair<std::size_t, std::size_t>> counts; // 鍵 → (正例の件数, 負例の件数)
    std::size_t positives = 0;
    std::size_t negatives = 0;
    for (const TrainingSample& sample : samples) {
        const bool positive = sample.state == TerritoryState::Core;
        const bool negative = is_negative(sample.state);
        if (!positive && !negative) {
            continue;
        }
        positive ? ++positives : ++negatives;
        for (std::uint8_t file = 1; file <= 9; ++file) {
            for (std::uint8_t rank = 1; rank <= 9; ++rank) {
                const Piece piece = sample.position.at(Square{file, rank});
                const int type = static_cast<int>(piece.type);
                if (piece.color != side || type < static_cast<int>(PieceType::Pawn) ||
                    type > static_cast<int>(PieceType::Rook)) {
                    continue;
                }
                auto& entry = counts[Key{type, file, rank}];
                positive ? ++entry.first : ++entry.second;
            }
        }
    }
    if (positives == 0 || negatives == 0) {
        throw std::invalid_argument("affinity fit needs both CORE and OUTSIDE/BROKEN samples");
    }

    struct Scored {
        Key key;
        double gap;
    };
    std::vector<Scored> scored;
    for (const auto& [key, entry] : counts) {
        const double positive_rate = static_cast<double>(entry.first) / static_cast<double>(positives);
        const double negative_rate = static_cast<double>(entry.second) / static_cast<double>(negatives);
        const double gap = positive_rate - negative_rate;
        if (positive_rate >= options.min_positive_rate && gap >= options.min_gap) {
            scored.push_back(Scored{key, gap});
        }
    }
    if (scored.empty()) {
        throw std::invalid_argument("no anchor satisfies the affinity fit conditions");
    }
    // 差の大きい順。同じ差なら map の順（駒種・筋・段の昇順）を保つ
    std::stable_sort(scored.begin(), scored.end(), [](const Scored& a, const Scored& b) { return a.gap > b.gap; });

    AffinityModel model;
    for (const Scored& item : scored) {
        if (model.anchors.size() == options.max_anchors) {
            break;
        }
        const auto& [type, file, rank] = item.key;
        model.anchors.push_back(Anchor{side, static_cast<PieceType>(type),
                                       Square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)}, 1});
    }
    return model;
}

AffinityCalibration calibrate_affinity(const std::vector<TrainingSample>& samples, Color side,
                                       const AffinityModel& model) {
    AffinityCalibration calibration;
    double positive_sum = 0.0;
    double negative_sum = 0.0;
    for (const TrainingSample& sample : samples) {
        const bool positive = sample.state == TerritoryState::Core;
        if (!positive && !is_negative(sample.state)) {
            continue;
        }
        const double affinity = kamaitachi_affinity(sample.position, side, model);
        if (positive) {
            positive_sum += affinity;
            ++calibration.positives;
        } else {
            negative_sum += affinity;
            ++calibration.negatives;
        }
    }
    if (calibration.positives > 0) {
        calibration.positive_mean = positive_sum / static_cast<double>(calibration.positives);
    }
    if (calibration.negatives > 0) {
        calibration.negative_mean = negative_sum / static_cast<double>(calibration.negatives);
    }
    return calibration;
}

// {
//   責務: [fit_branch_policy: 逸脱の後の指し手を勝敗つきで方策へ足す],
//   引数: [games: 対局の列] [side: 学習する側] [model: anchor] [thresholds: 区切り] [policy: 足し先],
//   戻り値: [added: 足した指し手の数]
// }
std::size_t fit_branch_policy(const std::vector<DecidedGame>& games, Color side, const AffinityModel& model,
                              const TerritoryThresholds& thresholds, BranchPolicy& policy) {
    std::size_t added = 0;
    for (const DecidedGame& game : games) {
        if (!game.winner) {
            continue;
        }
        const std::vector<TrainingSample> samples = label_game(game.record, side, model, thresholds);
        for (std::size_t index = 0; index + 1 < samples.size(); ++index) {
            const Position& before = samples[index].position;
            if (samples[index].provenance.deviation_ply < 0 || before.side_to_move() != side) {
                continue;
            }
            // 履歴は局面列のため、次の局面になる合法手を探して指し手を復元する
            const std::string next = position_key(samples[index + 1].position);
            bool found = false;
            for (const Move& move : generate_legal_moves(before)) {
                if (position_key(before.after_move(move)) == next) {
                    policy.add(position_key(before), move_to_usi(move), *game.winner == side);
                    ++added;
                    found = true;
                    break;
                }
            }
            if (!found) {
                throw std::invalid_argument("game history is not connected by a legal move");
            }
        }
    }
    return added;
}

} // namespace kadoka::shogi::tatsumaki
