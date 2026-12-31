#include "kadoka/user_model_e2e/linear_model_engine.hpp"

#include "kadoka/movegen.hpp"

#include <limits>
#include <stdexcept>
#include <utility>

namespace kadoka::user_model_e2e {

namespace {

// {
//   責務: [normalize_coordinate: 筋または段（1から9）を0から1の値にする],
//   引数: [value: 筋または段（1から9）],
//   戻り値: [normalized: 0から1の値]
// }
double normalize_coordinate(const std::uint8_t value) {
    return static_cast<double>(value) / 9.0;
}

} // namespace

// {
//   責務: [move_features: 局面で指し手を6個の数値特徴量にする],
//   処理: [1: 打ちかどうか・成りかどうかを0か1にする] [2: 移動先・移動元の筋と段を0から1へ正規化する（打ちは移動元を0にする）],
//   引数: [position: 指し手が指される局面（現時点では特徴量の計算に使わない）] [move: 対象の指し手],
//   戻り値: [features: kMoveFeatureCount個の特徴量]
// }
std::vector<double> move_features(const Position& position, const Move& move) {
    static_cast<void>(position);
    // 1. 指し手の種類を0か1で表す。
    std::vector<double> features(kMoveFeatureCount, 0.0);
    features[0] = move.is_drop() ? 1.0 : 0.0;
    features[1] = move.promote ? 1.0 : 0.0;
    // 2. 移動先の筋と段を正規化する。
    features[2] = normalize_coordinate(move.to.file);
    features[3] = normalize_coordinate(move.to.rank);
    // 3. 移動元は打ちでは0のままにする。
    if (move.from.has_value()) {
        features[4] = normalize_coordinate(move.from->file);
        features[5] = normalize_coordinate(move.from->rank);
    }
    return features;
}

// {
//   責務: [LinearModelEngine: 学習済みの重みで採点するEngineを作る],
//   処理: [1: 重みの個数が特徴量数と一致することを確かめる] [2: 重みとバイアスを保存する],
//   引数: [weights: 学習済みの重み] [bias: 学習済みのバイアス] [name: 表示名],
//   戻り値: [engine: 指し手を選べるEngine],
//   エラー: [std::invalid_argument: 重みの個数が特徴量数と違う場合]
// }
LinearModelEngine::LinearModelEngine(std::vector<double> weights, const double bias, std::string name)
    : weights_(std::move(weights)), bias_(bias), name_(std::move(name)) {
    // 1. 重みの個数を確かめる。
    if (weights_.size() != kMoveFeatureCount) {
        throw std::invalid_argument("linear model weight count must match move feature count");
    }
}

// {
//   責務: [name: Engineの表示名を返す],
//   戻り値: [name: 表示名]
// }
std::string LinearModelEngine::name() const {
    return name_;
}

// {
//   責務: [search: 合法手の中で採点が最も高い手を返す],
//   処理: [1: 合法手を列挙する] [2: 採点して最高点の手を選ぶ] [3: 結果に手と点数を入れる],
//   引数: [position: 現在の局面] [limits: 探索上限（この評価では使わない）],
//   戻り値: [result: 選んだ手と点数],
//   副作用: [なし]
// }
SearchResult LinearModelEngine::search(const Position& position, const SearchLimits& limits) {
    static_cast<void>(limits);
    // 1. 合法手を列挙する。合法手が無ければ空の結果を返す。
    const std::vector<Move> moves = generate_legal_moves(position);
    SearchResult result;
    if (moves.empty()) {
        return result;
    }

    // 2. 最高点の手を選ぶ。同点は先に列挙された手を優先する。
    double best_score = -std::numeric_limits<double>::infinity();
    std::size_t best_index = 0;
    for (std::size_t index = 0; index < moves.size(); ++index) {
        const double value = score(position, moves[index]);
        if (value > best_score) {
            best_score = value;
            best_index = index;
        }
    }

    // 3. 結果に手と点数を入れる。
    result.best_move = moves[best_index];
    result.score_cp = static_cast<std::int32_t>(best_score * 100.0);
    result.nodes = moves.size();
    result.depth = 1;
    result.info = "user-linear-model";
    return result;
}

// {
//   責務: [score: 指し手1つの採点値を計算する],
//   引数: [position: 局面] [move: 指し手],
//   戻り値: [score: 内積とバイアスの和]
// }
double LinearModelEngine::score(const Position& position, const Move& move) const {
    const std::vector<double> features = move_features(position, move);
    double total = bias_;
    for (std::size_t index = 0; index < features.size(); ++index) {
        total += weights_[index] * features[index];
    }
    return total;
}

// {
//   責務: [name: Engineの表示名を返す],
//   戻り値: [name: 表示名]
// }
std::string FirstLegalEngine::name() const {
    return "reference-first-legal";
}

// {
//   責務: [search: 合法手の先頭を返す],
//   処理: [1: 合法手を列挙する] [2: 先頭の手を結果に入れる],
//   引数: [position: 現在の局面] [limits: 探索上限（使わない）],
//   戻り値: [result: 先頭の合法手],
//   副作用: [なし]
// }
SearchResult FirstLegalEngine::search(const Position& position, const SearchLimits& limits) {
    static_cast<void>(limits);
    // 1. 合法手を列挙する。
    const std::vector<Move> moves = generate_legal_moves(position);
    SearchResult result;
    // 2. 合法手があれば先頭を選ぶ。
    if (!moves.empty()) {
        result.best_move = moves.front();
        result.nodes = moves.size();
        result.depth = 1;
        result.info = "reference-first-legal";
    }
    return result;
}

// {
//   責務: [illegal_opening_move: 初期局面で歩を2マス進める不正手を返す],
//   戻り値: [move: 不正手]
// }
Move IllegalFirstEngine::illegal_opening_move() {
    return Move{shogi::Square{7, 7}, shogi::Square{7, 5}, shogi::PieceType::None, false};
}

// {
//   責務: [IllegalFirstEngine: 委ね先のEngineを保持する],
//   引数: [inner: 委ね先のEngine],
//   戻り値: [engine: 初回だけ不正手を返すEngine]
// }
IllegalFirstEngine::IllegalFirstEngine(Engine& inner) : inner_(inner) {}

// {
//   責務: [name: Engineの表示名を返す],
//   戻り値: [name: 表示名]
// }
std::string IllegalFirstEngine::name() const {
    return "illegal-first-user-model";
}

// {
//   責務: [search: 初回は不正手、以降は内側のEngineの結果を返す],
//   引数: [position: 現在の局面] [limits: 探索上限],
//   戻り値: [result: 探索結果],
//   副作用: [calls_ を増やす]
// }
SearchResult IllegalFirstEngine::search(const Position& position, const SearchLimits& limits) {
    // 1. 探索回数を数え、初回だけ不正手を返す。
    if (++calls_ == 1) {
        SearchResult result;
        result.best_move = illegal_opening_move();
        result.info = "illegal-first";
        return result;
    }
    // 2. 以降は内側のEngineに委ねる。
    return inner_.search(position, limits);
}

} // namespace kadoka::user_model_e2e
