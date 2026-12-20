#include "kadoka/svm/svm_model.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

namespace kadoka::svm {

namespace {

// 標準偏差がこれ未満の列は定数列とみなし、尺度を 1.0 にする
constexpr double kConstantColumnThreshold = 1e-12;

// 双対変数の絶対値がこれ未満なら非零とみなさない（サポートベクターに数えない）
constexpr double kNonZeroThreshold = 1e-12;

// {
//   責務: [SplitMix64: 移植性のある決定的な乱数を作る（標準ライブラリの分布に依存しない）],
//   フィールド: [state_: 内部状態]
// }
class SplitMix64 {
  public:
    // {
    //   責務: [SplitMix64: seed から乱数列を始める],
    //   引数: [seed: 乱数の seed],
    //   戻り値: [rng: 乱数生成器],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    explicit SplitMix64(std::uint64_t seed) : state_(seed) {}

    // {
    //   責務: [next: 次の64ビットの乱数を返す],
    //   処理: [1: 状態を進める] [2: 混ぜて返す],
    //   戻り値: [value: 乱数],
    //   副作用: [内部状態を進める],
    //   エラー: [なし]
    // }
    std::uint64_t next() {
        state_ += 0x9E3779B97F4A7C15ULL;
        std::uint64_t z = state_;
        z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31U);
    }

  private:
    std::uint64_t state_;
};

// {
//   責務: [soft_threshold: 値を0へ epsilon だけ寄せる軟閾値関数],
//   処理: [1: |value| が epsilon 以下なら0] [2: それ以外は符号を保って epsilon を引く],
//   引数: [value: 入力値] [epsilon: 不感帯の幅],
//   戻り値: [result: 軟閾値の結果],
//   副作用: [なし],
//   エラー: [なし]
// }
double soft_threshold(double value, double epsilon) {
    if (value > epsilon) {
        return value - epsilon;
    }
    if (value < -epsilon) {
        return value + epsilon;
    }
    return 0.0;
}

// {
//   責務: [rbf_kernel: 2つの標準化済み特徴量のRBFカーネル値を求める],
//   処理: [1: 差の二乗和を求める] [2: exp(-gamma * 二乗和) を返す],
//   引数: [lhs: 一方の特徴量] [rhs: もう一方の特徴量] [gamma: 幅],
//   戻り値: [value: カーネル値（0から1）],
//   副作用: [なし],
//   エラー: [なし]
// }
double rbf_kernel(const std::vector<double>& lhs, const std::vector<double>& rhs, double gamma) {
    double squared = 0.0;
    for (std::size_t index = 0; index < lhs.size(); ++index) {
        const double diff = lhs[index] - rhs[index];
        squared += diff * diff;
    }
    return std::exp(-gamma * squared);
}

// {
//   責務: [linear_kernel: 2つの標準化済み特徴量の内積を求める],
//   処理: [1: 成分ごとの積を足す],
//   引数: [lhs: 一方の特徴量] [rhs: もう一方の特徴量],
//   戻り値: [value: 内積],
//   副作用: [なし],
//   エラー: [なし]
// }
double linear_kernel(const std::vector<double>& lhs, const std::vector<double>& rhs) {
    double total = 0.0;
    for (std::size_t index = 0; index < lhs.size(); ++index) {
        total += lhs[index] * rhs[index];
    }
    return total;
}

// {
//   責務: [kernel_value: カーネルの種類に応じてカーネル値を求める],
//   処理: [1: Linear なら内積] [2: Rbf なら RBF カーネル値],
//   引数: [kernel: カーネルの種類] [gamma: RBF の幅] [lhs: 一方] [rhs: もう一方],
//   戻り値: [value: カーネル値],
//   副作用: [なし],
//   エラー: [なし]
// }
double kernel_value(SvmKernel kernel, double gamma, const std::vector<double>& lhs, const std::vector<double>& rhs) {
    if (kernel == SvmKernel::Rbf) {
        return rbf_kernel(lhs, rhs, gamma);
    }
    return linear_kernel(lhs, rhs);
}

// {
//   責務: [piece_slot: 駒種を基本駒の添字（歩0から飛6）にする。対象外は -1],
//   処理: [1: 歩から飛までを0から6にする] [2: それ以外は -1],
//   引数: [type: 駒種],
//   戻り値: [slot: 添字または -1],
//   副作用: [なし],
//   エラー: [なし]
// }
int piece_slot(shogi::PieceType type) {
    switch (type) {
    case shogi::PieceType::Pawn:
        return 0;
    case shogi::PieceType::Lance:
        return 1;
    case shogi::PieceType::Knight:
        return 2;
    case shogi::PieceType::Silver:
        return 3;
    case shogi::PieceType::Gold:
        return 4;
    case shogi::PieceType::Bishop:
        return 5;
    case shogi::PieceType::Rook:
        return 6;
    default:
        return -1;
    }
}

// {
//   責務: [promoted_slot: 成駒の種類を添字（と金0から龍5）にする。対象外は -1],
//   処理: [1: と金から龍までを0から5にする] [2: それ以外は -1],
//   引数: [type: 駒種],
//   戻り値: [slot: 添字または -1],
//   副作用: [なし],
//   エラー: [なし]
// }
int promoted_slot(shogi::PieceType type) {
    switch (type) {
    case shogi::PieceType::ProPawn:
        return 0;
    case shogi::PieceType::ProLance:
        return 1;
    case shogi::PieceType::ProKnight:
        return 2;
    case shogi::PieceType::ProSilver:
        return 3;
    case shogi::PieceType::Horse:
        return 4;
    case shogi::PieceType::Dragon:
        return 5;
    default:
        return -1;
    }
}

// {
//   責務: [validate_rows: 訓練データの次元と個数を確かめる],
//   処理: [1: 行が空でないか確かめる] [2: 各行の次元が kSvmFeatureCount と一致するか確かめる] [3: 教師値と対局IDの個数を確かめる],
//   引数: [rows: 訓練データ],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 空、次元の不一致、個数の不一致]
// }
void validate_rows(const SvrDataset& rows) {
    if (rows.features.empty()) {
        throw std::invalid_argument("svr training rows must not be empty");
    }
    if (rows.targets_cp.size() != rows.features.size() || rows.game_ids.size() != rows.features.size()) {
        throw std::invalid_argument("svr dataset columns must have the same length");
    }
    for (const auto& row : rows.features) {
        if (row.size() != kSvmFeatureCount) {
            throw std::invalid_argument("svr feature row must have kSvmFeatureCount values");
        }
    }
}

// {
//   責務: [fit_standardizer: 訓練データだけで特徴量の平均と尺度を求める],
//   処理: [1: 列ごとの平均を求める] [2: 列ごとの標準偏差を求める] [3: 定数列の尺度を 1.0 にする],
//   引数: [rows: 訓練データ] [mean: 平均の出力先] [scale: 尺度の出力先],
//   戻り値: [なし],
//   副作用: [mean と scale を書き換える],
//   エラー: [なし]
// }
void fit_standardizer(const SvrDataset& rows, std::vector<double>& mean, std::vector<double>& scale) {
    const auto count = static_cast<double>(rows.features.size());
    mean.assign(kSvmFeatureCount, 0.0);
    scale.assign(kSvmFeatureCount, 1.0);
    for (const auto& row : rows.features) {
        for (std::size_t column = 0; column < kSvmFeatureCount; ++column) {
            mean[column] += row[column] / count;
        }
    }
    std::vector<double> variance(kSvmFeatureCount, 0.0);
    for (const auto& row : rows.features) {
        for (std::size_t column = 0; column < kSvmFeatureCount; ++column) {
            const double diff = row[column] - mean[column];
            variance[column] += diff * diff / count;
        }
    }
    for (std::size_t column = 0; column < kSvmFeatureCount; ++column) {
        const double deviation = std::sqrt(variance[column]);
        scale[column] = deviation < kConstantColumnThreshold ? 1.0 : deviation;
    }
}

// {
//   責務: [standardize: 生の特徴量を学習時の平均と尺度で標準化する],
//   処理: [1: 列ごとに平均を引く] [2: 尺度で割る],
//   引数: [raw: 生の特徴量] [mean: 平均] [scale: 尺度],
//   戻り値: [standardized: 標準化した特徴量],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<double> standardize(const std::vector<double>& raw, const std::vector<double>& mean,
                                const std::vector<double>& scale) {
    std::vector<double> out(kSvmFeatureCount, 0.0);
    for (std::size_t column = 0; column < kSvmFeatureCount; ++column) {
        out[column] = (raw[column] - mean[column]) / scale[column];
    }
    return out;
}

} // namespace

// {
//   責務: [board_features: 局面を手番側の視点の固定特徴量（44次元）にする],
//   処理: [1: 盤上の基本駒の枚数を手番側・相手側に分けて数える] [2: 持ち駒を手番側・相手側に分けて数える] [3: 成駒を手番側・相手側に分けて数える] [4: 玉の筋と段を手番側・相手側の順に入れる],
//   引数: [position: 特徴量を作る局面（変更しない）],
//   戻り値: [features: kSvmFeatureCount 個の数値。並びは 0-6 盤上の手番側, 7-13 盤上の相手側, 14-20 持ち駒の手番側, 21-27 持ち駒の相手側, 28-33 成駒の手番側, 34-39 成駒の相手側, 40-41 手番側の玉の筋・段, 42-43 相手側の玉の筋・段],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<double> board_features(const shogi::Position& position) {
    std::vector<double> features(kSvmFeatureCount, 0.0);
    const shogi::Color own = position.side_to_move();
    const shogi::Color opp = shogi::opposite(own);
    // 玉の位置は盤を走査しながら記録する（無ければ 0 のまま）
    double own_king_file = 0.0;
    double own_king_rank = 0.0;
    double opp_king_file = 0.0;
    double opp_king_rank = 0.0;

    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const shogi::Piece& piece = position.at(shogi::Square{file, rank});
            if (piece.empty()) {
                continue;
            }
            const bool is_own = piece.color == own;
            if (piece.type == shogi::PieceType::King) {
                if (is_own) {
                    own_king_file = file;
                    own_king_rank = rank;
                } else {
                    opp_king_file = file;
                    opp_king_rank = rank;
                }
                continue;
            }
            const int base = piece_slot(piece.type);
            if (base >= 0) {
                features[static_cast<std::size_t>((is_own ? 0 : 7) + base)] += 1.0;
                continue;
            }
            const int promoted = promoted_slot(piece.type);
            if (promoted >= 0) {
                features[static_cast<std::size_t>((is_own ? 28 : 34) + promoted)] += 1.0;
            }
        }
    }

    // 持ち駒は基本駒の7種を、手番側・相手側に分けて数える
    const shogi::PieceType hand_types[7] = {shogi::PieceType::Pawn,   shogi::PieceType::Lance, shogi::PieceType::Knight,
                                            shogi::PieceType::Silver, shogi::PieceType::Gold,  shogi::PieceType::Bishop,
                                            shogi::PieceType::Rook};
    for (std::size_t slot = 0; slot < 7; ++slot) {
        features[14 + slot] = static_cast<double>(position.hand_count(own, hand_types[slot]));
        features[21 + slot] = static_cast<double>(position.hand_count(opp, hand_types[slot]));
    }

    features[40] = own_king_file;
    features[41] = own_king_rank;
    features[42] = opp_king_file;
    features[43] = opp_king_rank;
    return features;
}

// {
//   責務: [predict_value_cp: 生の特徴量から手番側の評価値（cp）を推論する],
//   処理: [1: 次元を確かめる] [2: 標準化する] [3: カーネル和（線形は重みとの内積）とバイアスを足す] [4: 尺度を掛けて cp に戻す],
//   引数: [model: 学習済みモデル] [raw_features: board_features の出力],
//   戻り値: [value_cp: 手番側の評価値（cp）],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 特徴量の個数が違う、またはモデルの次元が合わない場合]
// }
double predict_value_cp(const SvmModel& model, const std::vector<double>& raw_features) {
    if (raw_features.size() != kSvmFeatureCount || model.feature_mean.size() != kSvmFeatureCount ||
        model.feature_scale.size() != kSvmFeatureCount) {
        throw std::invalid_argument("svm feature count must match kSvmFeatureCount");
    }
    const std::vector<double> input = standardize(raw_features, model.feature_mean, model.feature_scale);
    double value = model.bias;
    if (model.kernel == SvmKernel::Linear) {
        if (model.weights.size() != kSvmFeatureCount) {
            throw std::invalid_argument("linear svm weights must match kSvmFeatureCount");
        }
        value += linear_kernel(model.weights, input);
    } else {
        if (model.support_vectors.size() != model.coefficients.size()) {
            throw std::invalid_argument("rbf svm support vectors and coefficients must match");
        }
        for (std::size_t index = 0; index < model.support_vectors.size(); ++index) {
            value += model.coefficients[index] * rbf_kernel(model.support_vectors[index], input, model.gamma);
        }
    }
    return value * model.target_scale_cp;
}

// {
//   責務: [build_self_play_dataset: 固定 seed の合法手ランダム対局を自己生成し、局面ごとの特徴量と教師値を作る],
//   処理: [1: 対局ごとに対局IDから派生 seed を作る] [2: 開始局面から合法手を乱数で1つずつ選ぶ] [3: 合法手が無いか max_plies で対局を終える] [4: 各局面の特徴量と MaterialEvaluator の値を記録する],
//   引数: [config: 自己生成の設定],
//   戻り値: [dataset: 特徴量・教師値・対局ID],
//   副作用: [なし],
//   エラー: [なし]
// }
SvrDataset build_self_play_dataset(const SvmTrainConfig& config) {
    SvrDataset dataset;
    const alpha_beta::MaterialEvaluator evaluator;
    for (std::size_t game = 0; game < config.games; ++game) {
        SplitMix64 rng(config.seed ^ (0xD1B54A32D192ED03ULL * (static_cast<std::uint64_t>(game) + 1U)));
        shogi::Position position = shogi::Position::startpos();
        for (std::size_t ply = 0; ply < config.max_plies; ++ply) {
            const std::vector<shogi::Move> moves = shogi::generate_legal_moves(position);
            if (moves.empty()) {
                break;
            }
            dataset.features.push_back(board_features(position));
            dataset.targets_cp.push_back(static_cast<double>(evaluator.evaluate(position)));
            dataset.game_ids.push_back(game);
            position = position.after_move(moves[rng.next() % moves.size()]);
        }
    }
    return dataset;
}

// {
//   責務: [train_svr: 訓練データで標準化と SVR の双対座標降下を行い、固定モデルを作る],
//   処理: [1: 訓練データを検証する] [2: 平均と尺度を訓練データだけで求める] [3: カーネル行列（+1でバイアスを吸収）を作る] [4: 双対変数を座標降下で更新する（軟閾値と箱制約 C）] [5: 非零の変数をサポートベクターとして保存する] [6: 線形なら重みに畳み込む],
//   引数: [rows: 訓練データ] [options: SVR の学習設定] [target_scale_cp: 教師値の尺度],
//   戻り値: [result: 学習済みモデルと収束情報],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 行が空・次元不一致・C/epsilon/尺度が不正, std::runtime_error: サポートベクター数が上限を超える]
// }
SvrTrainResult train_svr(const SvrDataset& rows, const SvrOptions& options, double target_scale_cp) {
    validate_rows(rows);
    if (!(options.c > 0.0) || !(options.epsilon >= 0.0) || !(target_scale_cp > 0.0) || options.max_sweeps < 1) {
        throw std::invalid_argument("svr options must satisfy c>0, epsilon>=0, target_scale>0, max_sweeps>=1");
    }
    if (options.kernel == SvmKernel::Rbf && !(options.gamma > 0.0)) {
        throw std::invalid_argument("rbf gamma must be positive");
    }

    SvrTrainResult result;
    SvmModel& model = result.model;
    model.kernel = options.kernel;
    model.gamma = options.gamma;
    model.target_scale_cp = target_scale_cp;
    fit_standardizer(rows, model.feature_mean, model.feature_scale);

    const std::size_t n = rows.features.size();
    std::vector<std::vector<double>> x(n);
    std::vector<double> y(n, 0.0);
    for (std::size_t row = 0; row < n; ++row) {
        x[row] = standardize(rows.features[row], model.feature_mean, model.feature_scale);
        y[row] = rows.targets_cp[row] / target_scale_cp;
    }

    // カーネル行列に +1 を加えて定数項（バイアス）を吸収する。対角は必ず正になる
    std::vector<double> gram(n * n, 0.0);
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = i; j < n; ++j) {
            const double value = kernel_value(options.kernel, options.gamma, x[i], x[j]) + 1.0;
            gram[i * n + j] = value;
            gram[j * n + i] = value;
        }
    }

    // 座標降下: 各変数の1次元問題を閉じた形で解く（箱制約 [-C, C] への射影）
    std::vector<double> beta(n, 0.0);
    std::vector<double> fitted(n, 0.0); // fitted[j] = sum_k gram[j][k] * beta[k]
    for (int sweep = 0; sweep < options.max_sweeps; ++sweep) {
        double max_change = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            const double diagonal = gram[i * n + i];
            const double residual = fitted[i] - diagonal * beta[i] - y[i];
            double next = -soft_threshold(residual, options.epsilon) / diagonal;
            next = std::clamp(next, -options.c, options.c);
            const double delta = next - beta[i];
            if (delta != 0.0) {
                for (std::size_t j = 0; j < n; ++j) {
                    fitted[j] += gram[j * n + i] * delta;
                }
                beta[i] = next;
                max_change = std::max(max_change, std::abs(delta));
            }
        }
        result.sweeps = sweep + 1;
        if (max_change < options.tolerance) {
            result.converged = true;
            break;
        }
    }

    // 非零の双対変数だけを保存する。バイアスは双対変数の総和
    if (options.kernel == SvmKernel::Linear) {
        model.weights.assign(kSvmFeatureCount, 0.0);
    }
    for (std::size_t i = 0; i < n; ++i) {
        model.bias += beta[i];
        if (std::abs(beta[i]) < kNonZeroThreshold) {
            continue;
        }
        ++result.support_count;
        if (options.kernel == SvmKernel::Linear) {
            for (std::size_t column = 0; column < kSvmFeatureCount; ++column) {
                model.weights[column] += beta[i] * x[i][column];
            }
        } else {
            model.support_vectors.push_back(x[i]);
            model.coefficients.push_back(beta[i]);
        }
    }
    if (result.support_count > options.max_support_vectors) {
        throw std::runtime_error("svm support vector count exceeds max_support_vectors");
    }
    return result;
}

// {
//   責務: [train_svm_from_self_play: 自己生成データを対局単位で train/heldout に分け、訓練データで学習して heldout の誤差を測る],
//   処理: [1: 自己生成データを作る] [2: game_id が train_games 未満を訓練、残りを heldout に分ける] [3: 訓練データで train_svr を実行する] [4: heldout の平均絶対誤差（cp）を求める],
//   引数: [config: 自己生成と学習の設定],
//   戻り値: [report: 学習済みモデルと heldout の誤差],
//   副作用: [なし],
//   エラー: [std::invalid_argument: train_games が 1 未満または games を超える場合]
// }
SvmTrainingReport train_svm_from_self_play(const SvmTrainConfig& config) {
    if (config.train_games == 0 || config.train_games > config.games) {
        throw std::invalid_argument("train_games must be in [1, games]");
    }
    const SvrDataset all = build_self_play_dataset(config);
    SvrDataset train;
    SvrDataset heldout;
    for (std::size_t row = 0; row < all.features.size(); ++row) {
        SvrDataset& target = all.game_ids[row] < config.train_games ? train : heldout;
        target.features.push_back(all.features[row]);
        target.targets_cp.push_back(all.targets_cp[row]);
        target.game_ids.push_back(all.game_ids[row]);
    }

    const SvrTrainResult trained = train_svr(train, config.svr, config.target_scale_cp);
    SvmTrainingReport report;
    report.model = trained.model;
    report.train_rows = train.features.size();
    report.heldout_rows = heldout.features.size();
    report.sweeps = trained.sweeps;
    report.converged = trained.converged;
    report.support_count = trained.support_count;
    if (heldout.features.empty()) {
        // heldout が無い設定では誤差を測れないため、未評価を無限大で示す
        report.heldout_mae_cp = std::numeric_limits<double>::infinity();
        return report;
    }
    double total = 0.0;
    for (std::size_t row = 0; row < heldout.features.size(); ++row) {
        total += std::abs(predict_value_cp(report.model, heldout.features[row]) - heldout.targets_cp[row]);
    }
    report.heldout_mae_cp = total / static_cast<double>(heldout.features.size());
    return report;
}

} // namespace kadoka::svm
