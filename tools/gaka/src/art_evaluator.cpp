#include "kadoka/gaka/art_evaluator.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <set>
#include <stdexcept>

namespace kadoka::gaka {
namespace {

// 盤の中心（筋・段の座標, 1..9 の中央）
constexpr double kCenter = (kArtBoardSize + 1) / 2.0;
// 盤の中心から角までの距離（正規化の分母）
constexpr double kMaxCenterDistance = 4.0 * 1.4142135623730951;
// 空と見なす濃さの下限
constexpr double kEmptyInk = 0.05;
// 濃さの段階数を数えるときの刻み（0.1 刻み）
constexpr double kLevelScale = 10.0;
// 複雑さの頭打ちの段階数
constexpr double kComplexityLevels = 6.0;
// 焦点の窓の一辺
constexpr int kFocalWindow = 3;
// 数値の許容誤差
constexpr double kEpsilon = 1e-12;

/* {
  "責務": "file_of: 添字から筋（1..9）を求める",
  "引数": "index: ArtImage の添字（0..80）",
  "戻り値": "筋（1..9）",
  "副作用": "なし",
  "エラー": "なし"
} */
int file_of(int index) noexcept {
    return index % kArtBoardSize + 1;
}

/* {
  "責務": "rank_of: 添字から段（1..9）を求める",
  "引数": "index: ArtImage の添字（0..80）",
  "戻り値": "段（1..9）",
  "副作用": "なし",
  "エラー": "なし"
} */
int rank_of(int index) noexcept {
    return index / kArtBoardSize + 1;
}

/* {
  "責務": "clamp01: 値を [0,1] に頭打ちにする",
  "引数": "value: 対象の値",
  "戻り値": "0..1 の値",
  "副作用": "なし",
  "エラー": "なし"
} */
double clamp01(double value) noexcept {
    return std::clamp(value, 0.0, 1.0);
}

} // namespace

/* {
  "責務": "validate_art_evaluator_config: 設定の重みと目標値を検査する",
  "処理": ["1: 各重みが有限かつ0以上か確かめる", "2: 合計が正か確かめる", "3: 余白目標が0..1か確かめる"],
  "引数": "config: 検査する設定",
  "戻り値": "なし（違反時は例外）",
  "副作用": "なし",
  "エラー": "違反は std::invalid_argument"
} */
void validate_art_evaluator_config(const ArtEvaluatorConfig& config) {
    const ArtEvaluatorWeights& w = config.weights;
    const double values[] = {w.balance, w.negative_space, w.contrast, w.symmetry, w.focal, w.rhythm, w.complexity};
    double total = 0.0;
    for (const double value : values) {
        if (!std::isfinite(value) || value < 0.0)
            throw std::invalid_argument("ArtEvaluatorConfig: weight must be finite and non-negative");
        total += value;
    }
    if (total <= 0.0)
        throw std::invalid_argument("ArtEvaluatorConfig: weight sum must be positive");
    if (!std::isfinite(config.negative_space_target) || config.negative_space_target < 0.0 ||
        config.negative_space_target > 1.0)
        throw std::invalid_argument("ArtEvaluatorConfig: negative_space_target must be in [0,1]");
}

/* {
  "責務": "extract_art_features: 画像から視覚特徴を求める",
  "処理": ["1: 質量と重心と空の割合を求める", "2: 濃さの分布から対比と対称と焦点を求める", "3: 段ごとの質量からリズムと複雑さを求める"],
  "引数": "image: 評価する画像",
  "戻り値": "ArtFeatures: 各特徴（空盤では全て0）",
  "副作用": "なし",
  "エラー": "なし"
} */
ArtFeatures extract_art_features(const ArtImage& image) {
    ArtFeatures features;
    double mass = 0.0;
    double cx = 0.0;
    double cy = 0.0;
    int empty_cells = 0;
    for (int i = 0; i < kArtCellCount; ++i) {
        const double ink = image.ink[static_cast<std::size_t>(i)];
        mass += ink;
        cx += ink * file_of(i);
        cy += ink * rank_of(i);
        if (ink < kEmptyInk)
            ++empty_cells;
    }
    if (mass <= kEpsilon)
        return features;

    // 重心と余白
    cx /= mass;
    cy /= mass;
    const double distance = std::hypot(cx - kCenter, cy - kCenter);
    features.balance = clamp01(1.0 - distance / kMaxCenterDistance);
    features.negative_space = static_cast<double>(empty_cells) / kArtCellCount;
    features.density = 1.0 - features.negative_space;

    // 濃さの分布から対比（標準偏差）
    const double mean = mass / kArtCellCount;
    double variance = 0.0;
    for (int i = 0; i < kArtCellCount; ++i) {
        const double diff = image.ink[static_cast<std::size_t>(i)] - mean;
        variance += diff * diff;
    }
    variance /= kArtCellCount;
    features.contrast = clamp01(2.0 * std::sqrt(variance));

    // 左右対称（筋 f と 10-f の差。両側を数える）
    double asymmetry = 0.0;
    for (int file = 1; file <= kArtBoardSize / 2; ++file) {
        for (int rank = 1; rank <= kArtBoardSize; ++rank) {
            const int left = art_image_index(file, rank);
            const int right = art_image_index(kArtBoardSize + 1 - file, rank);
            asymmetry +=
                2.0 * std::fabs(image.ink[static_cast<std::size_t>(left)] - image.ink[static_cast<std::size_t>(right)]);
        }
    }
    features.symmetry = clamp01(1.0 - asymmetry / (2.0 * mass));

    // 焦点（3x3 窓の最大質量の割合）
    double best_window = 0.0;
    const int last_start = kArtBoardSize - kFocalWindow;
    for (int top = 0; top <= last_start; ++top) {
        for (int left = 0; left <= last_start; ++left) {
            double window = 0.0;
            for (int dr = 0; dr < kFocalWindow; ++dr)
                for (int dc = 0; dc < kFocalWindow; ++dc)
                    window += image.ink[static_cast<std::size_t>((top + dr) * kArtBoardSize + left + dc)];
            best_window = std::max(best_window, window);
        }
    }
    features.focal = clamp01(best_window / mass);

    // リズム（段ごとの質量の変動係数の逆数）
    std::array<double, kArtBoardSize> row_mass{};
    for (int i = 0; i < kArtCellCount; ++i)
        row_mass[static_cast<std::size_t>(rank_of(i) - 1)] += image.ink[static_cast<std::size_t>(i)];
    const double row_mean = mass / kArtBoardSize;
    double row_variance = 0.0;
    for (const double value : row_mass)
        row_variance += (value - row_mean) * (value - row_mean);
    row_variance /= kArtBoardSize;
    const double coefficient = std::sqrt(row_variance) / row_mean;
    features.rhythm = 1.0 / (1.0 + coefficient);

    // 複雑さ（濃さの段階数を数える）
    std::set<int> levels;
    for (const double ink : image.ink) {
        if (ink >= kEmptyInk)
            levels.insert(static_cast<int>(std::lround(ink * kLevelScale)));
    }
    features.complexity = clamp01(static_cast<double>(levels.size()) / kComplexityLevels);
    return features;
}

/* {
  "責務": "evaluate_art: 画像の ArtScore（重みつき平均）を求める（決定的）",
  "処理": ["1: 設定を検査する", "2: 特徴を求める", "3: 空盤なら点数0 にする", "4: 重みつき平均で点数を求める（余白は目標からの近さに写す）"],
  "引数": ["image: 評価する画像", "config: 絵評価器の設定"],
  "戻り値": "ArtScoreResult: 点数・特徴・空盤フラグ",
  "副作用": "なし",
  "エラー": "設定が不正なら std::invalid_argument"
} */
ArtScoreResult evaluate_art(const ArtImage& image, const ArtEvaluatorConfig& config) {
    validate_art_evaluator_config(config);

    ArtScoreResult result;
    result.features = extract_art_features(image);
    double mass = 0.0;
    for (const double ink : image.ink)
        mass += ink;
    result.empty = mass <= kEpsilon;
    if (result.empty)
        return result;

    // 余白は目標割合からの近さで評価する（0..1）
    ArtFeatures shaped = result.features;
    shaped.negative_space =
        clamp01(1.0 - std::fabs(result.features.negative_space - config.negative_space_target) * 2.0);

    const ArtEvaluatorWeights& w = config.weights;
    const double total = w.balance + w.negative_space + w.contrast + w.symmetry + w.focal + w.rhythm + w.complexity;
    const double weighted = w.balance * shaped.balance + w.negative_space * shaped.negative_space +
                            w.contrast * shaped.contrast + w.symmetry * shaped.symmetry + w.focal * shaped.focal +
                            w.rhythm * shaped.rhythm + w.complexity * shaped.complexity;
    result.score = clamp01(weighted / total);
    return result;
}

/* {
  "責務": "art_score_of_position: 局面を preset で描いて ArtScore を求める（1局面の便宜関数）",
  "処理": ["1: render_board_art で画像にする", "2: evaluate_art で点数を求める"],
  "引数": ["position: 局面", "preset: 描画の preset", "config: 絵評価器の設定"],
  "戻り値": "ArtScoreResult",
  "副作用": "なし",
  "エラー": "設定が不正なら std::invalid_argument"
} */
ArtScoreResult art_score_of_position(const shogi::Position& position, RenderPreset preset,
                                     const ArtEvaluatorConfig& config) {
    return evaluate_art(render_board_art(position, preset), config);
}

} // namespace kadoka::gaka
