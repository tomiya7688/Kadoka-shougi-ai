#include "kadoka/amber_forest/training.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::amber_forest {
namespace {

constexpr double kTeacherScale = 600.0; // 暫定値（#559）
constexpr int kMateMargin = 1000;       // 詰み点からこの手数以内を詰みとみなす

/*
{
  "責務": { "same_move": "2 つの指し手が同じかを返す" },
  "引数": { "a": "手", "b": "手" },
  "戻り値": { "same": "移動元・移動先・打つ駒・成りが一致" }
}
*/
bool same_move(const shogi::Move& a, const shogi::Move& b) {
    return a.from == b.from && a.to == b.to && a.drop_piece == b.drop_piece && a.promote == b.promote;
}

/*
{
  "責務": { "losses": "検証データの WDL 負対数尤度と順位の平均二乗誤差を返す" },
  "引数": { "model": "モデル", "samples": "heldout が空でない学習データ" },
  "戻り値": { "losses": "負対数尤度、二乗誤差の順" }
}
*/
std::pair<double, double> losses(const AmberForestModel& model, const AmberForestSamples& samples) {
    std::vector<WdlOutput> predictions;
    for (const auto& x : samples.wdl_heldout_x) {
        predictions.push_back(model.predict_wdl(x));
    }
    double squared = 0.0;
    for (std::size_t i = 0; i < samples.rank_heldout_x.size(); ++i) {
        const double error = model.predict_rank(samples.rank_heldout_x[i]) - samples.rank_heldout_target.at(i);
        squared += error * error;
    }
    return {wdl_log_loss(predictions, samples.wdl_heldout_outcome, 1.0),
            squared / static_cast<double>(samples.rank_heldout_x.size())};
}

} // namespace

double teacher_target(int score) {
    if (score >= alpha_beta::kMateScore - kMateMargin) {
        return 1.0;
    }
    if (score <= -alpha_beta::kMateScore + kMateMargin) {
        return 0.0;
    }
    return 1.0 / (1.0 + std::exp(-static_cast<double>(score) / kTeacherScale));
}

ChildScorer alpha_beta_scorer(int depth, std::int64_t node_limit) {
    return [depth, node_limit](const shogi::Position& position) {
        const alpha_beta::MaterialEvaluator evaluator;
        alpha_beta::SearchOptions options;
        options.max_depth = depth;
        options.node_limit = node_limit;
        return alpha_beta::AlphaBetaSearch(evaluator).search(position, options).score;
    };
}

bool is_heldout(const GameRecord& game, const RecipeOptions& options) {
    if (options.heldout_modulus < 2) {
        throw std::invalid_argument("heldout_modulus は 2 以上である必要があります");
    }
    std::uint64_t hash = 14695981039346656037ULL;
    for (const char c : game.id) {
        hash = (hash ^ static_cast<unsigned char>(c)) * 1099511628211ULL;
    }
    return game.source == GameSource::League && hash % options.heldout_modulus == 0;
}

AmberForestSamples build_samples(const std::vector<GameRecord>& games, const ChildScorer& scorer,
                                 const RecipeOptions& options) {
    const auto primary = static_cast<std::size_t>(std::count_if(
        games.begin(), games.end(), [](const GameRecord& g) { return g.source != GameSource::External; }));
    if (!scorer || primary == 0 || !(options.external_ratio >= 0.0) || !std::isfinite(options.external_ratio)) {
        throw std::invalid_argument("学習データの作り方が不正です（外部棋譜だけでは学習しません）");
    }
    const double external_limit = std::floor(options.external_ratio * static_cast<double>(primary));
    double external_used = 0.0;
    AmberForestSamples samples;
    for (const GameRecord& game : games) {
        if (game.source == GameSource::External && ++external_used > external_limit) {
            continue;
        }
        const bool heldout = is_heldout(game, options);
        auto& wdl_x = heldout ? samples.wdl_heldout_x : samples.wdl_x;
        auto& outcomes = heldout ? samples.wdl_heldout_outcome : samples.wdl_outcome;
        auto& rank_x = heldout ? samples.rank_heldout_x : samples.rank_x;
        auto& targets = heldout ? samples.rank_heldout_target : samples.rank_target;
        for (const shogi::Position& position : game.positions) {
            const shogi::Color side = position.side_to_move();
            wdl_x.push_back(to_real(position_features(position, side)));
            outcomes.push_back(!game.winner ? 1 : *game.winner == side ? 0 : 2);
            for (const auto& move : shogi::generate_legal_moves(position)) {
                const shogi::Position child = position.after_move(move);
                const int score = shogi::generate_legal_moves(child).empty() ? alpha_beta::kMateScore : -scorer(child);
                rank_x.push_back(to_real(move_features(position, move)));
                targets.push_back(teacher_target(score));
            }
        }
    }
    return samples;
}

bool should_adopt(const AmberForestModel& current, const AmberForestModel& candidate,
                  const AmberForestSamples& samples) {
    if (samples.wdl_heldout_x.empty() || samples.rank_heldout_x.empty()) {
        return false;
    }
    const auto before = losses(current, samples);
    const auto after = losses(candidate, samples);
    return after.first < before.first && after.second <= before.second;
}

MatchRecord play_game(shogi::Engine& black, shogi::Engine& white, const shogi::Position& start,
                      const shogi::SearchLimits& limits, std::size_t max_plies, const std::string& id) {
    MatchRecord record;
    record.game.id = id;
    std::vector<shogi::Position> history{start};
    for (std::size_t ply = 0; ply < max_plies; ++ply) {
        const shogi::Position position = history.back();
        const shogi::Color side = position.side_to_move();
        const auto legal = shogi::generate_legal_moves(position);
        if (legal.empty()) {
            record.game.winner = shogi::opposite(side);
            return record;
        }
        const std::size_t index = side == shogi::Color::Black ? 0 : 1;
        shogi::Engine& engine = index == 0 ? black : white;
        const auto begin = std::chrono::steady_clock::now();
        const auto result = engine.search(shogi::SearchRequest{position, limits, {history}});
        record.time[index] +=
            std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - begin);
        record.nodes[index] += result.nodes;
        const bool allowed = result.action == shogi::EngineAction::Move &&
                             std::any_of(legal.begin(), legal.end(),
                                         [&result](const shogi::Move& m) { return same_move(m, result.best_move); });
        if (!allowed) {
            record.game.winner = shogi::opposite(side);
            return record;
        }
        record.game.positions.push_back(position);
        history.push_back(position.after_move(result.best_move));
        const auto status = shogi::adjudicate_repetition(history).status;
        if (status != shogi::RepetitionStatus::None) {
            if (status == shogi::RepetitionStatus::BlackLosesPerpetualCheck) {
                record.game.winner = shogi::Color::White;
            } else if (status == shogi::RepetitionStatus::WhiteLosesPerpetualCheck) {
                record.game.winner = shogi::Color::Black;
            }
            return record;
        }
    }
    // 上限の手で詰ませた場合は勝ちにする。
    const shogi::Position& last = history.back();
    if (shogi::generate_legal_moves(last).empty()) {
        record.game.winner = shogi::opposite(last.side_to_move());
    }
    return record;
}

Comparison compare_engines(shogi::Engine& first, shogi::Engine& second, std::span<const shogi::Position> openings,
                           const shogi::SearchLimits& limits, std::size_t max_plies) {
    Comparison total;
    for (std::size_t i = 0; i < openings.size(); ++i) {
        for (std::size_t swapped = 0; swapped < 2; ++swapped) {
            const MatchRecord record =
                play_game(swapped ? second : first, swapped ? first : second, openings[i], limits, max_plies,
                          "compare-" + std::to_string(i) + "-" + std::to_string(swapped));
            const shogi::Color first_color = swapped ? shogi::Color::White : shogi::Color::Black;
            if (!record.game.winner) {
                ++total.draws;
            } else if (*record.game.winner == first_color) {
                ++total.wins;
            } else {
                ++total.losses;
            }
            for (std::size_t side = 0; side < 2; ++side) {
                total.nodes[side] += record.nodes[side ^ swapped];
                total.time[side] += record.time[side ^ swapped];
            }
        }
    }
    return total;
}

} // namespace kadoka::amber_forest
