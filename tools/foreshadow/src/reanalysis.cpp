#include "kadoka/foreshadow/reanalysis.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::foreshadow {

/*
{
  "責務": { "label_example": "内訳と直後の効果から学習データのラベルを決める" },
  "処理": [ "1: 比較が無ければ never_used", "2: 遅延寄与が無ければ直後の損の有無で分ける", "3: 即効性を引いて残らなければ immediately_valuable" ],
  "引数": { "breakdown": "内訳", "immediate_effect": "直後の効果", "has_observation": "比較の有無" },
  "戻り値": { "label": "ラベル" }
}
*/
ExampleLabel label_example(const ForeshadowBreakdown& breakdown, const double immediate_effect,
                           const bool has_observation) {
    if (!has_observation) {
        return ExampleLabel::never_used;
    }
    if (breakdown.delayed_contribution <= 0.0) {
        return immediate_effect < 0.0 ? ExampleLabel::delayed_bad : ExampleLabel::same_without;
    }
    return breakdown.foreshadowness > 0.0 ? ExampleLabel::positive : ExampleLabel::immediately_valuable;
}

/*
{
  "責務": { "reanalyze_game": "完了した棋譜を後解析する" },
  "処理": [
    "1: 設定と事象を検査する",
    "2: 手ごとに遅延区間内の事象を、代替手と seed 列で比較する",
    "3: 予算か取消で止める時は、比較が終わっていない手を捨てる",
    "4: 内訳・状態・ラベルを作り、グラフと連鎖の辺を作る"
  ],
  "引数": { "game": "棋譜", "port": "接続口", "config": "設定", "cancelled": "取消の確認" },
  "戻り値": { "result": "解析の結果" },
  "エラー": "不正な入力は std::invalid_argument"
}
*/
ReanalysisResult reanalyze_game(const GameRecord& game, ReanalysisPort& port, const ReanalysisConfig& config,
                                const std::function<bool()>& cancelled) {
    (void)delay_preference(1, config.scoring); // 設定の値域を先に検査する。
    if (game.game_id.empty() || config.seeds.empty() || config.max_alternatives < 1 || !(config.quiet_epsilon >= 0.0)) {
        throw std::invalid_argument("invalid game record or reanalysis config");
    }

    ReanalysisResult result;
    result.game_id = game.game_id;
    result.game_length = game.moves.size();
    const std::vector<FutureEvent> events = port.detect_events(game);
    for (const FutureEvent& event : events) {
        if (event.ply >= game.moves.size()) {
            throw std::invalid_argument("future event is outside the game");
        }
    }

    std::vector<MoveCreditTrace> traces;
    for (std::size_t ply = 0; ply < game.moves.size(); ++ply) {
        if (cancelled && cancelled()) {
            result.stop_reason = StopReason::cancelled;
            break;
        }
        const double sign = ply % 2 == 0 ? 1.0 : -1.0; // 先手視点の値を着手側の視点へ直す。
        MoveCreditTrace trace;
        trace.move_id = game.moves[ply];
        trace.ply = ply;
        trace.immediate_effect = sign * port.immediate_effect(game, ply);

        std::vector<std::string> alternatives;
        bool loaded = false;
        bool exhausted = false;
        for (const FutureEvent& event : events) {
            if (event.ply <= ply || delay_preference(event.ply - ply, config.scoring) <= 0.0) {
                continue;
            }
            if (!loaded) {
                alternatives = port.alternative_moves(game, ply);
                if (alternatives.size() > config.max_alternatives) {
                    alternatives.resize(config.max_alternatives);
                }
                loaded = true;
            }
            // 代替手ごとに平均し、着手側にとって最も良い代替手（因果が最小）を採用する。
            std::optional<CounterfactualObservation> strictest;
            for (const std::string& alternative : alternatives) {
                double actual = 0.0;
                double counterfactual = 0.0;
                std::size_t samples = 0;
                for (const std::uint64_t seed : config.seeds) {
                    if (result.replays >= config.max_replays) {
                        exhausted = true;
                        break;
                    }
                    ++result.replays;
                    const auto sample = port.replay(game, ply, alternative, event, seed);
                    if (sample.has_value()) {
                        actual += sign * sample->actual_value;
                        counterfactual += sign * sample->counterfactual_value;
                        ++samples;
                    }
                }
                if (exhausted) {
                    break;
                }
                if (samples < config.scoring.min_samples) {
                    continue;
                }
                const double count = static_cast<double>(samples);
                const CounterfactualObservation observation{event, actual / count, counterfactual / count, samples};
                if (!strictest.has_value() || observation.actual_value - observation.counterfactual_value <
                                                  strictest->actual_value - strictest->counterfactual_value) {
                    strictest = observation;
                }
            }
            if (exhausted) {
                break;
            }
            if (strictest.has_value()) {
                trace.observations.push_back(*strictest);
            }
        }
        if (exhausted) {
            result.stop_reason = StopReason::budget_exhausted;
            break;
        }

        MoveAnalysis analysis;
        analysis.breakdown = score_move(trace, 0.0, config.scoring, 0.0);
        analysis.deadline_ply = ply + config.scoring.max_delay;
        if (analysis.breakdown.first_effective_ply.has_value()) {
            analysis.status = PayoffStatus::realized;
        } else if (analysis.deadline_ply < game.moves.size()) {
            analysis.status = PayoffStatus::unrealized;
        }
        analysis.label = label_example(analysis.breakdown, trace.immediate_effect, !trace.observations.empty());
        analysis.quiet = std::fabs(trace.immediate_effect) <= config.quiet_epsilon;
        analysis.trace = trace;
        traces.push_back(std::move(trace));
        result.moves.push_back(std::move(analysis));
    }

    result.graph = build_foreshadow_graph(traces, config.scoring);
    // 連鎖は同じ側の手を含む全ての組を調べ、手数の小さい方から大きい方へ向ける。
    for (std::size_t from = 0; from < result.moves.size(); ++from) {
        for (std::size_t to = from + 1; to < result.moves.size(); ++to) {
            if (to - from > config.scoring.max_delay) {
                break;
            }
            const double dependency = port.move_dependency(game, from, to);
            if (!(dependency >= 0.0 && dependency <= 1.0)) {
                throw std::invalid_argument("move_dependency must be in [0, 1]");
            }
            if (dependency > 0.0) {
                result.graph.chain_edges.push_back(ForeshadowChainEdge{from, to, dependency});
            }
        }
    }
    return result;
}

/*
{
  "責務": { "make_training_examples": "再解析の結果を学習データへ変換する" },
  "処理": [ "1: 手ごとに直前の特徴を取る", "2: positive の手だけ正の寄与の遅延を正例にする", "3: 観測の上限を残りの手数にする" ],
  "引数": { "result": "再解析の結果", "features_at": "特徴の接続口", "config": "遅延区間" },
  "戻り値": { "examples": "学習データ" },
  "エラー": "features_at が空なら std::invalid_argument"
}
*/
std::vector<TrainingExample> make_training_examples(const ReanalysisResult& result,
                                                    const std::function<std::vector<double>(std::size_t)>& features_at,
                                                    const ForeshadowConfig& config) {
    if (!features_at) {
        throw std::invalid_argument("features_at must be set");
    }
    std::vector<TrainingExample> examples;
    for (const MoveAnalysis& move : result.moves) {
        TrainingExample example;
        example.features = features_at(move.trace.ply);
        example.observed_horizon = result.game_length - 1 - move.trace.ply;
        if (move.label == ExampleLabel::positive) {
            for (const CounterfactualObservation& observation : move.trace.observations) {
                const std::size_t delay = observation.event.ply - move.trace.ply;
                if (observation.actual_value > observation.counterfactual_value && observation.event.importance > 0.0 &&
                    delay_preference(delay, config) > 0.0) {
                    example.positive_delays.push_back(delay);
                }
            }
        }
        examples.push_back(std::move(example));
    }
    return examples;
}

namespace {

/*
{
  "責務": { "logistic": "重みと特徴の内積をロジスティック関数へ通す" },
  "引数": { "weights": "重み（末尾は切片）", "features": "特徴" },
  "戻り値": { "probability": "0から1の確率" }
}
*/
double logistic(const std::vector<double>& weights, std::span<const double> features) {
    double z = weights.back();
    for (std::size_t i = 0; i < features.size(); ++i) {
        z += weights[i] * features[i];
    }
    return 1.0 / (1.0 + std::exp(-z));
}

/*
{
  "責務": { "require_features": "特徴の次元と有限性を検査する" },
  "引数": { "features": "特徴", "count": "期待する次元" },
  "エラー": "違えば std::invalid_argument"
}
*/
void require_features(std::span<const double> features, const std::size_t count) {
    if (features.size() != count ||
        !std::all_of(features.begin(), features.end(), [](const double v) { return std::isfinite(v); })) {
        throw std::invalid_argument("features must be finite and have the predictor dimension");
    }
}

} // namespace

/*
{
  "責務": { "ForeshadowPredictor": "重みを 0 で作る" },
  "引数": { "feature_count": "次元", "scoring": "遅延区間", "config": "学習の設定" },
  "処理": [ "1: 値域を検査する", "2: 区間数は遅延区間の幅を超えないように切り詰める" ],
  "エラー": "値が不正なら std::invalid_argument"
}
*/
ForeshadowPredictor::ForeshadowPredictor(const std::size_t feature_count, const ForeshadowConfig& scoring,
                                         const PredictorConfig& config)
    : scoring_(scoring), config_(config), feature_count_(feature_count) {
    (void)delay_preference(1, scoring_);
    if (feature_count_ < 1 || config_.buckets < 1 || config_.epochs < 1 ||
        !(config_.learning_rate > 0.0 && std::isfinite(config_.learning_rate))) {
        throw std::invalid_argument("invalid predictor config");
    }
    config_.buckets = std::min(config_.buckets, scoring_.max_delay - scoring_.min_delay + 1);
    weights_.assign(config_.buckets, std::vector<double>(feature_count_ + 1, 0.0));
}

/*
{
  "責務": { "bucket_range": "区間の下端と上端を返す" },
  "処理": [ "1: 遅延区間の幅を区間数で整数分割する" ],
  "引数": { "bucket": "区間の番号" },
  "戻り値": { "range": "下端と上端" }
}
*/
std::pair<std::size_t, std::size_t> ForeshadowPredictor::bucket_range(const std::size_t bucket) const {
    const std::size_t width = scoring_.max_delay - scoring_.min_delay + 1;
    return {scoring_.min_delay + width * bucket / config_.buckets,
            scoring_.min_delay + width * (bucket + 1) / config_.buckets - 1};
}

/*
{
  "責務": { "label_of": "区間の正解を返す" },
  "処理": [ "1: 区間内の正の遅延があれば 1", "2: 区間の上端まで観測できていれば 0", "3: それ以外は打ち切り" ],
  "引数": { "example": "学習データ", "bucket": "区間の番号" },
  "戻り値": { "label": "1、0、未設定" }
}
*/
std::optional<double> ForeshadowPredictor::label_of(const TrainingExample& example, const std::size_t bucket) const {
    const auto [low, high] = bucket_range(bucket);
    for (const std::size_t delay : example.positive_delays) {
        if (delay >= low && delay <= high) {
            return 1.0;
        }
    }
    if (example.observed_horizon >= high) {
        return 0.0;
    }
    return std::nullopt;
}

/*
{
  "責務": { "train": "区間ごとに勾配降下する" },
  "処理": [ "1: 特徴を検査する", "2: epochs 回、順に更新する" ],
  "引数": { "examples": "学習データ" },
  "副作用": "重みを更新する",
  "エラー": "不正な特徴は std::invalid_argument"
}
*/
void ForeshadowPredictor::train(std::span<const TrainingExample> examples) {
    for (const TrainingExample& example : examples) {
        require_features(example.features, feature_count_);
    }
    for (std::size_t epoch = 0; epoch < config_.epochs; ++epoch) {
        for (const TrainingExample& example : examples) {
            for (std::size_t bucket = 0; bucket < config_.buckets; ++bucket) {
                const auto label = label_of(example, bucket);
                if (!label.has_value()) {
                    continue;
                }
                auto& weights = weights_[bucket];
                const double step = config_.learning_rate * (*label - logistic(weights, example.features));
                for (std::size_t i = 0; i < feature_count_; ++i) {
                    weights[i] += step * example.features[i];
                }
                weights.back() += step;
            }
        }
    }
}

/*
{
  "責務": { "predict": "区間ごとの回収確率を返す" },
  "処理": [ "1: 特徴を検査する", "2: 区間ごとの確率を求める" ],
  "引数": { "features": "特徴" },
  "戻り値": { "probabilities": "確率の一覧" },
  "エラー": "不正な特徴は std::invalid_argument"
}
*/
std::vector<double> ForeshadowPredictor::predict(std::span<const double> features) const {
    require_features(features, feature_count_);
    std::vector<double> probabilities;
    for (const auto& weights : weights_) {
        probabilities.push_back(logistic(weights, features));
    }
    return probabilities;
}

/*
{
  "責務": { "priority": "確率と区間上端の遅延の係数の積和を返す" },
  "処理": [ "1: 確率を求める", "2: 区間の上端の係数を掛けて足す" ],
  "引数": { "features": "特徴" },
  "戻り値": { "priority": "並べ替えの優先度" }
}
*/
double ForeshadowPredictor::priority(std::span<const double> features) const {
    const std::vector<double> probabilities = predict(features);
    double total = 0.0;
    for (std::size_t bucket = 0; bucket < probabilities.size(); ++bucket) {
        total += probabilities[bucket] * delay_preference(bucket_range(bucket).second, scoring_);
    }
    return total;
}

/*
{
  "責務": { "brier_by_bucket": "区間ごとの Brier score を返す" },
  "処理": [ "1: 打ち切りを除いて二乗誤差を平均する" ],
  "引数": { "examples": "評価用データ" },
  "戻り値": { "scores": "区間ごとの値" }
}
*/
std::vector<std::optional<double>>
ForeshadowPredictor::brier_by_bucket(std::span<const TrainingExample> examples) const {
    std::vector<double> totals(config_.buckets, 0.0);
    std::vector<std::size_t> counts(config_.buckets, 0);
    for (const TrainingExample& example : examples) {
        const std::vector<double> probabilities = predict(example.features);
        for (std::size_t bucket = 0; bucket < config_.buckets; ++bucket) {
            if (const auto label = label_of(example, bucket)) {
                totals[bucket] += (probabilities[bucket] - *label) * (probabilities[bucket] - *label);
                ++counts[bucket];
            }
        }
    }
    std::vector<std::optional<double>> scores(config_.buckets);
    for (std::size_t bucket = 0; bucket < config_.buckets; ++bucket) {
        if (counts[bucket] > 0) {
            scores[bucket] = totals[bucket] / static_cast<double>(counts[bucket]);
        }
    }
    return scores;
}

} // namespace kadoka::foreshadow
