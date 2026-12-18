#include "kadoka/ego_guitar/shogi_adapter.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <limits>
#include <stdexcept>

namespace kadoka::ego_guitar::shogi {
namespace {

using kadoka::shogi::Color;
using kadoka::shogi::Move;
using kadoka::shogi::PieceType;
using kadoka::shogi::Position;
using kadoka::shogi::TerminalPositionStatus;

// {
//   責務: [uniform01: 乱数器から (0,1) の一様値を作る（処理系に依存しない変換）],
//   処理: [1: 64ビット値の上位53ビットを使う] [2: 中央値を加えて0と1を避ける],
//   引数: [engine: 乱数器（更新される）],
//   戻り値: [value: (0,1) の一様値],
//   副作用: [engine を進める],
//   エラー: [なし]
// }
double uniform01(std::mt19937_64& engine) {
    const std::uint64_t bits = engine() >> 11;
    return (static_cast<double>(bits) + 0.5) * 0x1.0p-53;
}

// {
//   責務: [sample_softmax: 点数の softmax（温度1.0）に従って添字を1つ選ぶ],
//   処理: [1: 最大値を引いて指数を取る] [2: 累積の和で一様値を選ぶ],
//   引数: [scores: 点数（空でないこと）] [engine: 乱数器（進む）],
//   戻り値: [index: 選んだ添字],
//   副作用: [engine を進める],
//   エラー: [なし]
// }
std::size_t sample_softmax(const std::vector<double>& scores, std::mt19937_64& engine) {
    const double top = *std::max_element(scores.begin(), scores.end());
    double total = 0.0;
    std::vector<double> weights(scores.size());
    for (std::size_t i = 0; i < scores.size(); ++i) {
        weights[i] = std::exp(scores[i] - top);
        total += weights[i];
    }
    const double pick = uniform01(engine) * total;
    double acc = 0.0;
    for (std::size_t i = 0; i < weights.size(); ++i) {
        acc += weights[i];
        if (pick < acc)
            return i;
    }
    return weights.size() - 1;
}

// {
//   責務: [is_mate_for: 局面が指定側の勝ちの詰みかを返す],
//   処理: [1: 終局判定で詰みを確かめる] [2: 勝者が指定側なら true],
//   引数: [position: 局面（手番側が詰まされている想定）] [side: 勝ちを確かめる側],
//   戻り値: [mated: 指定側の勝ちの詰みなら true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool is_mate_for(const Position& position, Color side) {
    const auto status = kadoka::shogi::adjudicate_terminal_position(position);
    return status.status == TerminalPositionStatus::Checkmate && status.winner.has_value() && *status.winner == side;
}

} // namespace

// {
//   責務: [piece_value: 駒種の価値（歩=1）を返す],
//   処理: [1: 駒種ごとの既定値を返す（成駒は元の駒に近い値、玉は0）],
//   引数: [type: 駒種],
//   戻り値: [value: 駒の価値（歩=1の単位）],
//   副作用: [なし],
//   エラー: [なし]
// }
double piece_value(const PieceType type) {
    switch (type) {
    case PieceType::Pawn:
        return 1.0;
    case PieceType::Lance:
    case PieceType::Knight:
        return 3.0;
    case PieceType::Silver:
        return 5.0;
    case PieceType::Gold:
        return 6.0;
    case PieceType::Bishop:
        return 8.0;
    case PieceType::Rook:
        return 10.0;
    case PieceType::ProPawn:
    case PieceType::ProLance:
    case PieceType::ProKnight:
    case PieceType::ProSilver:
        return 6.0;
    case PieceType::Horse:
        return 10.0;
    case PieceType::Dragon:
        return 12.0;
    case PieceType::King:
    case PieceType::None:
        return 0.0;
    }
    return 0.0;
}

// {
//   責務: [material_balance: 指定した側の駒得（盤上の駒と持駒の価値の差）を返す],
//   処理: [1: 盤上の駒を両側で合計する] [2: 持駒を両側で合計する] [3: 指定側から見た差を返す],
//   引数: [position: 局面] [side: 視点の手番],
//   戻り値: [balance: 歩=1の単位の駒得（指定側が多いと正）],
//   副作用: [なし],
//   エラー: [なし]
// }
double material_balance(const Position& position, const Color side) {
    double mine = 0.0;
    double theirs = 0.0;
    for (const auto& piece : position.board()) {
        if (piece.empty())
            continue;
        const double value = piece_value(piece.type);
        if (piece.color == side)
            mine += value;
        else
            theirs += value;
    }
    // 持駒の順序は Pawn, Lance, Knight, Silver, Gold, Bishop, Rook。
    constexpr std::array<double, 7> hand_values{1.0, 3.0, 3.0, 5.0, 6.0, 8.0, 10.0};
    const auto& black = position.hands().black;
    const auto& white = position.hands().white;
    for (std::size_t i = 0; i < hand_values.size(); ++i) {
        const double black_value = hand_values[i] * static_cast<double>(black[i]);
        const double white_value = hand_values[i] * static_cast<double>(white[i]);
        if (side == Color::Black) {
            mine += black_value;
            theirs += white_value;
        } else {
            mine += white_value;
            theirs += black_value;
        }
    }
    return mine - theirs;
}

// {
//   責務: [position_value: 局面を指定側視点の評価値（-1以上1以下）にする],
//   処理: [1: 詰みなら勝者に +1、敗者に -1 を返す] [2: それ以外は駒得を10で割って -1〜1 に収める],
//   引数: [position: 局面] [side: 視点の手番],
//   戻り値: [value: 指定側視点の評価値],
//   副作用: [なし],
//   エラー: [なし]
// }
double position_value(const Position& position, const Color side) {
    const auto status = kadoka::shogi::adjudicate_terminal_position(position);
    if (status.status == TerminalPositionStatus::Checkmate && status.winner.has_value())
        return *status.winner == side ? 1.0 : -1.0;
    return std::clamp(material_balance(position, side) / 10.0, -1.0, 1.0);
}

// {
//   責務: [root_children: 局面の合法手と各子局面、駒得の softmax による事前確率を作る],
//   処理: [1: 合法手を生成する] [2: 各手を指した後の局面を作る] [3: 手番側の駒得の softmax（温度1.0）で事前確率を作る],
//   引数: [root: 根の局面],
//   戻り値: [children: 根の合法手の情報],
//   副作用: [なし],
//   エラー: [不正な局面は engine の例外をそのまま送出する]
// }
RootChildren root_children(const Position& root) {
    RootChildren result;
    result.moves = kadoka::shogi::generate_legal_moves(root);
    const Color side = root.side_to_move();
    std::vector<double> scores;
    scores.reserve(result.moves.size());
    for (const Move& move : result.moves) {
        result.children.push_back(root.after_move(move));
        scores.push_back(material_balance(result.children.back(), side));
    }
    if (scores.empty())
        return result;
    const double top = *std::max_element(scores.begin(), scores.end());
    double total = 0.0;
    result.priors.reserve(scores.size());
    for (const double score : scores) {
        result.priors.push_back(std::exp(score - top));
        total += result.priors.back();
    }
    for (double& prior : result.priors)
        prior /= total;
    return result;
}

// {
//   責務: [find_mate_in_one: 根の手番側が1手で詰ませられる手の添字を探す],
//   処理: [1: 各子局面が手番側の勝ちの詰みかを調べる] [2: 最初に見つかった添字を返す],
//   引数: [children: 根の合法手の情報] [root_side: 根の手番],
//   戻り値: [index: 詰みの手の添字（無ければ空）],
//   副作用: [なし],
//   エラー: [なし]
// }
std::optional<std::size_t> find_mate_in_one(const RootChildren& children, const Color root_side) {
    for (std::size_t i = 0; i < children.children.size(); ++i) {
        if (is_mate_for(children.children[i], root_side))
            return i;
    }
    return std::nullopt;
}

// {
//   責務: [tactical_candidates: 戦術救済に入れる手（詰み1手と駒取り）の添字を集める],
//   処理: [1: 詰み1手を先頭に入れる] [2: 行き先に相手の駒がある手（駒取り）を重複なしで加える],
//   引数: [root: 根の局面] [children: 根の合法手の情報],
//   戻り値: [indices: 強制候補の添字（重複なし、詰みを先頭）],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<std::size_t> tactical_candidates(const Position& root, const RootChildren& children) {
    std::vector<std::size_t> indices;
    const Color side = root.side_to_move();
    if (const auto mate = find_mate_in_one(children, side))
        indices.push_back(*mate);
    for (std::size_t i = 0; i < children.moves.size(); ++i) {
        const auto& target = root.at(children.moves[i].to);
        const bool capture = !target.empty() && target.color != side;
        if (!capture)
            continue;
        if (std::find(indices.begin(), indices.end(), i) == indices.end())
            indices.push_back(i);
    }
    return indices;
}

// {
//   責務: [teacher_best_index: 深さ2（自手と相手の応手）の全幅 minimax で最善手の添字を求める（評価の正解の代わり）],
//   処理: [1: 各手について相手の全応手の最悪値（相手は最小化）を求める] [2: 詰みを見つけたら即座にその手を選ぶ] [3: 同点は添字の小さい方],
//   引数: [root: 根の局面] [children: 根の合法手の情報],
//   戻り値: [index: 最善手の添字（合法手が無ければ空）],
//   副作用: [なし],
//   エラー: [なし]
// }
std::optional<std::size_t> teacher_best_index(const Position& root, const RootChildren& children) {
    if (children.children.empty())
        return std::nullopt;
    const Color side = root.side_to_move();
    std::optional<std::size_t> best;
    double best_value = -std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < children.children.size(); ++i) {
        const Position& child = children.children[i];
        if (is_mate_for(child, side))
            return i;
        const auto replies = kadoka::shogi::generate_legal_moves(child);
        double value = position_value(child, side);
        if (!replies.empty()) {
            value = std::numeric_limits<double>::infinity();
            for (const Move& reply : replies)
                value = std::min(value, position_value(child.after_move(reply), side));
        }
        if (!best.has_value() || value > best_value) {
            best = i;
            best_value = value;
        }
    }
    return best;
}

// {
//   責務: [sampled_child_value: 根の合法手1つを指した後、相手の応手を駒得の softmax でサンプルして評価する（確率的な1回のシミュレーション）],
//   処理: [1: 子局面が終局ならその評価を返す] [2: 相手の応手を駒得の softmax（温度1.0）で1つ選ぶ] [3: 応手の後の局面を根の手番側視点で評価する],
//   引数: [children: 根の合法手の情報] [index: 根の合法手の添字] [root_side: 根の手番] [rng: 乱数器（進む）],
//   戻り値: [value: 根の手番側視点の評価値（-1〜1）],
//   副作用: [rng を進める],
//   エラー: [index が範囲外なら std::out_of_range]
// }
double sampled_child_value(const RootChildren& children, const std::size_t index, const Color root_side,
                           std::mt19937_64& rng) {
    const Position& child = children.children.at(index);
    const auto status = kadoka::shogi::adjudicate_terminal_position(child);
    if (status.status != TerminalPositionStatus::Ongoing)
        return position_value(child, root_side);
    const auto replies = kadoka::shogi::generate_legal_moves(child);
    if (replies.empty())
        return position_value(child, root_side);
    const Color opponent = child.side_to_move();
    std::vector<double> scores;
    scores.reserve(replies.size());
    for (const Move& reply : replies)
        scores.push_back(material_balance(child.after_move(reply), opponent));
    const std::size_t chosen = sample_softmax(scores, rng);
    return position_value(child.after_move(replies[chosen]), root_side);
}

// {
//   責務: [move_features: 根の合法手1つの特徴量を作る（学習の入力と、学習済み事前確率の入力に使う）],
//   処理: [1: 駒得の増分を作る] [2: 駒取り・打ち・成りを見る] [3: 詰みかを見る] [4: 前進量を作る],
//   引数: [root: 根の局面] [children: 根の合法手の情報] [index: 根の合法手の添字],
//   戻り値: [features: 特徴量],
//   副作用: [なし],
//   エラー: [index が範囲外なら std::out_of_range]
// }
MoveFeatures move_features(const Position& root, const RootChildren& children, const std::size_t index) {
    const Move& move = children.moves.at(index);
    const Position& child = children.children.at(index);
    const Color side = root.side_to_move();
    MoveFeatures features{};
    features[0] = (material_balance(child, side) - material_balance(root, side)) / 10.0;
    const auto& target = root.at(move.to);
    features[1] = (!target.empty() && target.color != side) ? 1.0 : 0.0;
    features[2] = move.is_drop() ? 1.0 : 0.0;
    features[3] = move.promote ? 1.0 : 0.0;
    features[4] = is_mate_for(child, side) ? 1.0 : 0.0;
    if (move.from.has_value()) {
        const double advance = side == Color::Black
                                   ? static_cast<double>(move.from->rank) - static_cast<double>(move.to.rank)
                                   : static_cast<double>(move.to.rank) - static_cast<double>(move.from->rank);
        features[5] = advance / 8.0;
    }
    return features;
}

// {
//   責務: [softmax_priors: 点数の softmax（温度1.0）を事前確率にする（合計は1）],
//   処理: [1: 最大値を引いて指数を取る] [2: 合計で割る],
//   引数: [scores: 点数（空可）],
//   戻り値: [priors: 事前確率（scores と同じ長さ）],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<double> softmax_priors(const std::vector<double>& scores) {
    std::vector<double> priors;
    if (scores.empty())
        return priors;
    const double top = *std::max_element(scores.begin(), scores.end());
    double total = 0.0;
    priors.reserve(scores.size());
    for (const double score : scores) {
        priors.push_back(std::exp(score - top));
        total += priors.back();
    }
    for (double& prior : priors)
        prior /= total;
    return priors;
}

// {
//   責務: [load_linear_prior: 学習済み重みのテキストファイル（version / features / weight / fingerprint 行）を読み、版と特徴量数を検証する],
//   処理: [1: 行を読み、version が v1 か確かめる] [2: features が特徴量数と一致するか確かめる] [3: 全特徴量の weight が揃うか確かめる] [4: fingerprint を取り出す],
//   引数: [path: 重みファイルのパス],
//   戻り値: [checkpoint: 読み込んだチェックポイント],
//   副作用: [ファイルを読む],
//   エラー: [読めない・版違い・特徴量数違い・欠けた行・未知の行は std::runtime_error]
// }
LinearPriorCheckpoint load_linear_prior(const std::string& path) {
    std::ifstream in(path);
    if (!in)
        throw std::runtime_error("cannot open checkpoint: " + path);
    LinearPriorCheckpoint checkpoint;
    std::array<bool, kMoveFeatureCount> seen{};
    bool features_ok = false;
    std::string key;
    while (in >> key) {
        if (key == "version") {
            in >> checkpoint.version;
        } else if (key == "features") {
            std::size_t count = 0;
            in >> count;
            features_ok = count == kMoveFeatureCount;
        } else if (key == "weight") {
            std::size_t index = 0;
            double value = 0.0;
            in >> index >> value;
            if (index >= kMoveFeatureCount)
                throw std::runtime_error("checkpoint weight index is out of range");
            checkpoint.weights[index] = value;
            seen[index] = true;
        } else if (key == "fingerprint") {
            in >> checkpoint.fingerprint;
        } else {
            throw std::runtime_error("unknown checkpoint key: " + key);
        }
    }
    if (checkpoint.version != "v1")
        throw std::runtime_error("unsupported checkpoint version: " + checkpoint.version);
    if (!features_ok)
        throw std::runtime_error("checkpoint feature count does not match");
    for (const bool ok : seen) {
        if (!ok)
            throw std::runtime_error("checkpoint is missing a weight");
    }
    return checkpoint;
}

// {
//   責務: [linear_prior_priors: 学習済み重みで根の合法手の事前確率（線形 softmax）を作る],
//   処理: [1: 各合法手の特徴量と重みの内積を点数にする] [2: softmax_priors で事前確率にする],
//   引数: [root: 根の局面] [children: 根の合法手の情報] [weights: 特徴量ごとの重み],
//   戻り値: [priors: 根の合法手ごとの事前確率（合計1）],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<double> linear_prior_priors(const Position& root, const RootChildren& children,
                                        const std::array<double, kMoveFeatureCount>& weights) {
    std::vector<double> scores;
    scores.reserve(children.moves.size());
    for (std::size_t i = 0; i < children.moves.size(); ++i) {
        const MoveFeatures features = move_features(root, children, i);
        double score = 0.0;
        for (std::size_t k = 0; k < kMoveFeatureCount; ++k)
            score += weights[k] * features[k];
        scores.push_back(score);
    }
    return softmax_priors(scores);
}

// {
//   責務: [build_corpus: 固定 seed の自己対局から、実局面（合法手生成の結果）を集める],
//   処理: [1: 平手から、駒得の softmax で手を選んで進める] [2: 手数が min_ply 以上 max_ply 以下で stride ごとに局面を集める] [3: 終局・上限で打ち切り、局面数に届くまで別の対局を続ける],
//   引数: [seed: 乱数seed] [count: 集める局面数の上限] [min_ply: 集め始める手数] [max_ply: 集める最大の手数] [stride: 集める間隔（手数）],
//   戻り値: [positions: 集めた局面（終局していない局面のみ）],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<Position> build_corpus(const std::uint64_t seed, const std::size_t count, const std::uint32_t min_ply,
                                   const std::uint32_t max_ply, const std::uint32_t stride) {
    std::mt19937_64 rng(seed);
    std::vector<Position> positions;
    const std::uint32_t step = std::max<std::uint32_t>(1, stride);
    // 局面数に届かない時は対局を打ち切って次の対局へ進む（上限は無限ループ防止の安全策）。
    constexpr std::size_t kMaxGames = 100000;
    for (std::size_t game = 0; game < kMaxGames && positions.size() < count; ++game) {
        Position position = Position::startpos();
        while (position.ply() <= max_ply && positions.size() < count) {
            if (kadoka::shogi::adjudicate_terminal_position(position).status != TerminalPositionStatus::Ongoing)
                break;
            const auto moves = kadoka::shogi::generate_legal_moves(position);
            if (moves.empty())
                break;
            const std::uint32_t ply = position.ply();
            if (ply >= min_ply && (ply - min_ply) % step == 0)
                positions.push_back(position);
            const Color side = position.side_to_move();
            std::vector<double> scores;
            scores.reserve(moves.size());
            for (const Move& move : moves)
                scores.push_back(material_balance(position.after_move(move), side));
            position = position.after_move(moves[sample_softmax(scores, rng)]);
        }
    }
    return positions;
}

} // namespace kadoka::ego_guitar::shogi
