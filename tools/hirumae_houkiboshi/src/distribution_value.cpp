#include "kadoka/hirumae/distribution_value.hpp"

#include "kadoka/alpha_beta/evaluation_terms.hpp"

#include "kadoka/json/json_document.hpp"

#include <cmath>
#include <cstdlib>
#include <stdexcept>

namespace kadoka::hirumae {

namespace {

// 盤上・持ち駒で数える基本の駒（Python の BASE_TYPES の順: P L N S G B R）。
constexpr std::array<shogi::PieceType, 7> kBaseTypes = {
    shogi::PieceType::Pawn, shogi::PieceType::Lance,  shogi::PieceType::Knight, shogi::PieceType::Silver,
    shogi::PieceType::Gold, shogi::PieceType::Bishop, shogi::PieceType::Rook,
};

// 成り駒を基本の駒の種類へ直す（成らない駒は同じ種類、玉は対象外）。
// {
//   責務: [base_index: 駒の種類を基本の駒の添字（0〜6）へ直す],
//   処理: [1: 成り駒は元の駒の添字にする] [2: 玉は -1（数えない）にする],
//   引数: [type: 駒の種類],
//   戻り値: [index: 0〜6 か、数えない時は -1],
//   副作用: [なし],
//   エラー: [なし]
// }
int base_index(shogi::PieceType type) {
    switch (type) {
    case shogi::PieceType::Pawn:
    case shogi::PieceType::ProPawn:
        return 0;
    case shogi::PieceType::Lance:
    case shogi::PieceType::ProLance:
        return 1;
    case shogi::PieceType::Knight:
    case shogi::PieceType::ProKnight:
        return 2;
    case shogi::PieceType::Silver:
    case shogi::PieceType::ProSilver:
        return 3;
    case shogi::PieceType::Gold:
        return 4;
    case shogi::PieceType::Bishop:
    case shogi::PieceType::Horse:
        return 5;
    case shogi::PieceType::Rook:
    case shogi::PieceType::Dragon:
        return 6;
    default:
        return -1;
    }
}

bool is_promoted(shogi::PieceType type) {
    switch (type) {
    case shogi::PieceType::ProPawn:
    case shogi::PieceType::ProLance:
    case shogi::PieceType::ProKnight:
    case shogi::PieceType::ProSilver:
    case shogi::PieceType::Horse:
    case shogi::PieceType::Dragon:
        return true;
    default:
        return false;
    }
}

// 一方の側の駒数（盤上 7 種・持ち駒 7 種・成り駒の数）を並べる。
// {
//   責務: [side_counts: 一方の側の 15 個の数を作る],
//   処理: [1: 盤上の基本の駒を種類ごとに数える] [2: 持ち駒を種類ごとに続ける] [3: 成り駒の数を最後に足す],
//   引数: [position: 局面（変更しない）] [color: 数える側],
//   戻り値: [counts: 15 個の数],
//   副作用: [なし],
//   エラー: [なし]
// }
std::array<double, 15> side_counts(const shogi::Position& position, shogi::Color color) {
    std::array<double, 15> counts{};
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const auto& piece = position.at(shogi::Square{file, rank});
            if (piece.empty() || piece.color != color) {
                continue;
            }
            const int index = base_index(piece.type);
            if (index >= 0) {
                counts[static_cast<std::size_t>(index)] += 1.0;
            }
            if (is_promoted(piece.type)) {
                counts[14] += 1.0;
            }
        }
    }
    for (std::size_t i = 0; i < kBaseTypes.size(); ++i) {
        counts[7 + i] = static_cast<double>(position.hand_count(color, kBaseTypes[i]));
    }
    return counts;
}

// {
//   責務: [softmax: 線形の値を確率へ変える（最大値を引いて指数の桁あふれを防ぐ）],
//   処理: [1: 最大値を求める] [2: 各値から最大値を引いて指数を取る] [3: 合計で割る],
//   引数: [logits: 支持点ごとの線形の値],
//   戻り値: [probs: 合計 1 の確率],
//   副作用: [なし],
//   エラー: [なし]
// }
std::array<double, kSupportSize> softmax(const std::array<double, kSupportSize>& logits) {
    double top = logits[0];
    for (double value : logits) {
        if (value > top) {
            top = value;
        }
    }
    std::array<double, kSupportSize> probs{};
    double total = 0.0;
    for (std::size_t i = 0; i < kSupportSize; ++i) {
        probs[i] = std::exp(logits[i] - top);
        total += probs[i];
    }
    for (double& p : probs) {
        p /= total;
    }
    return probs;
}

// JSON の数値の列を double の列として取り出す。
// {
//   責務: [read_numbers: JSON の配列（入れ子可）を数値の列にする],
//   処理: [1: 配列でなければ拒否する] [2: 入れ子の配列を行優先に平らにする] [3: 各要素が有限の数値であることを確かめて変換する],
//   引数: [node: JSON の値] [name: エラーに出す項目名],
//   戻り値: [values: 数値の列],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 配列でない・数値でない・有限でない時に送出する]
// }
// 配列の中の配列は順に平らにする（重みの行列を行優先の 1 列にする）。
void append_numbers(const shogi::json::Node& node, const char* name, std::vector<double>& values) {
    if (node.kind == shogi::json::Kind::Array) {
        for (const auto& item : node.values) {
            append_numbers(item, name, values);
        }
        return;
    }
    if (node.kind != shogi::json::Kind::Number) {
        throw std::invalid_argument(std::string("数値でない要素があります: ") + name);
    }
    char* end = nullptr;
    const double value = std::strtod(node.text.c_str(), &end);
    if (end == node.text.c_str() || !std::isfinite(value)) {
        throw std::invalid_argument(std::string("有限でない数値があります: ") + name);
    }
    values.push_back(value);
}

std::vector<double> read_numbers(const shogi::json::Node* node, const char* name) {
    if (node == nullptr || node->kind != shogi::json::Kind::Array) {
        throw std::invalid_argument(std::string("チェックポイントの項目が配列ではありません: ") + name);
    }
    std::vector<double> values;
    append_numbers(*node, name, values);
    return values;
}

} // namespace

// {
//   責務: [support_points: 支持点 linspace(-1, 1, 9) を返す],
//   処理: [1: 端の -1 と 1 の間を 8 等分する],
//   引数: [なし],
//   戻り値: [points: 9 個の支持点],
//   副作用: [なし],
//   エラー: [なし]
// }
std::array<double, kSupportSize> support_points() {
    std::array<double, kSupportSize> points{};
    for (std::size_t i = 0; i < kSupportSize; ++i) {
        points[i] = -1.0 + 2.0 * static_cast<double>(i) / static_cast<double>(kSupportSize - 1);
    }
    return points;
}

std::vector<double> state_features(const shogi::Position& position) {
    const shogi::Color own = position.side_to_move();
    const shogi::Color opp = shogi::opposite(own);
    const auto own_counts = side_counts(position, own);
    const auto opp_counts = side_counts(position, opp);
    std::vector<double> features;
    features.reserve(kFeatureDim);
    features.insert(features.end(), own_counts.begin(), own_counts.end());
    features.insert(features.end(), opp_counts.begin(), opp_counts.end());
    // 手数は開始局面を 0 とする（C++ の ply() は 1 から始まる）。
    features.push_back(static_cast<double>(position.ply() - 1) / kPlyScale);
    // 駒得（手番側から相手側を引く）は alpha_beta の MaterialTerm と同じ値にする。
    const double material = static_cast<double>(alpha_beta::MaterialTerm{}.evaluate(position));
    features.push_back(material / kMaterialScale);
    // 玉安全の差は alpha_beta の KingSafetyTerm（駒の価値を除いた玉安全点）と同じ値にする。
    const double king = static_cast<double>(alpha_beta::KingSafetyTerm{}.evaluate(position));
    features.push_back(king / kKingGuardPoints);
    features.push_back(1.0);
    return features;
}

DistValueModel DistValueModel::from_checkpoint_text(std::string_view text) {
    const shogi::json::Node root = shogi::json::parse(text);
    if (root.kind != shogi::json::Kind::Object) {
        throw std::invalid_argument("チェックポイントの最上位がオブジェクトではありません");
    }
    DistValueModel model;
    const auto* dim_node = root.find("feature_dim");
    if (dim_node == nullptr || dim_node->kind != shogi::json::Kind::Number) {
        throw std::invalid_argument("feature_dim がありません");
    }
    const auto dim = static_cast<std::size_t>(std::strtoull(dim_node->text.c_str(), nullptr, 10));
    if (dim != kFeatureDim) {
        throw std::invalid_argument("特徴量の次元が本モデルと一致しません");
    }
    model.feature_dim_ = dim;
    model.mean_ = read_numbers(root.find("mean"), "mean");
    model.scale_ = read_numbers(root.find("scale"), "scale");
    model.w_cat_ = read_numbers(root.find("w_cat"), "w_cat");
    model.b_cat_ = read_numbers(root.find("b_cat"), "b_cat");
    if (model.mean_.size() != dim || model.scale_.size() != dim) {
        throw std::invalid_argument("標準化の統計量の長さが特徴量の次元と一致しません");
    }
    if (model.w_cat_.size() != kSupportSize * dim || model.b_cat_.size() != kSupportSize) {
        throw std::invalid_argument("カテゴリ分布の重みの形が一致しません");
    }
    for (double s : model.scale_) {
        if (s == 0.0) {
            throw std::invalid_argument("標準偏差が 0 の特徴量があります");
        }
    }
    const auto* version = root.find("model_version");
    if (version == nullptr || version->kind != shogi::json::Kind::String) {
        throw std::invalid_argument("model_version がありません");
    }
    model.model_version_ = version->text;

    // 校正（Platt）が恒等写像（傾き 1、切片 0）の時だけ読む。それ以外は本エンジンでは扱わない。
    model.calibration_identity_ = true;
    if (const auto* extra = root.find("extra"); extra != nullptr && extra->kind == shogi::json::Kind::Object) {
        if (const auto* platt = extra->find("platt"); platt != nullptr && platt->kind == shogi::json::Kind::Object) {
            const auto* slope = platt->find("slope");
            const auto* bias = platt->find("bias");
            if (slope == nullptr || bias == nullptr || slope->kind != shogi::json::Kind::Number ||
                bias->kind != shogi::json::Kind::Number) {
                throw std::invalid_argument("platt の傾きと切片が数値ではありません");
            }
            const double s = std::strtod(slope->text.c_str(), nullptr);
            const double b = std::strtod(bias->text.c_str(), nullptr);
            if (std::fabs(s - 1.0) > 1e-12 || std::fabs(b) > 1e-12) {
                throw std::invalid_argument("校正が恒等写像でないチェックポイントは未対応です（#308）");
            }
        }
    }
    return model;
}

std::array<double, kSupportSize> DistValueModel::predict_probs(const shogi::Position& position) const {
    const auto features = state_features(position);
    std::array<double, kSupportSize> logits{};
    for (std::size_t k = 0; k < kSupportSize; ++k) {
        double value = b_cat_[k];
        for (std::size_t j = 0; j < feature_dim_; ++j) {
            const double z = (features[j] - mean_[j]) / scale_[j];
            value += w_cat_[k * feature_dim_ + j] * z;
        }
        logits[k] = value;
    }
    return softmax(logits);
}

} // namespace kadoka::hirumae
