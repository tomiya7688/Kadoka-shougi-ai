#include "kadoka/knn/knn.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::shogi::knn {

namespace {

// 同一局面が 4 回出現するには少なくとも 13 局面の履歴が要る（Core の千日手判定の前提）
constexpr std::size_t kRepetitionMinHistory = 13;

// 盤上の駒種別の数（玉・成駒を含む 14 種）と持ち駒の種別の数（歩〜飛の 7 種）
constexpr std::size_t kBoardTypeCount = 14;
constexpr std::size_t kHandTypeCount = 7;

/*
{
  "責務": { "TrainingRng": "seed から決まる乱数列で、一様な添字を返す（学習局の着手選択に使う）" },
  "処理": [
    "std::mt19937_64 の生成値を使う",
    "剰余の偏りを避けるため、割り切れない端の値は棄却して引き直す"
  ],
  "フィールド": { "engine_": "std::mt19937_64 の状態。同じ seed なら同じ列を返す" },
  "補足": ["std::uniform_int_distribution は処理系依存のため使わず、決定性を保つ（#480）"]
}
*/
class TrainingRng {
  public:
    /*
    {
      "責務": { "TrainingRng": "seed を受けて乱数列を初期化する" },
      "引数": { "seed": "乱数の種" },
      "副作用": { "engine_": "seed で初期化される" }
    }
    */
    explicit TrainingRng(std::uint64_t seed) : engine_(seed) {}

    /*
    {
      "責務": { "next_index": "[0, count) の一様な添字を返す" },
      "処理": ["2^64 を count で割った余りを棄却しきい値にし、それ未満の値は引き直す"],
      "引数": { "count": "添字の個数。1 以上であること" },
      "戻り値": { "index": "0 以上 count 未満の添字" },
      "副作用": { "engine_": "乱数列を進める" }
    }
    */
    [[nodiscard]] std::size_t next_index(std::size_t count) {
        const std::uint64_t range = static_cast<std::uint64_t>(count);
        const std::uint64_t threshold = (0ULL - range) % range;
        while (true) {
            const std::uint64_t value = engine_();
            if (value >= threshold) {
                return static_cast<std::size_t>(value % range);
            }
        }
    }

  private:
    std::mt19937_64 engine_;
};

/*
{
  "責務": { "validate_config": "個体の設定が探索と学習の前提を満たすかを確かめる" },
  "処理": [
    "k は 1 以上、epsilon と max_distance は正の有限値、score_scale_cp は 1 以上であることを確かめる",
    "満たさなければ例外を投げる"
  ],
  "引数": { "config": "確かめる設定" },
  "エラー": { "std::invalid_argument": "前提を満たさない設定" }
}
*/
void validate_config(const KnnConfig& config) {
    if (config.k == 0) {
        throw std::invalid_argument("knn k must be at least 1");
    }
    if (!(config.epsilon > 0.0) || !std::isfinite(config.epsilon)) {
        throw std::invalid_argument("knn epsilon must be a positive finite value");
    }
    if (!(config.max_distance > 0.0)) {
        throw std::invalid_argument("knn max_distance must be positive");
    }
    if (config.score_scale_cp < 1) {
        throw std::invalid_argument("knn score_scale_cp must be at least 1");
    }
}

/*
{
  "責務": { "elapsed_over": "開始から時間上限を超えたかを判定する" },
  "引数": {
    "start": "探索を始めた時刻",
    "limit": "時間上限。空なら上限なし"
  },
  "戻り値": { "over": "上限があり、経過が上限以上なら true" }
}
*/
bool elapsed_over(std::chrono::steady_clock::time_point start, const std::optional<std::chrono::milliseconds>& limit) {
    if (!limit) {
        return false;
    }
    return std::chrono::steady_clock::now() - start >= *limit;
}

/*
{
  "責務": { "color_index": "手番の色を配列の添字（先手 0、後手 1）に写す" },
  "引数": { "color": "色" },
  "戻り値": { "index": "0 または 1" }
}
*/
std::size_t color_index(Color color) {
    return color == Color::Black ? 0 : 1;
}

/*
{
  "責務": { "finished_result_for_black": "学習局の履歴が終局または千日手で決まっていれば、先手から見た報酬 [-1,1] を返す" },
  "処理": [
    "Core の終端判定があれば terminal_root_reward を先手視点で使う",
    "千日手判定があれば repetition_root_reward を先手視点で使う（引分の千日手は 0 として決着扱い）",
    "どちらも無ければ空を返す（まだ決まっていない）"
  ],
  "引数": {
    "history": "局面履歴。末尾が現在の局面"
  },
  "戻り値": { "reward": "決まっていれば先手視点の報酬 [-1,1]。決まっていなければ空" }
}
*/
std::optional<double> finished_result_for_black(const std::vector<Position>& history) {
    const TerminalPositionResult terminal = adjudicate_terminal_position(history.back());
    if (terminal.status != TerminalPositionStatus::Ongoing) {
        return terminal_root_reward(terminal, Color::Black);
    }
    if (history.size() >= kRepetitionMinHistory) {
        const RepetitionResult repetition = adjudicate_repetition(history);
        if (repetition.status != RepetitionStatus::None) {
            return repetition_root_reward(repetition.status, Color::Black);
        }
    }
    return std::nullopt;
}

} // namespace

/*
{
  "責務": { "terminal_root_reward": "Core の終端判定を、根の手番から見た報酬 [-1,1] に変換する" },
  "処理": [
    "勝者があれば、勝者が根の手番なら +1、そうでなければ -1",
    "敗者があれば、敗者が根の手番なら -1、そうでなければ +1",
    "どちらも無ければ 0"
  ],
  "引数": {
    "terminal": "Core の終端判定結果",
    "root": "根局面の手番"
  },
  "戻り値": { "reward": "根の手番から見た報酬。[-1,1]" }
}
*/
double terminal_root_reward(const TerminalPositionResult& terminal, Color root) {
    if (terminal.winner) {
        return *terminal.winner == root ? 1.0 : -1.0;
    }
    if (terminal.loser) {
        return *terminal.loser == root ? -1.0 : 1.0;
    }
    return 0.0;
}

/*
{
  "責務": { "repetition_root_reward": "Core の千日手判定を、根の手番から見た報酬 [-1,1] に変換する" },
  "処理": [
    "通常の千日手（Draw）は引分として 0",
    "先手の連続王手の反則なら、先手が根ならば -1、後手が根ならば +1",
    "後手の連続王手の反則なら、後手が根ならば -1、先手が根ならば +1",
    "None は 0 を返す"
  ],
  "引数": {
    "status": "Core の千日手判定の結果",
    "root": "根局面の手番"
  },
  "戻り値": { "reward": "根の手番から見た報酬。None の場合は 0" }
}
*/
double repetition_root_reward(RepetitionStatus status, Color root) {
    switch (status) {
    case RepetitionStatus::None:
    case RepetitionStatus::Draw:
        return 0.0;
    case RepetitionStatus::BlackLosesPerpetualCheck:
        return root == Color::Black ? -1.0 : 1.0;
    case RepetitionStatus::WhiteLosesPerpetualCheck:
        return root == Color::White ? -1.0 : 1.0;
    }
    return 0.0;
}

/*
{
  "責務": { "static_root_value": "固定の駒価値評価（MaterialEvaluator）を根視点の [-1,1] へ写す（未知局面の fallback）" },
  "処理": [
    "手番側視点の評価値を、根視点へ符号を合わせる",
    "scale_cp で割り、[-1,1] の範囲に丸める"
  ],
  "引数": {
    "position": "評価する局面",
    "root": "根局面の手番",
    "scale_cp": "換算の除数（正の値であること）"
  },
  "戻り値": { "value": "根視点の固定評価値。[-1,1]" },
  "副作用": { "なし": "局面は変更しない" },
  "エラー": { "std::invalid_argument": "scale_cp が 1 未満" }
}
*/
double static_root_value(const Position& position, Color root, std::int32_t scale_cp) {
    if (scale_cp < 1) {
        throw std::invalid_argument("knn score_scale_cp must be at least 1");
    }
    const kadoka::alpha_beta::MaterialEvaluator evaluator;
    const double mover_view = static_cast<double>(evaluator.evaluate(position));
    const double root_view = position.side_to_move() == root ? mover_view : -mover_view;
    return std::clamp(root_view / static_cast<double>(scale_cp), -1.0, 1.0);
}

/*
{
  "責務": { "knn_feature": "局面を固定の特徴ベクトル（生の枚数、標準化前）に写す" },
  "処理": [
    "盤上の駒を色と種別（玉を含む 14 種）で数える",
    "持ち駒を色と種別（歩〜飛の 7 種）で数える",
    "手番が先手なら 1、後手なら 0 を末尾に置く"
  ],
  "引数": { "position": "特徴を作る局面" },
  "戻り値": { "feature": "kKnnFeatureDim 次元の生の特徴" },
  "副作用": { "なし": "局面は変更しない" }
}
*/
std::vector<double> knn_feature(const Position& position) {
    std::vector<double> feature(kKnnFeatureDim, 0.0);
    // 盤上: 色 × 種別（0..27）
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const Piece& piece = position.at(Square{file, rank});
            if (piece.empty()) {
                continue;
            }
            const std::size_t type = static_cast<std::size_t>(piece.type) - 1;
            feature[color_index(piece.color) * kBoardTypeCount + type] += 1.0;
        }
    }
    // 持ち駒: 色 × 種別（28..41）。種別は歩(1)〜飛(7)
    const std::size_t hand_base = 2 * kBoardTypeCount;
    for (const Color color : {Color::Black, Color::White}) {
        for (std::size_t type = 1; type <= kHandTypeCount; ++type) {
            const std::uint8_t count = position.hand_count(color, static_cast<PieceType>(type));
            feature[hand_base + color_index(color) * kHandTypeCount + (type - 1)] = static_cast<double>(count);
        }
    }
    // 手番（42）
    feature[kKnnFeatureDim - 1] = position.side_to_move() == Color::Black ? 1.0 : 0.0;
    return feature;
}

/*
{
  "責務": { "build_knn_index": "自己生成の一様ランダム対局から学習局面の索引を作る（外部棋譜は使わない）" },
  "処理": [
    "各学習局を平手から seed 付きの一様ランダム合法手で進める（学習局 ID は 0 から）",
    "Core の終端判定と千日手判定で結果を決め、決まらなければ max_plies で引分にする",
    "各局面の手番側から見た結果をラベルとして付ける",
    "特徴の平均と標準偏差を全学習局面から求め、標準化して索引にする"
  ],
  "引数": { "training": "学習局の設定" },
  "戻り値": { "index": "固定の学習局面索引。games が 0 なら空" },
  "副作用": { "なし": "乱数は seed から作り直す" },
  "エラー": { "std::invalid_argument": "max_plies が 0" }
}
*/
KnnIndex build_knn_index(const KnnTrainingConfig& training) {
    if (training.max_plies == 0) {
        throw std::invalid_argument("knn training max_plies must be at least 1");
    }
    std::vector<std::vector<double>> raw;
    std::vector<double> labels;
    std::vector<std::uint32_t> game_ids;
    TrainingRng rng(training.seed);

    for (std::uint32_t game = 0; game < training.games; ++game) {
        std::vector<Position> history{Position::startpos()};
        // 学習局の各局面の特徴と手番。結果は局の終わりに決まる
        std::vector<std::pair<std::vector<double>, Color>> visited;
        std::optional<double> finished;
        for (std::uint32_t ply = 0; ply < training.max_plies; ++ply) {
            const Position& current = history.back();
            finished = finished_result_for_black(history);
            if (finished) {
                break;
            }
            const std::vector<Move> moves = generate_legal_moves(current);
            if (moves.empty()) {
                // 合法手が無い局面は Core の判定と矛盾するため、安全側の引分として扱う
                finished = 0.0;
                break;
            }
            visited.emplace_back(knn_feature(current), current.side_to_move());
            Position next = current.after_move(moves[rng.next_index(moves.size())]);
            history.push_back(std::move(next));
        }
        // 決まらなかった局は max_plies の引分（報酬 0）として扱う
        const double black_view = finished.value_or(0.0);
        for (auto& [feature, mover] : visited) {
            raw.push_back(std::move(feature));
            labels.push_back(mover == Color::Black ? black_view : -black_view);
            game_ids.push_back(game);
        }
    }

    KnnIndex index;
    if (raw.empty()) {
        return index;
    }
    // 特徴ごとの平均と標準偏差（0 の次元は尺度 1 とする）
    const std::size_t count = raw.size();
    index.mean.assign(kKnnFeatureDim, 0.0);
    index.scale.assign(kKnnFeatureDim, 1.0);
    for (const std::vector<double>& feature : raw) {
        for (std::size_t dim = 0; dim < kKnnFeatureDim; ++dim) {
            index.mean[dim] += feature[dim];
        }
    }
    for (double& value : index.mean) {
        value /= static_cast<double>(count);
    }
    std::vector<double> variance(kKnnFeatureDim, 0.0);
    for (const std::vector<double>& feature : raw) {
        for (std::size_t dim = 0; dim < kKnnFeatureDim; ++dim) {
            const double diff = feature[dim] - index.mean[dim];
            variance[dim] += diff * diff;
        }
    }
    for (std::size_t dim = 0; dim < kKnnFeatureDim; ++dim) {
        const double deviation = std::sqrt(variance[dim] / static_cast<double>(count));
        index.scale[dim] = deviation > 1e-12 ? deviation : 1.0;
    }
    index.samples.reserve(count);
    for (std::size_t sample = 0; sample < count; ++sample) {
        KnnSample entry;
        entry.feature.resize(kKnnFeatureDim);
        for (std::size_t dim = 0; dim < kKnnFeatureDim; ++dim) {
            entry.feature[dim] = (raw[sample][dim] - index.mean[dim]) / index.scale[dim];
        }
        entry.label = labels[sample];
        entry.game_id = game_ids[sample];
        index.samples.push_back(std::move(entry));
    }
    return index;
}

/*
{
  "責務": { "predict_knn": "1 局面の特徴から距離の近い学習局面を探し、距離重み付き結果平均で手番側の評価値を出す" },
  "処理": [
    "索引の特徴を標準化し、L2 距離を計算する（excluded_game_id の学習局は除く）",
    "距離 0 の完全一致があれば、一致群の結果平均を使う",
    "なければ距離の小さい順（同距離は索引の順）に k 件を取り、重み 1/(d+epsilon) で結果を平均する",
    "索引が空、または最近傍が max_distance を超えたら未知とし known を false にする"
  ],
  "引数": {
    "index": "学習局面の索引",
    "feature": "生の特徴（knn_feature の戻り値）",
    "config": "近傍数・epsilon・閾値・除外 ID の設定"
  },
  "戻り値": { "prediction": "予測値と近傍の情報" },
  "副作用": { "なし": "索引は変更しない" },
  "エラー": {
    "std::invalid_argument": "k が 0、epsilon が 0 以下、max_distance が 0 以下、または特徴の次元が合わない"
  }
}
*/
KnnPrediction predict_knn(const KnnIndex& index, const std::vector<double>& feature, const KnnConfig& config) {
    validate_config(config);
    KnnPrediction prediction;
    prediction.nearest_distance = std::numeric_limits<double>::infinity();
    if (index.samples.empty()) {
        return prediction;
    }
    if (feature.size() != kKnnFeatureDim || index.mean.size() != kKnnFeatureDim ||
        index.scale.size() != kKnnFeatureDim) {
        throw std::invalid_argument("knn feature dimension does not match the index");
    }
    // 生の特徴を索引と同じ標準化に通す
    std::vector<double> query(kKnnFeatureDim);
    for (std::size_t dim = 0; dim < kKnnFeatureDim; ++dim) {
        query[dim] = (feature[dim] - index.mean[dim]) / index.scale[dim];
    }

    // 除外する学習局を外しながら距離を計算する（同距離の順序は索引の順で決める）
    struct Hit {
        double distance;
        std::size_t sample;
    };
    std::vector<Hit> hits;
    hits.reserve(index.samples.size());
    for (std::size_t sample = 0; sample < index.samples.size(); ++sample) {
        const KnnSample& entry = index.samples[sample];
        if (config.excluded_game_id && entry.game_id == *config.excluded_game_id) {
            continue;
        }
        if (entry.feature.size() != kKnnFeatureDim) {
            throw std::invalid_argument("knn sample dimension does not match the feature");
        }
        double squared = 0.0;
        for (std::size_t dim = 0; dim < kKnnFeatureDim; ++dim) {
            const double diff = entry.feature[dim] - query[dim];
            squared += diff * diff;
        }
        hits.push_back(Hit{std::sqrt(squared), sample});
    }
    if (hits.empty()) {
        return prediction;
    }
    const auto nearest = std::min_element(hits.begin(), hits.end(),
                                          [](const Hit& lhs, const Hit& rhs) { return lhs.distance < rhs.distance; });
    prediction.nearest_distance = nearest->distance;
    if (nearest->distance > config.max_distance) {
        return prediction;
    }

    // 距離 0 の完全一致群があれば、その結果の平均を使う
    double exact_sum = 0.0;
    std::size_t exact_count = 0;
    for (const Hit& hit : hits) {
        if (hit.distance == 0.0) {
            exact_sum += index.samples[hit.sample].label;
            exact_count += 1;
        }
    }
    prediction.known = true;
    if (exact_count > 0) {
        prediction.value_mover = exact_sum / static_cast<double>(exact_count);
        prediction.exact_matches = exact_count;
        prediction.neighbors = exact_count;
        return prediction;
    }

    // 距離の小さい順（同距離は索引の順）に k 件を取り、距離重み付き平均を作る
    const auto order = [](const Hit& lhs, const Hit& rhs) {
        if (lhs.distance != rhs.distance) {
            return lhs.distance < rhs.distance;
        }
        return lhs.sample < rhs.sample;
    };
    const std::size_t take = std::min(config.k, hits.size());
    std::partial_sort(hits.begin(), hits.begin() + static_cast<std::ptrdiff_t>(take), hits.end(), order);
    double weight_sum = 0.0;
    double weighted_label = 0.0;
    for (std::size_t rank = 0; rank < take; ++rank) {
        const Hit& hit = hits[rank];
        const double weight = 1.0 / (hit.distance + config.epsilon);
        weight_sum += weight;
        weighted_label += weight * index.samples[hit.sample].label;
    }
    prediction.value_mover = std::clamp(weighted_label / weight_sum, -1.0, 1.0);
    prediction.neighbors = take;
    return prediction;
}

/*
{
  "責務": { "run_knn": "根の合法手の後継を索引で評価し、評価値が最大の手を選ぶ探索本体" },
  "処理": [
    "履歴が空、末尾が局面と違う、または設定が不正なら例外。根が終端または合法手が無ければ指さずに終える",
    "各根手の静的 fallback 値を求め、最大の手を開始時点の合法 fallback として確保する",
    "根手を順に評価する。各評価の前に中断旗と時間上限を確かめ、node_limit（評価手数の上限）に達したら止める",
    "後継が終端なら Core の終端判定、千日手なら Core の千日手判定から根視点の値を作る",
    "それ以外は predict_knn の手番側値を根視点へ符号反転する。未知なら静的 fallback 値を使う",
    "評価を完了した手の中で根視点の値が最大の手を返す（同点は先頭）。評価が 1 手も無ければ fallback を返す"
  ],
  "引数": {
    "position": "探索対象の局面",
    "history": "実対局の局面履歴。末尾は position と一致すること",
    "limits": "time_limit は時間上限、node_limit は評価手数の上限（無ければ合法手数）。depth_limit は使わない",
    "config": "個体の設定",
    "index": "固定の学習局面索引",
    "cancel": "中断旗"
  },
  "戻り値": { "outcome": "探索結果、根手ごとの内訳、停止理由" },
  "副作用": { "なし": "局面・履歴・索引は変更しない" },
  "エラー": { "std::invalid_argument": "履歴が空、末尾が局面と不一致、または設定が不正" }
}
*/
KnnOutcome run_knn(const Position& position, std::span<const Position> history, const SearchLimits& limits,
                   const KnnConfig& config, const KnnIndex& index, const std::atomic<bool>& cancel) {
    if (history.empty() || !detail::same_position(history.back(), position)) {
        throw std::invalid_argument("search request history must end at the searched position");
    }
    validate_config(config);
    KnnOutcome outcome;
    const auto started = std::chrono::steady_clock::now();

    // 根が終端なら指す手が無いため、理由だけ返す
    const TerminalPositionResult root_terminal = adjudicate_terminal_position(position);
    if (root_terminal.status != TerminalPositionStatus::Ongoing) {
        outcome.stop = "terminal";
        outcome.result.info = "pure_knn stop=terminal";
        return outcome;
    }
    const std::vector<Move> moves = generate_legal_moves(position);
    if (moves.empty()) {
        outcome.stop = "no_legal_moves";
        outcome.result.info = "pure_knn stop=no_legal_moves";
        return outcome;
    }

    const Color root = position.side_to_move();
    const std::size_t arm_count = moves.size();
    outcome.arms.reserve(arm_count);
    std::size_t fallback = 0;
    double fallback_value = 0.0;
    for (std::size_t index_of_move = 0; index_of_move < arm_count; ++index_of_move) {
        KnnArmStats arm;
        arm.move = moves[index_of_move];
        arm.static_value = static_root_value(position.after_move(moves[index_of_move]), root, config.score_scale_cp);
        if (index_of_move == 0 || arm.static_value > fallback_value) {
            fallback = index_of_move;
            fallback_value = arm.static_value;
        }
        outcome.arms.push_back(std::move(arm));
    }
    // 開始時点で合法な fallback を確保する。評価が 1 手も完了しなくても、この手を返す
    outcome.result.best_move = moves[fallback];

    // node_limit が無ければ合法手数を上限にし、全手を評価して終わらせる
    const std::uint64_t budget = limits.node_limit.value_or(static_cast<std::uint64_t>(arm_count));
    std::uint64_t evaluated = 0;
    std::uint64_t unknown = 0;
    std::string stop = "complete";
    for (std::size_t index_of_move = 0; index_of_move < arm_count; ++index_of_move) {
        if (evaluated >= budget) {
            stop = "node_limit";
            break;
        }
        // 各評価の前に中断旗と時間上限を確かめる
        if (cancel.load(std::memory_order_relaxed)) {
            stop = "cancel";
            break;
        }
        if (elapsed_over(started, limits.time_limit)) {
            stop = "time_limit";
            break;
        }
        KnnArmStats& arm = outcome.arms[index_of_move];
        const Position next = position.after_move(moves[index_of_move]);
        std::vector<Position> next_history(history.begin(), history.end());
        next_history.push_back(next);

        // 終局と千日手は Core の判定を優先する
        const TerminalPositionResult terminal = adjudicate_terminal_position(next);
        if (terminal.status != TerminalPositionStatus::Ongoing) {
            arm.value_root = terminal_root_reward(terminal, root);
            arm.source = "terminal";
        } else {
            const RepetitionResult repetition =
                next_history.size() >= kRepetitionMinHistory ? adjudicate_repetition(next_history) : RepetitionResult{};
            if (repetition.status != RepetitionStatus::None) {
                arm.value_root = repetition_root_reward(repetition.status, root);
                arm.source = "repetition";
            } else {
                // 後継の手番は根の相手。予測は手番側視点なので符号を反転して根視点にする
                const KnnPrediction prediction = predict_knn(index, knn_feature(next), config);
                if (prediction.known) {
                    arm.value_root = -prediction.value_mover;
                    arm.source = "knn";
                } else {
                    arm.value_root = arm.static_value;
                    arm.source = "static_fallback";
                    unknown += 1;
                }
            }
        }
        arm.evaluated = true;
        evaluated += 1;
    }

    // 評価を完了した手の中で根視点の値が最大の手を選ぶ。同点は先頭。評価が無ければ fallback
    std::optional<std::size_t> best;
    for (std::size_t index_of_move = 0; index_of_move < arm_count; ++index_of_move) {
        const KnnArmStats& arm = outcome.arms[index_of_move];
        if (!arm.evaluated) {
            continue;
        }
        if (!best || arm.value_root > outcome.arms[*best].value_root) {
            best = index_of_move;
        }
    }
    const std::size_t chosen = best.value_or(fallback);
    const double chosen_value = best ? outcome.arms[chosen].value_root : outcome.arms[chosen].static_value;
    outcome.result.best_move = moves[chosen];
    outcome.result.score_cp =
        static_cast<std::int32_t>(std::lround(chosen_value * static_cast<double>(config.score_scale_cp)));
    outcome.result.nodes = evaluated;
    outcome.result.depth = 1;
    outcome.result.info = "pure_knn stop=" + stop + " evaluated=" + std::to_string(evaluated) +
                          " arms=" + std::to_string(arm_count) + " unknown=" + std::to_string(unknown) +
                          " k=" + std::to_string(config.k) + " index=" + std::to_string(index.samples.size());
    outcome.stop = stop;
    return outcome;
}

/*
{
  "責務": { "KnnEngine": "設定から学習索引を作って Engine を作る" },
  "引数": { "config": "個体の設定。学習局の設定から索引を生成する" },
  "エラー": { "std::invalid_argument": "設定が不正" }
}
*/
KnnEngine::KnnEngine(KnnConfig config) : config_(config), index_(build_knn_index(config.training)) {
    validate_config(config_);
}

/*
{
  "責務": { "KnnEngine": "設定と既に作った索引から Engine を作る（索引の差し替え試験に使う）" },
  "引数": { "config": "個体の設定", "index": "固定の学習局面索引" },
  "エラー": { "std::invalid_argument": "設定が不正" }
}
*/
KnnEngine::KnnEngine(KnnConfig config, KnnIndex index) : config_(config), index_(std::move(index)) {
    validate_config(config_);
}

/*
{
  "責務": { "name": "Registry ID と同じ個体名を返す" },
  "戻り値": { "name": "pure_knn" }
}
*/
std::string KnnEngine::name() const {
    return "pure_knn";
}

/*
{
  "責務": { "search": "履歴なしの探索。局面だけを履歴とみなして探索本体へ渡す" },
  "引数": {
    "position": "探索対象の局面",
    "limits": "探索の上限"
  },
  "戻り値": { "result": "探索結果。info に停止理由を書く" }
}
*/
SearchResult KnnEngine::search(const Position& position, const SearchLimits& limits) {
    const Position single[1] = {position};
    const SearchRequest request{position, limits, SearchHistoryView{std::span<const Position>(single, 1)}};
    return search(request);
}

/*
{
  "責務": { "history_aware": "履歴つき探索を実装しているため true を返す" },
  "戻り値": { "aware": "true" }
}
*/
bool KnnEngine::history_aware() const {
    return true;
}

/*
{
  "責務": { "search": "履歴つきの探索要求を処理し、千日手判定へ実対局の履歴を渡す" },
  "処理": [
    "探索本体（run_knn）へ局面・上限・履歴・索引・中断旗を渡す",
    "内訳は捨て、Engine の結果だけを返す"
  ],
  "引数": { "request": "局面・上限・履歴をまとめた要求" },
  "戻り値": { "result": "探索結果" },
  "エラー": { "std::invalid_argument": "履歴が空、または末尾が探索対象と一致しない" }
}
*/
SearchResult KnnEngine::search(const SearchRequest& request) {
    return run_knn(request.position, request.history.positions, request.limits, config_, index_, cancel_).result;
}

/*
{
  "責務": { "request_cancel": "実行中または次の探索へ中断を要求する" },
  "副作用": { "cancel_": "true になる。clear_cancel を呼ぶまで探索は打ち切られる" }
}
*/
void KnnEngine::request_cancel() noexcept {
    cancel_.store(true, std::memory_order_relaxed);
}

/*
{
  "責務": { "clear_cancel": "中断要求を取り消す" },
  "副作用": { "cancel_": "false になる" }
}
*/
void KnnEngine::clear_cancel() noexcept {
    cancel_.store(false, std::memory_order_relaxed);
}

/*
{
  "責務": { "cancel_requested": "中断要求が立っているかを返す" },
  "戻り値": { "requested": "旗が立っていれば true" }
}
*/
bool KnnEngine::cancel_requested() const noexcept {
    return cancel_.load(std::memory_order_relaxed);
}

} // namespace kadoka::shogi::knn
