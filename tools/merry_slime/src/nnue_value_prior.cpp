#include "kadoka/merry_slime/nnue_value_prior.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <istream>
#include <limits>
#include <ostream>
#include <sstream>
#include <stdexcept>

namespace kadoka::merry_slime {

namespace {

constexpr const char* kMagic = "KMNNUE1";

// {
//   責務: [relative_square: 手番側視点のマス番号（0..80）を返す],
//   引数: [file: 筋1..9] [rank: 段1..9] [white: 後手番か],
//   戻り値: [index: 後手番は180度回転したマス番号]
// }
std::size_t relative_square(const int file, const int rank, const bool white) {
    const int f = white ? 10 - file : file;
    const int r = white ? 10 - rank : rank;
    return static_cast<std::size_t>((r - 1) * 9 + (f - 1));
}

} // namespace

// {
//   責務: [NnueWeights::validate: 個数と有限性を検証する],
//   エラー: [std::invalid_argument: 不整合の場合]
// }
void NnueWeights::validate() const {
    if (hidden == 0)
        throw std::invalid_argument("NnueWeights: hidden must be positive");
    if (feature_weights.size() != feature_count() * hidden || hidden_bias.size() != hidden ||
        output_weights.size() != hidden)
        throw std::invalid_argument("NnueWeights: size mismatch");
    const auto finite = [](const std::vector<float>& v) {
        return std::all_of(v.begin(), v.end(), [](const float x) { return std::isfinite(x); });
    };
    if (!finite(feature_weights) || !finite(hidden_bias) || !finite(output_weights) || !std::isfinite(output_bias))
        throw std::invalid_argument("NnueWeights: non-finite value");
}

// {
//   責務: [NnueWeights::load: テキスト形式の重みを読み込む],
//   引数: [in: 入力ストリーム],
//   戻り値: [weights: 読み込んだ重み],
//   エラー: [std::runtime_error: 形式不正・個数不足・非有限値・余剰データの場合]
// }
NnueWeights NnueWeights::load(std::istream& in) {
    std::string magic;
    std::size_t hidden = 0;
    if (!(in >> magic >> hidden) || magic != kMagic || hidden == 0 || hidden > 4096)
        throw std::runtime_error("NnueWeights: bad header");
    NnueWeights w;
    w.hidden = hidden;
    const auto read_n = [&in](std::vector<float>& dst, const std::size_t n) {
        dst.resize(n);
        for (auto& x : dst)
            if (!(in >> x) || !std::isfinite(x))
                throw std::runtime_error("NnueWeights: bad or missing value");
    };
    read_n(w.hidden_bias, hidden);
    read_n(w.feature_weights, feature_count() * hidden);
    read_n(w.output_weights, hidden);
    if (!(in >> w.output_bias) || !std::isfinite(w.output_bias))
        throw std::runtime_error("NnueWeights: bad output bias");
    std::string extra;
    if (in >> extra)
        throw std::runtime_error("NnueWeights: trailing data");
    return w;
}

// {
//   責務: [NnueWeights::load_file: ファイルから重みを読み込む],
//   引数: [path: 重みファイルのパス],
//   戻り値: [weights: 読み込んだ重み],
//   エラー: [std::runtime_error: 開けない場合、またはloadのエラー]
// }
NnueWeights NnueWeights::load_file(const std::string& path) {
    std::ifstream file(path);
    if (!file)
        throw std::runtime_error("NnueWeights: cannot open " + path);
    return load(file);
}

// {
//   責務: [NnueWeights::save: loadで読める形式で重みを書き出す],
//   引数: [out: 出力ストリーム],
//   エラー: [std::invalid_argument: 重みの個数が不整合の場合]
// }
void NnueWeights::save(std::ostream& out) const {
    validate();
    // 呼び出し側のprecisionを関数終了時（例外時を含む）に元へ戻すRAIIの保存器。
    struct PrecisionRestorer {
        std::ostream& stream;
        std::streamsize saved;
        ~PrecisionRestorer() {
            stream.precision(saved);
        }
    } restorer{out, out.precision(std::numeric_limits<float>::max_digits10)};
    out << kMagic << ' ' << hidden << '\n';
    for (const auto* v : {&hidden_bias, &feature_weights, &output_weights}) {
        for (const float x : *v)
            out << x << '\n';
    }
    out << output_bias << '\n';
}

// {
//   責務: [NnueValue::NnueValue: 重みを検証して保持する],
//   引数: [weights: 重み],
//   エラー: [std::invalid_argument: 重みが不正な場合]
// }
NnueValue::NnueValue(NnueWeights weights) : weights_(std::move(weights)) {
    weights_.validate();
}

// {
//   責務: [NnueValue::evaluate: 局面を手番側視点で評価する],
//   処理: [1: 盤の駒と持ち駒の疎特徴量を固定順で足す] [2: 0..1にclampする] [3: 出力重みで内積する],
//   引数: [position: 評価する局面],
//   戻り値: [value: 手番側視点のスコア]
// }
float NnueValue::evaluate(const shogi::Position& position) const {
    const std::size_t h = weights_.hidden;
    const shogi::Color side = position.side_to_move();
    const bool white = side == shogi::Color::White;
    std::vector<float> acc(weights_.hidden_bias);

    const auto add = [&](const std::size_t feature, const float scale) {
        const float* row = &weights_.feature_weights[feature * h];
        for (std::size_t i = 0; i < h; ++i)
            acc[i] += row[i] * scale;
    };

    for (int file = 1; file <= 9; ++file) {
        for (int rank = 1; rank <= 9; ++rank) {
            const auto& piece =
                position.at(shogi::Square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)});
            if (piece.empty())
                continue;
            const std::size_t rel_color = piece.color == side ? 0U : 1U;
            const std::size_t type = static_cast<std::size_t>(piece.type) - 1U;
            add((rel_color * 14U + type) * 81U + relative_square(file, rank, white), 1.0F);
        }
    }
    constexpr shogi::PieceType kHand[7] = {shogi::PieceType::Pawn,   shogi::PieceType::Lance, shogi::PieceType::Knight,
                                           shogi::PieceType::Silver, shogi::PieceType::Gold,  shogi::PieceType::Bishop,
                                           shogi::PieceType::Rook};
    for (std::size_t rel = 0; rel < 2; ++rel) {
        const shogi::Color color = rel == 0 ? side : shogi::opposite(side);
        for (std::size_t t = 0; t < 7; ++t) {
            const auto count = position.hand_count(color, kHand[t]);
            if (count > 0)
                add(NnueWeights::board_feature_count() + rel * 7U + t, static_cast<float>(count));
        }
    }

    float out = weights_.output_bias;
    for (std::size_t i = 0; i < h; ++i)
        out += weights_.output_weights[i] * std::clamp(acc[i], 0.0F, 1.0F);
    return out;
}

// {
//   責務: [NnueValuePrior::NnueValuePrior: 評価関数・scale・重み・確信度を指定して作る],
//   引数: [value: 評価関数] [scale: 正の有限値] [weight: 0以上の有限値] [confidence: 0以上1以下],
//   エラー: [std::invalid_argument: 範囲外の場合]
// }
NnueValuePrior::NnueValuePrior(NnueValue value, const double scale, const double weight, const double confidence)
    : value_(std::move(value)), scale_(scale), weight_(weight), confidence_(confidence) {
    if (!(std::isfinite(scale) && scale > 0.0) || !(std::isfinite(weight) && weight >= 0.0) ||
        !(std::isfinite(confidence) && confidence >= 0.0 && confidence <= 1.0))
        throw std::invalid_argument("NnueValuePrior: parameter out of range");
}

// {
//   責務: [NnueValuePrior::name: 部品名を返す],
//   戻り値: [name: "nnue_value_prior"]
// }
std::string NnueValuePrior::name() const {
    return "nnue_value_prior";
}

// {
//   責務: [NnueValuePrior::prior: 着手後の局面を評価して根視点の値にする],
//   引数: [position: 根の局面] [move: 候補手],
//   戻り値: [input: 子局面の手番側評価の符号を反転した値と scale・weight・confidence]
// }
score_fusion::FusionInput NnueValuePrior::prior(const shogi::Position& position, const shogi::Move& move) const {
    score_fusion::FusionInput input;
    input.value = -static_cast<double>(value_.evaluate(position.after_move(move)));
    input.scale = scale_;
    input.weight = weight_;
    input.confidence = confidence_;
    return input;
}

} // namespace kadoka::merry_slime
