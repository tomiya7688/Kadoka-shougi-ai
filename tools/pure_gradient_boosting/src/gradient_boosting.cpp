#include "kadoka/gbm/gradient_boosting.hpp"

#include "kadoka/engine.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <numeric>
#include <optional>
#include <random>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::shogi::gbm {

namespace {

// 駒種の数（成りを含む14種。玉を含む）。特徴の盤上の並びに使う（Issue #478）
constexpr std::size_t kPieceKinds = 14;

// 持ち駒の種類の数（歩・香・桂・銀・金・角・飛の7種）（Issue #478）
constexpr std::size_t kHandKinds = 7;

// 同一局面が 4 回出現するには少なくとも 13 局面の履歴が要る（Core の千日手判定の前提）
constexpr std::size_t kRepetitionMinHistory = 13;

// 学習済みモデルの保存形式の先頭行（版を含む）
constexpr const char* kModelHeader = "kadoka.gradient_boosting.v1";

/*
{
  "責務": { "uniform_index": "棄却サンプリングで 0 以上 n 未満の一様な添字を作る" },
  "処理": [
    "乱数の 64bit 値のうち、n で割り切れる範囲に入るものだけを使う",
    "処理系の分布実装に依らず、同じ seed で同じ列になる"
  ],
  "引数": {
    "rng": "乱数生成器（呼び出しごとに状態が進む）",
    "n": "添字の個数。1 以上"
  },
  "戻り値": { "index": "0 以上 n 未満の添字" },
  "副作用": { "rng": "乱数列を進める" }
}
*/
std::size_t uniform_index(std::mt19937_64& rng, std::size_t n) {
    const std::uint64_t bound = static_cast<std::uint64_t>(n);
    const std::uint64_t max_value = std::numeric_limits<std::uint64_t>::max();
    const std::uint64_t limit = max_value - (max_value % bound);
    while (true) {
        const std::uint64_t value = rng();
        if (value < limit) {
            return static_cast<std::size_t>(value % bound);
        }
    }
}

/*
{
  "責務": { "mean_squared_error_of_labels": "予測値と目的変数の二乗誤差の平均を求める" },
  "引数": {
    "labels": "目的変数",
    "predictions": "予測値（labels と同じ個数）"
  },
  "戻り値": { "mse": "二乗誤差の平均。空なら 0" }
}
*/
double mean_squared_error(const std::vector<double>& labels, const std::vector<double>& predictions) {
    if (labels.empty()) {
        return 0.0;
    }
    double sum = 0.0;
    for (std::size_t index = 0; index < labels.size(); ++index) {
        const double diff = labels[index] - predictions[index];
        sum += diff * diff;
    }
    return sum / static_cast<double>(labels.size());
}

/*
{
  "責務": { "model_mean_squared_error": "学習済みモデルで標本を予測し、二乗誤差の平均を求める" },
  "引数": {
    "model": "学習済みモデル",
    "samples": "評価する標本"
  },
  "戻り値": { "mse": "二乗誤差の平均。空なら 0" }
}
*/
double model_mean_squared_error(const GradientBoostingModel& model, const std::vector<TrainingSample>& samples) {
    std::vector<double> labels;
    std::vector<double> predictions;
    labels.reserve(samples.size());
    predictions.reserve(samples.size());
    for (const TrainingSample& sample : samples) {
        labels.push_back(sample.label);
        predictions.push_back(model.predict(sample.features));
    }
    return mean_squared_error(labels, predictions);
}

/*
{
  "責務": { "Split": "回帰木の1回の分岐の候補を保持する" },
  "フィールド": {
    "found": "有効な分岐があれば true",
    "feature": "分岐に使う特徴の添字",
    "threshold": "閾値。x[feature] <= threshold なら左へ進む"
  }
}
*/
struct Split {
    bool found{false};
    std::size_t feature{0};
    double threshold{0.0};
};

/*
{
  "責務": { "best_split": "区間の標本から、二乗誤差の減少が最大になる分岐を探す" },
  "処理": [
    "各特徴について、値と添字の順（全順序）に並べ替える",
    "値が変わる境目ごとに、左右の残差の和から二乗誤差の減少量を求める",
    "左右がともに min_leaf 件以上の分岐だけを候補にする",
    "減少量が正で最大のものを採る。同点は先に見つけた特徴と閾値を残す"
  ],
  "引数": {
    "order": "標本の添字の列",
    "begin": "区間の先頭（含む）",
    "end": "区間の末尾（含まない）",
    "train": "訓練標本",
    "residual": "標本ごとの現在の残差",
    "min_leaf": "葉に残す最小件数"
  },
  "戻り値": { "split": "見つかった分岐。無ければ found が false" },
  "副作用": { "状態": "order の区間の並びは変えない（作業用の複製を並べる）" }
}
*/
Split best_split(const std::vector<std::size_t>& order, std::size_t begin, std::size_t end,
                 const std::vector<TrainingSample>& train, const std::vector<double>& residual,
                 std::size_t min_leaf) {
    const std::size_t count = end - begin;
    double total = 0.0;
    for (std::size_t index = begin; index < end; ++index) {
        total += residual[order[index]];
    }
    double best_gain = 0.0;
    Split best;
    std::vector<std::size_t> sorted(order.begin() + static_cast<std::ptrdiff_t>(begin),
                                    order.begin() + static_cast<std::ptrdiff_t>(end));
    for (std::size_t feature = 0; feature < kFeatureCount; ++feature) {
        // 値が同じなら添字順にして、並びを一意にする
        std::sort(sorted.begin(), sorted.end(), [&](std::size_t lhs, std::size_t rhs) {
            const double lhs_value = train[lhs].features[feature];
            const double rhs_value = train[rhs].features[feature];
            if (lhs_value != rhs_value) {
                return lhs_value < rhs_value;
            }
            return lhs < rhs;
        });
        double left_sum = 0.0;
        for (std::size_t index = 0; index + 1 < count; ++index) {
            left_sum += residual[sorted[index]];
            const std::size_t left_count = index + 1;
            const std::size_t right_count = count - left_count;
            const double value = train[sorted[index]].features[feature];
            const double next_value = train[sorted[index + 1]].features[feature];
            if (value == next_value) {
                continue;
            }
            if (left_count < min_leaf || right_count < min_leaf) {
                continue;
            }
            const double right_sum = total - left_sum;
            const double gain = left_sum * left_sum / static_cast<double>(left_count) +
                                right_sum * right_sum / static_cast<double>(right_count) -
                                total * total / static_cast<double>(count);
            if (gain > best_gain) {
                best_gain = gain;
                best.found = true;
                best.feature = feature;
                best.threshold = (value + next_value) / 2.0;
            }
        }
    }
    return best;
}

/*
{
  "責務": { "build_node": "区間の標本を使って回帰木の節点を再帰的に作る" },
  "処理": [
    "節点を追加し、区間の残差の平均を葉の値として置く",
    "深さが max_depth に達するか件数が足りなければ葉のまま返す",
    "分岐が見つかれば区間を閾値で並べ替え、左右の子を作る"
  ],
  "引数": {
    "tree": "節点を追加する回帰木",
    "order": "標本の添字の作業列（区間ごとに並べ替える）",
    "begin": "区間の先頭",
    "end": "区間の末尾",
    "depth": "この節点の深さ（根は 0）",
    "train": "訓練標本",
    "residual": "標本ごとの現在の残差",
    "config": "学習設定（max_depth と min_leaf_samples を使う）"
  },
  "戻り値": { "index": "作った節点の添字" },
  "副作用": { "tree": "節点が追加される。order の区間が並べ替えられる" },
  "補足": ["子の添字は親より大きくなる（保存形式の検査で循環を防ぐ前提）"]
}
*/
std::size_t build_node(RegressionTree& tree, std::vector<std::size_t>& order, std::size_t begin, std::size_t end,
                       std::uint32_t depth, const std::vector<TrainingSample>& train,
                       const std::vector<double>& residual, const GradientBoostingTrainConfig& config) {
    const std::size_t node_index = tree.nodes.size();
    tree.nodes.push_back(TreeNode{});
    const std::size_t count = end - begin;
    double sum = 0.0;
    for (std::size_t index = begin; index < end; ++index) {
        sum += residual[order[index]];
    }
    tree.nodes[node_index].leaf = true;
    tree.nodes[node_index].value = sum / static_cast<double>(count);
    if (depth >= config.max_depth || count < 2 * config.min_leaf_samples) {
        return node_index;
    }
    const Split split = best_split(order, begin, end, train, residual, config.min_leaf_samples);
    if (!split.found) {
        return node_index;
    }
    const auto middle = std::stable_partition(
        order.begin() + static_cast<std::ptrdiff_t>(begin), order.begin() + static_cast<std::ptrdiff_t>(end),
        [&](std::size_t sample) { return train[sample].features[split.feature] <= split.threshold; });
    const std::size_t mid = static_cast<std::size_t>(middle - order.begin());
    const std::size_t left = build_node(tree, order, begin, mid, depth + 1, train, residual, config);
    const std::size_t right = build_node(tree, order, mid, end, depth + 1, train, residual, config);
    tree.nodes[node_index].leaf = false;
    tree.nodes[node_index].feature = split.feature;
    tree.nodes[node_index].threshold = split.threshold;
    tree.nodes[node_index].left = left;
    tree.nodes[node_index].right = right;
    tree.nodes[node_index].value = 0.0;
    return node_index;
}

/*
{
  "責務": { "validate_train_config": "学習設定が仕様の範囲内かを確かめる" },
  "処理": [
    "learning_rate は有限で正",
    "max_depth と min_leaf_samples と early_stopping_patience は 1 以上"
  ],
  "引数": { "config": "確かめる学習設定" },
  "副作用": { "状態": "なし" },
  "エラー": { "std::invalid_argument": "範囲外の値があるとき" }
}
*/
void validate_train_config(const GradientBoostingTrainConfig& config) {
    if (!std::isfinite(config.learning_rate) || config.learning_rate <= 0.0) {
        throw std::invalid_argument("learning_rate must be a finite positive number");
    }
    if (config.max_depth == 0) {
        throw std::invalid_argument("max_depth must be at least 1");
    }
    if (config.min_leaf_samples == 0) {
        throw std::invalid_argument("min_leaf_samples must be at least 1");
    }
    if (config.early_stopping_patience == 0) {
        throw std::invalid_argument("early_stopping_patience must be at least 1");
    }
}

/*
{
  "責務": { "elapsed_over": "開始からの経過が時間上限に達したかを返す" },
  "引数": {
    "started": "開始時刻",
    "limit": "時間上限。空なら上限なし"
  },
  "戻り値": { "over": "上限に達していれば true" },
  "副作用": { "状態": "なし" }
}
*/
bool elapsed_over(std::chrono::steady_clock::time_point started,
                  const std::optional<std::chrono::milliseconds>& limit) {
    if (!limit) {
        return false;
    }
    return std::chrono::steady_clock::now() - started >= *limit;
}

/*
{
  "責務": { "read_token": "空白区切りの次の語を読む。無ければ例外" },
  "引数": { "in": "読み取り元の入力" },
  "戻り値": { "token": "読んだ語" },
  "副作用": { "in": "読み位置が進む" },
  "エラー": { "std::invalid_argument": "語が無いとき" }
}
*/
std::string read_token(std::istringstream& in) {
    std::string token;
    if (!(in >> token)) {
        throw std::invalid_argument("model text ended unexpectedly");
    }
    return token;
}

/*
{
  "責務": { "expect_token": "次の語が期待する語かを確かめる" },
  "引数": {
    "in": "読み取り元の入力",
    "expected": "期待する語"
  },
  "副作用": { "in": "読み位置が進む" },
  "エラー": { "std::invalid_argument": "期待する語と違うとき" }
}
*/
void expect_token(std::istringstream& in, const std::string& expected) {
    const std::string token = read_token(in);
    if (token != expected) {
        throw std::invalid_argument("model text expected '" + expected + "' but found '" + token + "'");
    }
}

/*
{
  "責務": { "read_double": "次の語を有限の実数として読む" },
  "引数": { "in": "読み取り元の入力" },
  "戻り値": { "value": "読んだ有限の実数" },
  "副作用": { "in": "読み位置が進む" },
  "エラー": { "std::invalid_argument": "実数として読めない、または有限でないとき" }
}
*/
double read_double(std::istringstream& in) {
    double value = 0.0;
    if (!(in >> value) || !std::isfinite(value)) {
        throw std::invalid_argument("model text has an invalid real number");
    }
    return value;
}

/*
{
  "責務": { "read_size": "次の語を非負の整数として読む" },
  "引数": { "in": "読み取り元の入力" },
  "戻り値": { "value": "読んだ整数" },
  "副作用": { "in": "読み位置が進む" },
  "エラー": { "std::invalid_argument": "整数として読めないとき" }
}
*/
std::size_t read_size(std::istringstream& in) {
    long long value = 0;
    if (!(in >> value) || value < 0) {
        throw std::invalid_argument("model text has an invalid integer");
    }
    return static_cast<std::size_t>(value);
}

} // namespace

/*
{
  "責務": { "predict": "特徴量から根を起点に葉まで進み、葉の出力値を返す" },
  "処理": ["節点が葉になるまで、x[feature] <= threshold なら左、そうでなければ右へ進む"],
  "引数": { "features": "固定特徴量" },
  "戻り値": { "value": "葉の出力値" },
  "副作用": { "状態": "なし" },
  "エラー": { "std::invalid_argument": "節点列が空のとき" }
}
*/
double RegressionTree::predict(const FeatureVector& features) const {
    if (nodes.empty()) {
        throw std::invalid_argument("regression tree has no nodes");
    }
    std::size_t index = 0;
    while (!nodes.at(index).leaf) {
        const TreeNode& node = nodes[index];
        index = features[node.feature] <= node.threshold ? node.left : node.right;
    }
    return nodes[index].value;
}

/*
{
  "責務": { "predict": "base と全木の縮小された出力の和を返す" },
  "処理": ["木を学習順に読み、出力の和に学習率 η を掛けて base に足す"],
  "引数": { "features": "固定特徴量" },
  "戻り値": { "value": "手番側から見た予測値（範囲は保証しない）" },
  "副作用": { "状態": "なし" }
}
*/
double GradientBoostingModel::predict(const FeatureVector& features) const {
    double sum = 0.0;
    for (const RegressionTree& tree : trees) {
        sum += tree.predict(features);
    }
    return base + learning_rate * sum;
}

/*
{
  "責務": { "extract_features": "局面を手番側視点の固定特徴量へ写す" },
  "処理": [
    "盤上の駒を駒種（14種）と手番相対（自・相手）で数え、自分側は 0〜13、相手側は 14〜27 に入れる",
    "持ち駒を種類（7種）と手番相対で数え、自分側は 28〜34、相手側は 35〜41 に入れる"
  ],
  "引数": { "position": "特徴を作る局面" },
  "戻り値": { "features": "固定特徴量。手番側が自分側" },
  "副作用": { "状態": "なし" }
}
*/
FeatureVector extract_features(const Position& position) {
    FeatureVector features{};
    const Color me = position.side_to_move();
    const Color opponent = opposite(me);
    // 盤上の駒（手番相対の駒種ごとの数）
    for (const Piece& piece : position.board()) {
        if (piece.empty()) {
            continue;
        }
        const std::size_t kind = static_cast<std::size_t>(piece.type) - 1U;
        const std::size_t base = piece.color == me ? 0U : kPieceKinds;
        features[base + kind] += 1.0;
    }
    // 持ち駒（歩から飛まで）
    for (std::size_t kind = 0; kind < kHandKinds; ++kind) {
        const PieceType type = static_cast<PieceType>(kind + 1U);
        features[2U * kPieceKinds + kind] = static_cast<double>(position.hand_count(me, type));
        features[2U * kPieceKinds + kHandKinds + kind] = static_cast<double>(position.hand_count(opponent, type));
    }
    return features;
}

/*
{
  "責務": { "terminal_value_for": "終端の判定を、指定した視点から見た結果 [0,1] に変換する" },
  "処理": [
    "勝者があれば、勝者が視点なら 1、そうでなければ 0",
    "敗者があれば、敗者が視点なら 0、そうでなければ 1",
    "どちらも無ければ 0.5"
  ],
  "引数": {
    "terminal": "Core の終端判定結果（絶対の先後で表す）",
    "perspective": "値を見る側の手番"
  },
  "戻り値": { "value": "視点から見た結果。[0,1]" },
  "副作用": { "状態": "なし" }
}
*/
double terminal_value_for(const TerminalPositionResult& terminal, Color perspective) {
    if (terminal.winner) {
        return *terminal.winner == perspective ? 1.0 : 0.0;
    }
    if (terminal.loser) {
        return *terminal.loser == perspective ? 0.0 : 1.0;
    }
    return 0.5;
}

/*
{
  "責務": { "repetition_value_for": "千日手の判定結果を、指定した視点から見た結果 [0,1] に変換する" },
  "処理": [
    "千日手でなければ空を返す",
    "通常の千日手は 0.5",
    "連続王手の千日手は、反則側が視点なら 0、相手なら 1"
  ],
  "引数": {
    "status": "Core の千日手判定結果",
    "perspective": "値を見る側の手番"
  },
  "戻り値": { "value": "視点から見た結果。千日手でなければ空" },
  "副作用": { "状態": "なし" }
}
*/
std::optional<double> repetition_value_for(RepetitionStatus status, Color perspective) {
    switch (status) {
    case RepetitionStatus::None:
        return std::nullopt;
    case RepetitionStatus::Draw:
        return 0.5;
    case RepetitionStatus::BlackLosesPerpetualCheck:
        return perspective == Color::Black ? 0.0 : 1.0;
    case RepetitionStatus::WhiteLosesPerpetualCheck:
        return perspective == Color::White ? 0.0 : 1.0;
    }
    return std::nullopt;
}

/*
{
  "責務": { "root_value_of_successor": "後継局面の相手側予測を、根の手番から見た値へ写す" },
  "処理": ["後継局面の手番は相手なので、根視点の値は 1 - 相手側の予測値"],
  "引数": { "successor_prediction": "後継局面の手番（相手）から見た予測値" },
  "戻り値": { "value": "根の手番から見た値（符号反転済み）" },
  "副作用": { "状態": "なし" }
}
*/
double root_value_of_successor(double successor_prediction) {
    return 1.0 - successor_prediction;
}

/*
{
  "責務": { "generate_selfplay_samples": "seed 付きの一様ランダム着手の自己対局から、局面ごとの学習標本を作る" },
  "処理": [
    "初期局面から games 局を、合法手の一様乱数で指し進める",
    "各局面の特徴と手番を記録し、終局後に手番側から見た結果を目的変数にする",
    "max_plies に達した局は引分（0.5）として扱う",
    "終局・千日手は Core の判定を使う"
  ],
  "引数": {
    "seed": "乱数の種。同じ値なら同じ標本になる",
    "games": "生成する対局数",
    "max_plies": "1 局の打ち切り手数"
  },
  "戻り値": { "samples": "局面ごとの標本。game_id は 1 から始まる対局番号" },
  "副作用": { "状態": "なし" },
  "補足": ["外部棋譜とは分けて扱う（#478 の学習設計）"]
}
*/
std::vector<TrainingSample> generate_selfplay_samples(std::uint64_t seed, std::size_t games,
                                                      std::uint32_t max_plies) {
    std::mt19937_64 rng(seed);
    std::vector<TrainingSample> samples;
    for (std::size_t game = 0; game < games; ++game) {
        const std::uint64_t game_id = static_cast<std::uint64_t>(game) + 1U;
        // 対局中に記録した局面と、その時の手番
        std::vector<std::pair<FeatureVector, Color>> visited;
        std::vector<Position> history{Position::startpos()};
        // 結果を決める（手番側から見た値を、記録した全局面へ付ける）
        std::optional<std::vector<double>> labels;
        for (std::uint32_t ply = 0;; ++ply) {
            const Position& current = history.back();
            visited.emplace_back(extract_features(current), current.side_to_move());
            const TerminalPositionResult terminal = adjudicate_terminal_position(current);
            if (terminal.status != TerminalPositionStatus::Ongoing) {
                labels = std::vector<double>{};
                for (const auto& entry : visited) {
                    labels->push_back(terminal_value_for(terminal, entry.second));
                }
                break;
            }
            if (history.size() >= kRepetitionMinHistory) {
                const RepetitionResult repetition = adjudicate_repetition(history);
                if (repetition.status != RepetitionStatus::None) {
                    labels = std::vector<double>{};
                    for (const auto& entry : visited) {
                        labels->push_back(repetition_value_for(repetition.status, entry.second).value_or(0.5));
                    }
                    break;
                }
            }
            if (ply >= max_plies) {
                labels = std::vector<double>(visited.size(), 0.5);
                break;
            }
            const std::vector<Move> moves = generate_legal_moves(current);
            if (moves.empty()) {
                throw std::logic_error("non-terminal position must have a legal move");
            }
            Position next = current.after_move(moves[uniform_index(rng, moves.size())]);
            history.push_back(std::move(next));
        }
        for (std::size_t index = 0; index < visited.size(); ++index) {
            TrainingSample sample;
            sample.features = visited[index].first;
            sample.label = (*labels)[index];
            sample.game_id = game_id;
            samples.push_back(sample);
        }
    }
    return samples;
}

/*
{
  "責務": { "split_by_game": "対局 ID を剰余で振り分け、同じ対局の局面を必ず同じ側へ入れる" },
  "処理": [
    "game_id を heldout_modulo で割った余りが 0 の対局を heldout に入れる",
    "それ以外の対局を train に入れる"
  ],
  "引数": {
    "samples": "分割する標本",
    "heldout_modulo": "heldout の割合を決める剰余。2 以上"
  },
  "戻り値": { "split": "対局単位の分割結果" },
  "副作用": { "状態": "なし" },
  "エラー": { "std::invalid_argument": "heldout_modulo が 2 未満のとき" }
}
*/
TrainHeldoutSplit split_by_game(const std::vector<TrainingSample>& samples, std::uint32_t heldout_modulo) {
    if (heldout_modulo < 2) {
        throw std::invalid_argument("heldout_modulo must be at least 2");
    }
    TrainHeldoutSplit split;
    for (const TrainingSample& sample : samples) {
        if (sample.game_id % heldout_modulo == 0) {
            split.heldout.push_back(sample);
        } else {
            split.train.push_back(sample);
        }
    }
    return split;
}

/*
{
  "責務": { "train_gradient_boosting": "残差に木を順次当てはめ、heldout の二乗誤差で早期停止する加算モデルを学習する" },
  "処理": [
    "base を訓練目的変数の平均にし、予測を base で初期化する",
    "各 round で現在の残差に深さ max_depth の回帰木を二乗誤差で当てはめ、η 倍して予測へ足す",
    "heldout の二乗誤差が early_stopping_patience 回改善しなければ止める",
    "最良だった木数へ切り詰め、学習順序と η を残して経過を TrainReport へ書く"
  ],
  "引数": {
    "train": "訓練標本",
    "heldout": "heldout 標本（早期停止の判定に使う）",
    "config": "学習設定"
  },
  "戻り値": { "result": "学習済みモデルと経過" },
  "副作用": { "状態": "なし" },
  "エラー": { "std::invalid_argument": "訓練または heldout が空、設定が範囲外のとき" }
}
*/
TrainResult train_gradient_boosting(const std::vector<TrainingSample>& train,
                                    const std::vector<TrainingSample>& heldout,
                                    const GradientBoostingTrainConfig& config) {
    if (train.empty() || heldout.empty()) {
        throw std::invalid_argument("train and heldout samples must not be empty");
    }
    validate_train_config(config);

    std::vector<double> train_labels;
    std::vector<double> heldout_labels;
    train_labels.reserve(train.size());
    heldout_labels.reserve(heldout.size());
    double label_sum = 0.0;
    for (const TrainingSample& sample : train) {
        train_labels.push_back(sample.label);
        label_sum += sample.label;
    }
    for (const TrainingSample& sample : heldout) {
        heldout_labels.push_back(sample.label);
    }
    const double base = label_sum / static_cast<double>(train.size());

    TrainResult result;
    result.model.base = base;
    result.model.learning_rate = config.learning_rate;
    // 木を入れる前の予測は base だけ
    std::vector<double> train_predictions(train.size(), base);
    std::vector<double> heldout_predictions(heldout.size(), base);
    result.report.train_mse_before = mean_squared_error(train_labels, train_predictions);
    result.report.heldout_mse_before = mean_squared_error(heldout_labels, heldout_predictions);

    double best_heldout_mse = result.report.heldout_mse_before;
    std::size_t best_round = 0;
    std::uint32_t stale_rounds = 0;
    std::string stop_reason = "rounds";
    std::vector<double> residual(train.size(), 0.0);
    for (std::uint32_t round = 0; round < config.rounds; ++round) {
        for (std::size_t index = 0; index < train.size(); ++index) {
            residual[index] = train[index].label - train_predictions[index];
        }
        std::vector<std::size_t> order(train.size());
        std::iota(order.begin(), order.end(), std::size_t{0});
        RegressionTree tree;
        build_node(tree, order, 0, order.size(), 0, train, residual, config);
        for (std::size_t index = 0; index < train.size(); ++index) {
            train_predictions[index] += config.learning_rate * tree.predict(train[index].features);
        }
        for (std::size_t index = 0; index < heldout.size(); ++index) {
            heldout_predictions[index] += config.learning_rate * tree.predict(heldout[index].features);
        }
        result.model.trees.push_back(std::move(tree));
        result.report.rounds_trained = result.model.trees.size();

        const double heldout_mse = mean_squared_error(heldout_labels, heldout_predictions);
        if (heldout_mse < best_heldout_mse) {
            best_heldout_mse = heldout_mse;
            best_round = result.model.trees.size();
            stale_rounds = 0;
        } else {
            ++stale_rounds;
            if (stale_rounds >= config.early_stopping_patience) {
                stop_reason = "early_stop";
                break;
            }
        }
    }
    // 早期停止の判定で最良だった木数へ切り詰める
    result.model.trees.resize(best_round);
    result.report.best_round = best_round;
    result.report.stop_reason = stop_reason;
    result.report.train_mse_after = model_mean_squared_error(result.model, train);
    result.report.heldout_mse_after = model_mean_squared_error(result.model, heldout);
    return result;
}

/*
{
  "責務": { "serialize_model": "モデルを学習順序・η・特徴版を含む text 形式にする" },
  "処理": [
    "先頭行に保存形式の版を書き、特徴版・特徴個数・base・η・木数を続ける",
    "各木は節点数を書き、節点ごとに leaf（値）か split（特徴・閾値・左右の子）を書く",
    "実数は 17 桁で書き、読み戻しで同じ値になるようにする"
  ],
  "引数": { "model": "保存するモデル" },
  "戻り値": { "text": "text 形式のモデル。parse_model で同じモデルに戻せる" },
  "副作用": { "状態": "なし" }
}
*/
std::string serialize_model(const GradientBoostingModel& model) {
    std::ostringstream out;
    out << std::setprecision(17);
    out << kModelHeader << '\n';
    out << "feature_schema_version " << model.feature_schema_version << '\n';
    out << "feature_count " << kFeatureCount << '\n';
    out << "base " << model.base << '\n';
    out << "learning_rate " << model.learning_rate << '\n';
    out << "trees " << model.trees.size() << '\n';
    for (const RegressionTree& tree : model.trees) {
        out << "tree " << tree.nodes.size() << '\n';
        for (const TreeNode& node : tree.nodes) {
            if (node.leaf) {
                out << "leaf " << node.value << '\n';
            } else {
                out << "split " << node.feature << ' ' << node.threshold << ' ' << node.left << ' ' << node.right
                    << '\n';
            }
        }
    }
    return out.str();
}

/*
{
  "責務": { "parse_model": "serialize_model の出力を読み、モデルへ戻す" },
  "処理": [
    "先頭行の版と特徴個数を確かめる",
    "木ごとの節点数と節点の値を読む",
    "子の添字は親より大きく節点数未満、特徴添字は特徴個数未満であることを確かめる",
    "読み終えた後に余分な語が無いことを確かめる"
  ],
  "引数": { "text": "serialize_model の出力" },
  "戻り値": { "model": "読み込んだモデル" },
  "副作用": { "状態": "なし" },
  "エラー": { "std::invalid_argument": "形式・版・特徴個数・添字の範囲が不正なとき" }
}
*/
GradientBoostingModel parse_model(std::string_view text) {
    std::istringstream in{std::string(text)};
    expect_token(in, kModelHeader);
    GradientBoostingModel model;
    expect_token(in, "feature_schema_version");
    if (read_size(in) != kFeatureSchemaVersion) {
        throw std::invalid_argument("unsupported feature schema version");
    }
    model.feature_schema_version = kFeatureSchemaVersion;
    expect_token(in, "feature_count");
    if (read_size(in) != kFeatureCount) {
        throw std::invalid_argument("feature count does not match this build");
    }
    expect_token(in, "base");
    model.base = read_double(in);
    expect_token(in, "learning_rate");
    model.learning_rate = read_double(in);
    if (model.learning_rate <= 0.0) {
        throw std::invalid_argument("learning_rate must be positive");
    }
    expect_token(in, "trees");
    const std::size_t tree_count = read_size(in);
    for (std::size_t tree_index = 0; tree_index < tree_count; ++tree_index) {
        expect_token(in, "tree");
        const std::size_t node_count = read_size(in);
        if (node_count == 0) {
            throw std::invalid_argument("regression tree must have at least one node");
        }
        RegressionTree tree;
        for (std::size_t index = 0; index < node_count; ++index) {
            TreeNode node;
            const std::string kind = read_token(in);
            if (kind == "leaf") {
                node.leaf = true;
                node.value = read_double(in);
            } else if (kind == "split") {
                node.leaf = false;
                node.feature = read_size(in);
                node.threshold = read_double(in);
                node.left = read_size(in);
                node.right = read_size(in);
                if (node.feature >= kFeatureCount) {
                    throw std::invalid_argument("split feature index is out of range");
                }
                // 子は親より後ろに置かれるため、添字が親以下や節点数以上なら不正
                if (node.left <= index || node.right <= index || node.left >= node_count ||
                    node.right >= node_count) {
                    throw std::invalid_argument("split child index is out of range");
                }
            } else {
                throw std::invalid_argument("unknown tree node kind: " + kind);
            }
            tree.nodes.push_back(node);
        }
        model.trees.push_back(std::move(tree));
    }
    std::string trailing;
    if (in >> trailing) {
        throw std::invalid_argument("model text has extra content");
    }
    return model;
}

/*
{
  "責務": { "GradientBoostingEngine": "学習済みモデルと設定を受けて Engine を作る" },
  "引数": {
    "model": "学習済みモデル",
    "config": "予算の設定。既定値は暫定 preset（#478）"
  }
}
*/
GradientBoostingEngine::GradientBoostingEngine(GradientBoostingModel model, GradientBoostingEngineConfig config)
    : model_(std::move(model)), config_(config) {}

/*
{
  "責務": { "name": "Registry ID と同じ個体名を返す" },
  "戻り値": { "name": "pure_gradient_boosting" }
}
*/
std::string GradientBoostingEngine::name() const {
    return "pure_gradient_boosting";
}

/*
{
  "責務": { "search": "履歴なしの探索。局面だけを履歴とみなして探索本体へ渡す" },
  "引数": {
    "position": "探索対象の局面",
    "limits": "探索の上限。depth_limit は使わない"
  },
  "戻り値": { "result": "探索結果。info に停止理由を書く" }
}
*/
SearchResult GradientBoostingEngine::search(const Position& position, const SearchLimits& limits) {
    const std::vector<Position> history{position};
    return search_with_history(position, limits, history);
}

/*
{
  "責務": { "history_aware": "履歴つき探索を実装しているため true を返す" },
  "戻り値": { "aware": "true" }
}
*/
bool GradientBoostingEngine::history_aware() const {
    return true;
}

/*
{
  "責務": { "search": "履歴つきの探索要求を処理する。千日手判定に実対局の履歴を使う" },
  "引数": { "request": "局面・上限・履歴。履歴の末尾は局面と一致すること" },
  "戻り値": { "result": "探索結果" },
  "エラー": { "std::invalid_argument": "履歴が空、または末尾が局面と一致しない" }
}
*/
SearchResult GradientBoostingEngine::search(const SearchRequest& request) {
    return search_with_history(request.position, request.limits, request.history.positions);
}

/*
{
  "責務": { "request_cancel": "実行中または次の探索へ中断を要求する" },
  "副作用": { "cancel_": "true になる。clear_cancel を呼ぶまで探索は打ち切られる" }
}
*/
void GradientBoostingEngine::request_cancel() noexcept {
    cancel_.store(true, std::memory_order_relaxed);
}

/*
{
  "責務": { "clear_cancel": "中断要求を取り消す" },
  "副作用": { "cancel_": "false になる" }
}
*/
void GradientBoostingEngine::clear_cancel() noexcept {
    cancel_.store(false, std::memory_order_relaxed);
}

/*
{
  "責務": { "cancel_requested": "中断要求が立っているかを返す" },
  "戻り値": { "requested": "旗が立っていれば true" }
}
*/
bool GradientBoostingEngine::cancel_requested() const noexcept {
    return cancel_.load(std::memory_order_relaxed);
}

/*
{
  "責務": { "model": "固定モデルを読み取り専用で返す" },
  "戻り値": { "model": "固定モデルへの参照" }
}
*/
const GradientBoostingModel& GradientBoostingEngine::model() const noexcept {
    return model_;
}

/*
{
  "責務": { "search_with_history": "履歴を受け取る探索本体。合法後継を1手ずつ評価し、根視点の値が最大の手を選ぶ" },
  "処理": [
    "終端なら停止理由 terminal を書いて返す。合法手が無ければ no_legal_moves",
    "合法手の先頭を fallback として確保する",
    "各後継の前に中断旗・node 上限・時間上限を確かめる",
    "後継の終端・千日手は Core の判定、それ以外はモデルの予測を根視点へ写す",
    "評価した手のうち根視点の値が最大のもの（同点は先の手）を返す"
  ],
  "引数": {
    "position": "探索対象の局面",
    "limits": "探索の上限",
    "history": "局面履歴。末尾は position"
  },
  "戻り値": { "result": "探索結果。info に停止理由を書く" },
  "エラー": { "std::invalid_argument": "履歴が空、または末尾が position と一致しない" }
}
*/
SearchResult GradientBoostingEngine::search_with_history(const Position& position, const SearchLimits& limits,
                                                         std::span<const Position> history) {
    if (history.empty() || !detail::same_position(history.back(), position)) {
        throw std::invalid_argument("search request history must end at the searched position");
    }
    const auto started = std::chrono::steady_clock::now();
    SearchResult result;
    const TerminalPositionResult root_terminal = adjudicate_terminal_position(position);
    if (root_terminal.status != TerminalPositionStatus::Ongoing) {
        result.info = "pure_gradient_boosting stop=terminal";
        return result;
    }
    const std::vector<Move> moves = generate_legal_moves(position);
    if (moves.empty()) {
        result.info = "pure_gradient_boosting stop=no_legal_moves";
        return result;
    }
    // 時間切れや中断の時も合法手を返せるよう、先頭の合法手を最初に確保する
    result.best_move = moves.front();
    const std::uint64_t node_limit = limits.node_limit.value_or(config_.default_node_limit);
    const Color root = position.side_to_move();
    // 千日手判定用の履歴。後継を末尾へ足して判定し、すぐ戻す
    std::vector<Position> working(history.begin(), history.end());

    std::string stop = "complete";
    std::size_t evaluated = 0;
    bool have_best = false;
    double best_value = 0.0;
    for (std::size_t index = 0; index < moves.size(); ++index) {
        if (cancel_.load(std::memory_order_relaxed)) {
            stop = "cancel";
            break;
        }
        if (evaluated >= node_limit) {
            stop = "node_limit";
            break;
        }
        if (elapsed_over(started, limits.time_limit)) {
            stop = "time_limit";
            break;
        }
        const Position successor = position.after_move(moves[index]);
        double value = 0.5;
        // 後継の終端を Core で判定する
        const TerminalPositionResult terminal = adjudicate_terminal_position(successor);
        if (terminal.status != TerminalPositionStatus::Ongoing) {
            value = terminal_value_for(terminal, root);
        } else {
            working.push_back(successor);
            std::optional<double> repeated;
            if (working.size() >= kRepetitionMinHistory) {
                const RepetitionResult repetition = adjudicate_repetition(working);
                repeated = repetition_value_for(repetition.status, root);
            }
            working.pop_back();
            if (repeated) {
                value = *repeated;
            } else {
                value = root_value_of_successor(model_.predict(extract_features(successor)));
            }
        }
        ++evaluated;
        // 同点は先に評価した手を残す（既定の順序を保つ）
        if (!have_best || value > best_value) {
            have_best = true;
            best_value = value;
            result.best_move = moves[index];
        }
    }
    result.nodes = evaluated;
    result.depth = 1;
    result.score_cp = have_best ? static_cast<std::int32_t>(std::lround((best_value - 0.5) * static_cast<double>(config_.score_scale_cp)))
                                : 0;
    result.info = "pure_gradient_boosting stop=" + stop + " evaluated=" + std::to_string(evaluated) +
                  " moves=" + std::to_string(moves.size()) + " trees=" + std::to_string(model_.trees.size());
    return result;
}

} // namespace kadoka::shogi::gbm
