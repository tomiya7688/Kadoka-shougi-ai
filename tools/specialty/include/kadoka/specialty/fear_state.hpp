#pragma once

// {
//   責務: [Fear（恐れ）の状態 FearState と Panic mode の判定を、Risk Search の出力から求める v0 を提供する],
//   依存: [kadoka_shogi_risk_search] [fear_transform] [fear_components]
// }

#include "kadoka/risk_search/risk_search_strategy.hpp"

#include <cstddef>
#include <optional>
#include <span>

namespace kadoka::specialty {

// {
//   責務: [FearStateParams: fear_state_v0 の調整値をまとめる（既定値は持たず、呼び出し側が全て指定する）],
//   フィールド: [paranoia: 恐れの強さ（有限で0以上）]
//              [catastrophe_threshold: 破滅とみなし始める危険度の閾値（[0, 1)）]
//              [safe_threshold: 安全とみなす評価の下限（[-1, 1]）]
//              [panic_threshold: Panic mode に入る perceived_fear の閾値（[0, 1] の有限値）]
// }
struct FearStateParams {
    // 恐れの強さ（有限で0以上）
    double paranoia;
    // 破滅とみなし始める危険度の閾値（[0, 1)）
    double catastrophe_threshold;
    // 安全とみなす評価の下限（[-1, 1]）
    double safe_threshold;
    // Panic mode に入る perceived_fear の閾値（[0, 1] の有限値）
    double panic_threshold;
};

// {
//   責務: [FearState: 応手評価から求めた恐れの構成要素・知覚された恐れ・Panic mode の判定をまとめる],
//   フィールド: [objective_risk: 客観的な危険度（0以上）]
//              [unknown_fear: 不確かさ由来の恐れ（0以上1.0以下）]
//              [catastrophe_penalty: 破滅のペナルティ（0以上1.0以下）]
//              [escape_value: 安全な応手の割合（0以上1.0以下）]
//              [perceived_fear: 知覚された恐れ（0以上1.0以下）]
//              [scariest_index: 最も恐ろしい応手の添字（同値なら先頭）]
//              [panic: perceived_fear が panic_threshold 以上なら true]
// }
struct FearState {
    // 客観的な危険度（fear_from_risk の objective_risk）
    double objective_risk = 0.0;
    // 不確かさ由来の恐れ（unknown_fear）
    double unknown_fear = 0.0;
    // 破滅のペナルティ（catastrophe_penalty）
    double catastrophe_penalty = 0.0;
    // 安全な応手の割合（escape_value）
    double escape_value = 0.0;
    // 知覚された恐れ（v0 の式で求める）
    double perceived_fear = 0.0;
    // 最も恐ろしい応手の添字（fear_from_risk の scariest_index）
    std::size_t scariest_index = 0;
    // perceived_fear が panic_threshold 以上なら true
    bool panic = false;
};

// {
//   責務: [fear_state_v0: 応手評価の列と危険度の方式から FearState を v0 の式で求める],
//   処理: [1: replies が空なら検査せずに nullopt を返す] [2: paranoia が有限かつ0以上か、panic_threshold が [0, 1] の有限値かを否定形で確かめる] [3: fear_from_risk で危険度と最も恐ろしい応手を求め、nullopt ならそのまま nullopt を返す] [4: unknown_fear・catastrophe_penalty・escape_value を求める] [5: paranoia が0なら perceived_fear を0、それ以外は paranoia * (objective_risk + unknown_fear + catastrophe_penalty) を1.0で頭打ちにした値にする] [6: perceived_fear が panic_threshold 以上なら panic を true にする],
//   引数: [replies: 応手ごとの評価の列（手番側から見て高いほど良い）] [strategy: 危険度を集約する方式] [params: 恐れの調整値（全て指定）],
//   戻り値: [state: 恐れの状態。応手が空または方式が値を返さない時は nullopt],
//   副作用: [なし],
//   エラー: [replies が空の時は paranoia・panic_threshold の値によらず nullopt を返し、invalid_argument は送出しない] [paranoia が非有限または負ならinvalid_argument] [panic_threshold が [0, 1] の外または非有限ならinvalid_argument] [部品（fear_from_risk・unknown_fear・catastrophe_penalty・escape_value）が送出する invalid_argument はそのまま伝播する]
// }
[[nodiscard]] std::optional<FearState> fear_state_v0(std::span<const double> replies,
                                                     const risk_search::RiskSearchStrategy& strategy,
                                                     const FearStateParams& params);

} // namespace kadoka::specialty
