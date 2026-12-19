#include "kadoka/population/learned_evaluator.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/population/capture_analysis.hpp"
#include "kadoka/population/population.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace kadoka::population {

namespace {

constexpr std::string_view kHeader = "sakeyoi_forecast_v1";         // #325 仮の形式（絶対値の予測）
constexpr std::string_view kHeaderResidual = "sakeyoi_forecast_v2"; // #325 仮の形式（現在値からの増減の予測）
constexpr int kGainWeight = 50;                                     // #325 仮の値
constexpr int kCollapseWeight = 50;                                 // #325 仮の値
constexpr int kPerPieceScale = 100; // #325 仮の値（population.hpp の既定の per_piece と同じ）
// 学習型の項の上限（評価値の点）。正確な個体数の差（1個体＝100点）を覆さないように、学習の項は±50点に挟む。#325 仮の値。
constexpr double kMaxLearnedTerm = 50.0;

/* {
  "責務": "fnv1a64_hex: テキストの FNV-1a 64 bit を 16 進の文字列にする",
  "処理": ["1: 各バイトを XOR して 64 bit の乗算でまぜる", "2: 16 桁の 16 進にする"],
  "引数": {"text": "ハッシュするテキスト"},
  "戻り値": "16 桁の 16 進文字列",
  "副作用": "なし",
  "エラー": "なし"
} */
std::string fnv1a64_hex(std::string_view text) {
    std::uint64_t hash = 1469598103934665603ULL;
    for (const unsigned char byte : text) {
        hash ^= byte;
        hash *= 1099511628211ULL;
    }
    char buffer[17];
    std::snprintf(buffer, sizeof(buffer), "%016llx", static_cast<unsigned long long>(hash));
    return std::string(buffer);
}

} // namespace

/* {
  "責務": "forecast_features: 手番側の視点で、局面の特徴を固定順の8個の値にする",
  "処理": ["1: 盤上・持ち駒の個体数（自軍・相手）を数える", "2: 捕獲の候補数、玉の王手、駒価値の差（千点単位）、手数（百手単位）を並べる"],
  "引数": {"position": "特徴を作る局面（変更しない）"},
  "戻り値": "固定順の特徴",
  "副作用": "なし",
  "エラー": "なし"
} */
ForecastFeatures forecast_features(const shogi::Position& position) {
    const shogi::Color own = position.side_to_move();
    const PopulationBreakdown mine = count_side_population(position, own);
    const PopulationBreakdown theirs = count_side_population(position, shogi::opposite(own));
    const alpha_beta::MaterialEvaluator material{};
    return ForecastFeatures{
        static_cast<double>(mine.board_count),
        static_cast<double>(mine.hand_count),
        static_cast<double>(theirs.board_count),
        static_cast<double>(theirs.hand_count),
        static_cast<double>(count_capture_moves(position)),
        shogi::is_in_check(position, own) ? 1.0 : 0.0,
        static_cast<double>(material.evaluate(position)) / 1000.0,
        static_cast<double>(position.ply()) / 100.0,
    };
}

/* {
  "責務": "forecast_features_text: 特徴を学習データ用の JSON 配列の文字列にする（有効数字17桁で、小さい差を丸めない）",
  "処理": ["1: 各値を有効数字17桁で書く（倍精度の値を往復できる桁数）", "2: [値, 値, ...] の形に並べる"],
  "引数": {"features": "forecast_features の値"},
  "戻り値": "JSON 配列の文字列（例: [1, 0.5, ...]）",
  "副作用": "なし",
  "エラー": "なし"
} */
std::string forecast_features_text(const ForecastFeatures& features) {
    std::ostringstream out;
    out.precision(17);
    out << '[';
    for (std::size_t i = 0; i < features.size(); ++i)
        out << (i ? ", " : "") << features[i];
    out << ']';
    return out.str();
}

/* {
  "責務": "ForecastModel::from_text: テキスト形式の重みを読み、形と有限性を検証する",
  "処理": ["1: ヘッダの名前と次元を確かめる", "2: 数値の個数を確かめる", "3: 全ての値が有限かを確かめる"],
  "引数": {"text": "重みのテキスト"},
  "戻り値": "検証済みのモデル",
  "副作用": "なし",
  "エラー": "形式・個数・有限性が違えば std::invalid_argument"
} */
ForecastModel ForecastModel::from_text(std::string_view text) {
    std::istringstream in{std::string(text)};
    std::string name;
    int features = 0;
    int hidden = 0;
    if (!(in >> name >> features >> hidden) || (name != kHeader && name != kHeaderResidual))
        throw std::invalid_argument("forecast model header is invalid");
    if (features != kForecastFeatureCount || hidden < 1 || hidden > 1024)
        throw std::invalid_argument("forecast model dimensions are invalid");

    ForecastModel model;
    model.hidden_ = hidden;
    model.residual_ = name == kHeaderResidual;
    auto read = [&](std::vector<double>& target, std::size_t count) {
        target.resize(count);
        for (auto& value : target) {
            if (!(in >> value) || !std::isfinite(value))
                throw std::invalid_argument("forecast model values are missing or not finite");
        }
    };
    read(model.w1_, static_cast<std::size_t>(hidden) * kForecastFeatureCount);
    read(model.b1_, static_cast<std::size_t>(hidden));
    read(model.w2_, static_cast<std::size_t>(kForecastOutputCount) * hidden);
    read(model.b2_, static_cast<std::size_t>(kForecastOutputCount));
    std::string extra;
    if (in >> extra)
        throw std::invalid_argument("forecast model has extra values");
    model.digest_ = fnv1a64_hex(text);
    return model;
}

/* {
  "責務": "ForecastModel::load: ファイルから重みを読む",
  "処理": ["1: ファイルを読む", "2: from_text で検証する"],
  "引数": {"path": "重みファイル"},
  "戻り値": "検証済みのモデル",
  "副作用": "ファイルを読む",
  "エラー": "読めなければ std::runtime_error、形式違いは std::invalid_argument"
} */
ForecastModel ForecastModel::load(const std::filesystem::path& path) {
    std::ifstream file(path);
    if (!file)
        throw std::runtime_error("cannot open forecast model: " + path.string());
    const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    return from_text(text);
}

/* {
  "責務": "ForecastModel::predict: 特徴から予測を求める",
  "処理": ["1: 隠れ層を ReLU で計算する", "2: 出力を線形に計算する", "3: 確率は logistic で 0〜1 にする"],
  "引数": {"features": "forecast_features の値"},
  "戻り値": "予測",
  "副作用": "なし",
  "エラー": "なし"
} */
ForecastOutput ForecastModel::predict(const ForecastFeatures& features) const {
    std::vector<double> hidden(static_cast<std::size_t>(hidden_));
    for (int h = 0; h < hidden_; ++h) {
        double sum = b1_[static_cast<std::size_t>(h)];
        for (int f = 0; f < kForecastFeatureCount; ++f)
            sum += w1_[static_cast<std::size_t>(h) * kForecastFeatureCount + f] * features[static_cast<std::size_t>(f)];
        hidden[static_cast<std::size_t>(h)] = std::max(0.0, sum);
    }
    std::array<double, kForecastOutputCount> out{};
    for (int o = 0; o < kForecastOutputCount; ++o) {
        double sum = b2_[static_cast<std::size_t>(o)];
        for (int h = 0; h < hidden_; ++h)
            sum += w2_[static_cast<std::size_t>(o) * hidden_ + h] * hidden[static_cast<std::size_t>(h)];
        out[static_cast<std::size_t>(o)] = sum;
    }
    auto logistic = [](double x) { return 1.0 / (1.0 + std::exp(-x)); };
    ForecastOutput result;
    // 増減の形式（v2）では、現在の盤上と持ち駒の数（特徴 0・1 と 2・3）を足して絶対値にする。
    result.own_future = out[0] + (residual_ ? features[0] + features[1] : 0.0);
    result.enemy_future = out[1] + (residual_ ? features[2] + features[3] : 0.0);
    result.gain_probability = logistic(out[2]);
    result.collapse_probability = logistic(out[3]);
    return result;
}

/* {
  "責務": "LearnedPopulationEvaluator::LearnedPopulationEvaluator: 予測モデルを受け取って評価関数を作る",
  "引数": {"model": "検証済みの予測モデル"},
  "戻り値": "作った評価関数",
  "副作用": "なし",
  "エラー": "なし"
} */
LearnedPopulationEvaluator::LearnedPopulationEvaluator(ForecastModel model) : model_(std::move(model)) {}

/* {
  "責務": "LearnedPopulationEvaluator::evaluate: 局面の予測から、手番側の視点の評価値を返す",
  "処理": ["1: 特徴と予測を求める", "2: 現在の個体数の差を per_piece 倍する（正確な値）", "3: 予測の増減と確率の項を作り、±kMaxLearnedTerm（50点）に挟んで加える", "4: ±kPopulationScoreLimit で挟む"],
  "引数": {"position": "評価する局面（変更しない）"},
  "戻り値": "手番側の視点のスコア",
  "副作用": "なし",
  "エラー": "なし"
} */
int LearnedPopulationEvaluator::evaluate(const shogi::Position& position) const {
    const ForecastFeatures features = forecast_features(position);
    const ForecastOutput out = model_.predict(features);
    // 個体数の差は正確な現在値を使う。学習の項（増減と確率）は ±kMaxLearnedTerm に挟み、補助としてだけ加える。
    const double own_now = features[0] + features[1];
    const double enemy_now = features[2] + features[3];
    const double learned = kPerPieceScale * ((out.own_future - own_now) - (out.enemy_future - enemy_now)) +
                           kGainWeight * out.gain_probability - kCollapseWeight * out.collapse_probability;
    const double score =
        kPerPieceScale * (own_now - enemy_now) + std::clamp(learned, -kMaxLearnedTerm, kMaxLearnedTerm);
    const double limit = static_cast<double>(kPopulationScoreLimit);
    return static_cast<int>(std::lround(std::clamp(score, -limit, limit)));
}

} // namespace kadoka::population
