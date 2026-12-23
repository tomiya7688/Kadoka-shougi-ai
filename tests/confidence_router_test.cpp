#include "kadoka/confidence_router/confidence_router.hpp"

#include <cmath>
#include <functional>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>

namespace {

using kadoka::confidence_router::ConfidenceRoute;
using kadoka::confidence_router::ConfidenceRouterConfig;
using kadoka::confidence_router::GamePhase;
using kadoka::confidence_router::MetaSelectorConfig;
using kadoka::confidence_router::phase_of_ply;
using kadoka::confidence_router::route_by_confidence;
using kadoka::confidence_router::select_specialist;
using kadoka::confidence_router::SpecialistSlots;

/*
{
  "責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する",
  "処理": ["条件が偽なら例外を送出する"],
  "引数": { "condition": "期待条件", "message": "失敗理由" },
  "戻り値": { "なし": "条件が真なら何もしない" },
  "副作用": "なし",
  "エラー": { "runtime_error": "期待条件が偽" }
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": "throws_invalid: 関数がinvalid_argumentを送出するかを確かめる",
  "処理": ["関数を実行し、invalid_argumentなら真を返す", "それ以外の例外や送出なしは偽を返す"],
  "引数": { "fn": "検査する処理" },
  "戻り値": { "rejected": "invalid_argumentなら真" },
  "副作用": "なし",
  "エラー": {}
}
*/
bool throws_invalid(const std::function<void()>& fn) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/*
{
  "責務": "test_accept_and_escalate_thresholds: 既定の境界で採用・標準・延長に振り分けることを確かめる",
  "処理": [
    "境界ちょうど（0.8 と 0.4）の振り分けを確かめる",
    "境界の内外の代表値を確かめる"
  ],
  "引数": {},
  "戻り値": { "なし": "期待と違えば例外" },
  "副作用": "なし",
  "エラー": { "runtime_error": "振り分けが期待と違う" }
}
*/
void test_accept_and_escalate_thresholds() {
    const ConfidenceRouterConfig config{};
    // 採用の境界は以上。0.8 ちょうどは採用
    require(route_by_confidence(0.8, config) == ConfidenceRoute::kAccept, "0.8 must accept");
    require(route_by_confidence(0.95, config) == ConfidenceRoute::kAccept, "0.95 must accept");
    require(route_by_confidence(1.0, config) == ConfidenceRoute::kAccept, "1.0 must accept");
    // 延長の境界は未満。0.4 ちょうどは標準
    require(route_by_confidence(0.4, config) == ConfidenceRoute::kStandard, "0.4 must be standard");
    require(route_by_confidence(0.79, config) == ConfidenceRoute::kStandard, "0.79 must be standard");
    require(route_by_confidence(0.39, config) == ConfidenceRoute::kEscalate, "0.39 must escalate");
    require(route_by_confidence(0.0, config) == ConfidenceRoute::kEscalate, "0.0 must escalate");
}

/*
{
  "責務": "test_missing_confidence_falls_back: 確信度が無い時に安全側の退避へ回ることを確かめる",
  "処理": ["empty の確信度で kFallback になることを確かめる"],
  "引数": {},
  "戻り値": { "なし": "期待と違えば例外" },
  "副作用": "なし",
  "エラー": { "runtime_error": "退避にならない" }
}
*/
void test_missing_confidence_falls_back() {
    const ConfidenceRouterConfig config{};
    require(route_by_confidence(std::nullopt, config) == ConfidenceRoute::kFallback,
            "missing confidence must fall back");
}

/*
{
  "責務": "test_custom_config_is_honored: 境界値を変えた時に振り分けも変わることを確かめる",
  "処理": ["境界を 0.6 と 0.2 にした時の振り分けを確かめる"],
  "引数": {},
  "戻り値": { "なし": "期待と違えば例外" },
  "副作用": "なし",
  "エラー": { "runtime_error": "境界値が振り分けに反映されない" }
}
*/
void test_custom_config_is_honored() {
    const ConfidenceRouterConfig config{0.6, 0.2};
    require(route_by_confidence(0.6, config) == ConfidenceRoute::kAccept, "custom accept boundary");
    require(route_by_confidence(0.5, config) == ConfidenceRoute::kStandard, "custom standard range");
    require(route_by_confidence(0.19, config) == ConfidenceRoute::kEscalate, "custom escalate boundary");
    // 同じ確信度でも既定の境界（0.8）では採用にならないことを確かめる。0.7 は既定では標準
    require(route_by_confidence(0.7, config) == ConfidenceRoute::kAccept, "custom config accepts 0.7");
    require(route_by_confidence(0.7, ConfidenceRouterConfig{}) == ConfidenceRoute::kStandard,
            "default config must not accept 0.7");
}

/*
{
  "責務": "test_invalid_confidence_and_config_rejected: 不正な確信度と境界値を拒否することを確かめる",
  "処理": [
    "NaN・無限大・範囲外の確信度を拒否する",
    "境界値の順序違い・範囲外・非有限値を拒否する"
  ],
  "引数": {},
  "戻り値": { "なし": "期待と違えば例外" },
  "副作用": "なし",
  "エラー": { "runtime_error": "不正入力が拒否されない" }
}
*/
void test_invalid_confidence_and_config_rejected() {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    const ConfidenceRouterConfig config{};
    require(throws_invalid([&] { (void)route_by_confidence(nan, config); }), "NaN confidence must be rejected");
    require(throws_invalid([&] { (void)route_by_confidence(inf, config); }), "infinite confidence must be rejected");
    require(throws_invalid([&] { (void)route_by_confidence(-0.1, config); }), "negative confidence must be rejected");
    require(throws_invalid([&] { (void)route_by_confidence(1.1, config); }), "confidence above 1 must be rejected");
    // 境界値の順序違い（延長の境界が採用の境界より大きい）を拒否する
    require(throws_invalid([&] { (void)route_by_confidence(0.5, ConfidenceRouterConfig{0.3, 0.6}); }),
            "inverted thresholds must be rejected");
    require(throws_invalid([&] { (void)route_by_confidence(0.5, ConfidenceRouterConfig{1.5, 0.4}); }),
            "accept threshold above 1 must be rejected");
    require(throws_invalid([&] { (void)route_by_confidence(0.5, ConfidenceRouterConfig{0.8, -0.1}); }),
            "negative escalate threshold must be rejected");
    require(throws_invalid([&] { (void)route_by_confidence(0.5, ConfidenceRouterConfig{nan, 0.4}); }),
            "NaN threshold must be rejected");
}

/*
{
  "責務": "test_phase_boundaries: 手数から局面の段階を分ける境界を確かめる",
  "処理": ["序盤・中盤・終盤の境界（23/24 と 119/120）を確かめる"],
  "引数": {},
  "戻り値": { "なし": "期待と違えば例外" },
  "副作用": "なし",
  "エラー": { "runtime_error": "段階の境界が期待と違う" }
}
*/
void test_phase_boundaries() {
    const MetaSelectorConfig config{};
    require(phase_of_ply(0, config) == GamePhase::kOpening, "ply 0 must be opening");
    require(phase_of_ply(23, config) == GamePhase::kOpening, "ply 23 must be opening");
    require(phase_of_ply(24, config) == GamePhase::kMidgame, "ply 24 must be midgame");
    require(phase_of_ply(119, config) == GamePhase::kMidgame, "ply 119 must be midgame");
    require(phase_of_ply(120, config) == GamePhase::kEndgame, "ply 120 must be endgame");
    require(phase_of_ply(500, config) == GamePhase::kEndgame, "large ply must be endgame");
}

/*
{
  "責務": "test_select_specialist_by_phase: 段階に対応する手法の添字が選ばれることを確かめる",
  "処理": ["序盤・中盤・終盤でそれぞれ違う添字が返ることを確かめる"],
  "引数": {},
  "戻り値": { "なし": "期待と違えば例外" },
  "副作用": "なし",
  "エラー": { "runtime_error": "選択された添字が期待と違う" }
}
*/
void test_select_specialist_by_phase() {
    const MetaSelectorConfig config{};
    const SpecialistSlots slots{3, 7, 11};
    require(select_specialist(0, config, slots) == 3, "opening slot");
    require(select_specialist(60, config, slots) == 7, "midgame slot");
    require(select_specialist(200, config, slots) == 11, "endgame slot");
    // 同じ入力には同じ添字を返す（対局をまたぐ状態を持たない）
    require(select_specialist(60, config, slots) == select_specialist(60, config, slots),
            "selection must be deterministic");
}

/*
{
  "責務": "test_invalid_meta_config_rejected: 段階の境界が逆順なら拒否することを確かめる",
  "処理": ["opening_end_ply が endgame_start_ply より大きい設定を拒否する"],
  "引数": {},
  "戻り値": { "なし": "期待と違えば例外" },
  "副作用": "なし",
  "エラー": { "runtime_error": "逆順の境界が拒否されない" }
}
*/
void test_invalid_meta_config_rejected() {
    const MetaSelectorConfig inverted{100, 50};
    require(throws_invalid([&] { (void)phase_of_ply(10, inverted); }), "inverted phase boundaries must be rejected");
    require(throws_invalid([&] { (void)select_specialist(10, inverted, SpecialistSlots{}); }),
            "selector must reject inverted boundaries");
}

} // namespace

int main() {
    try {
        test_accept_and_escalate_thresholds();
        test_missing_confidence_falls_back();
        test_custom_config_is_honored();
        test_invalid_confidence_and_config_rejected();
        test_phase_boundaries();
        test_select_specialist_by_phase();
        test_invalid_meta_config_rejected();
    } catch (const std::exception& error) {
        std::cerr << "confidence_router_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
