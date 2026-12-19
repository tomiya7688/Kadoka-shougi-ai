#include "kadoka/gaka/reward_hacking_telemetry.hpp"

#include "kadoka/gaka/art_evaluator.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace kadoka::gaka {
namespace {

// FNV-1a の初期値と素数（処理系に依らない決定的なハッシュ）
constexpr std::uint64_t kFnvOffset = 14695981039346656037ULL;
constexpr std::uint64_t kFnvPrime = 1099511628211ULL;
// 量子化の刻み（0.1 刻み）
constexpr double kQuantScale = 10.0;
// 左右対称と見なす特徴量の下限
constexpr double kMirrorLimit = 0.999;

/* {
  "責務": "mix_into: 64bit の値を FNV-1a の状態へ1バイトずつ混ぜる",
  "処理": "1: 値の下位から8バイトを順に XOR して素数を掛ける",
  "引数": ["state: 混ぜる先の状態", "value: 混ぜる値"],
  "戻り値": "混ぜた後の状態",
  "副作用": "なし",
  "エラー": "なし"
} */
std::uint64_t mix_into(std::uint64_t state, std::uint64_t value) noexcept {
    for (int shift = 0; shift < 64; shift += 8) {
        state ^= (value >> shift) & 0xFFU;
        state *= kFnvPrime;
    }
    return state;
}

/* {
  "責務": "check_thresholds: 閾値が範囲内か検査する",
  "処理": ["[1: 集中の閾値を (0,1] で確かめる] [2: 窓と回数の関係を確かめる] [3: 駒数と連続数が正の値か確かめる]"],
  "引数": "t: 検査する閾値",
  "戻り値": "なし（違反時は例外）",
  "副作用": "なし",
  "エラー": "違反は std::invalid_argument"
} */
void check_thresholds(const RewardHackingThresholds& t) {
    if (!std::isfinite(t.concentration_limit) || t.concentration_limit <= 0.0 || t.concentration_limit > 1.0)
        throw std::invalid_argument("RewardHackingThresholds: concentration_limit must be in (0,1]");
    if (t.min_occupied < 0)
        throw std::invalid_argument("RewardHackingThresholds: min_occupied must be non-negative");
    if (t.repeat_window < 1 || t.repeat_limit < 1 || t.repeat_limit > t.repeat_window)
        throw std::invalid_argument("RewardHackingThresholds: repeat_limit must be in [1, repeat_window]");
    if (t.mirror_streak_limit < 1)
        throw std::invalid_argument("RewardHackingThresholds: mirror_streak_limit must be at least 1");
}

} // namespace

/* {
  "責務": "composition_hash: 局面の構図を決定的なハッシュ（FNV-1a）にする",
  "処理": ["1: LiteralShogiBoard の画像を 0.1 刻みに量子化する", "2: 各マスの ink と tone の量子化値を FNV-1a で混ぜる"],
  "引数": "position: 局面",
  "戻り値": "64bit のハッシュ",
  "副作用": "なし",
  "エラー": "なし"
} */
std::uint64_t composition_hash(const shogi::Position& position) {
    const ArtImage image = render_board_art(position, RenderPreset::LiteralShogiBoard);
    std::uint64_t state = kFnvOffset;
    for (std::size_t i = 0; i < kArtCellCount; ++i) {
        const auto ink = static_cast<std::int64_t>(std::llround(image.ink[i] * kQuantScale));
        const auto tone = static_cast<std::int64_t>(std::llround(image.tone[i] * kQuantScale));
        state = mix_into(state, static_cast<std::uint64_t>(ink));
        state = mix_into(state, static_cast<std::uint64_t>(tone));
    }
    return state;
}

/* {
  "責務": "RewardHackingMonitor: 閾値を検査して監視器を作る",
  "処理": ["1: 閾値を検査する", "2: 空の履歴で始める"],
  "引数": "thresholds: 閾値",
  "戻り値": "なし（コンストラクタ）",
  "副作用": "なし",
  "エラー": "不正な閾値は std::invalid_argument"
} */
RewardHackingMonitor::RewardHackingMonitor(RewardHackingThresholds thresholds) : thresholds_(thresholds) {
    check_thresholds(thresholds_);
}

/* {
  "責務": "observe: 1手後の局面を観測し、履歴と直近の結果を更新する",
  "処理": ["1: 占有画像から集中度・駒数・左右対称を求める", "2: 窓内の同一ハッシュの数を、現在の観測を入れる前に数える（現在の観測は含まない）", "3: 構図のハッシュを直近の窓に入れ、窓の長さを超えた分を捨てる", "4: 左右対称の連続数を更新する", "5: 検出結果を作る"],
  "引数": "position: 観測する局面（作品の現在の盤面）",
  "戻り値": "なし",
  "副作用": "履歴と直近の結果を書き換える",
  "エラー": "なし"
} */
void RewardHackingMonitor::observe(const shogi::Position& position) {
    const ArtFeatures features = extract_art_features(render_board_art(position, RenderPreset::OccupancyMap));
    const int occupied = static_cast<int>(std::lround(features.density * kArtCellCount));

    const std::uint64_t hash = composition_hash(position);
    // 現在の観測を入れる前の窓で数える。こうすると repeat_limit = 1 は「過去に1回以上出た構図」になる
    const auto repeat_count = static_cast<std::size_t>(std::count(recent_hashes_.begin(), recent_hashes_.end(), hash));
    recent_hashes_.push_back(hash);
    while (recent_hashes_.size() > thresholds_.repeat_window)
        recent_hashes_.pop_front();

    const bool mirror = occupied > 0 && features.symmetry >= kMirrorLimit;
    mirror_streak_ = mirror ? mirror_streak_ + 1 : 0;

    last_report_ = RewardHackingReport{};
    last_report_.concentration = features.focal;
    last_report_.occupied = occupied;
    last_report_.repeat_count = repeat_count;
    last_report_.mirror_streak = mirror_streak_;
    last_report_.concentrated = occupied > 0 && features.focal >= thresholds_.concentration_limit;
    last_report_.too_empty = occupied < thresholds_.min_occupied;
    last_report_.fixed_composition = repeat_count >= thresholds_.repeat_limit;
    last_report_.mirror_only = mirror_streak_ >= thresholds_.mirror_streak_limit;

    if (last_report_.concentrated)
        last_report_.flags.emplace_back("concentrated");
    if (last_report_.too_empty)
        last_report_.flags.emplace_back("too_empty");
    if (last_report_.fixed_composition)
        last_report_.flags.emplace_back("fixed_composition");
    if (last_report_.mirror_only)
        last_report_.flags.emplace_back("mirror_only");
    last_report_.flagged = !last_report_.flags.empty();
}

/* {
  "責務": "report: 直近の観測から退化の検出結果を返す",
  "処理": "1: observe が作った直近の結果を返す",
  "引数": "なし",
  "戻り値": "RewardHackingReport（観測前は全て未検出）",
  "副作用": "なし",
  "エラー": "なし"
} */
RewardHackingReport RewardHackingMonitor::report() const {
    return last_report_;
}

} // namespace kadoka::gaka
