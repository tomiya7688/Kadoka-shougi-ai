#include "kadoka/specialty/fear_state.hpp"

#include "kadoka/specialty/fear_components.hpp"
#include "kadoka/specialty/fear_transform.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace kadoka::specialty {

// {
//   責務: [fear_state_v0: 応手評価の列と危険度の方式から FearState を v0 の式で求める],
//   処理: [1: replies が空なら検査せずに nullopt を返す] [2: paranoia が有限かつ0以上か、panic_threshold が [0, 1] の有限値かを否定形で確かめる] [3: fear_from_risk で危険度と最も恐ろしい応手を求め、nullopt ならそのまま nullopt を返す] [4: unknown_fear・catastrophe_penalty・escape_value を求める] [5: paranoia が0なら perceived_fear を0、それ以外は paranoia * (objective_risk + unknown_fear + catastrophe_penalty) を1.0で頭打ちにした値にする] [6: perceived_fear が panic_threshold 以上なら panic を true にする],
//   引数: [replies: 応手ごとの評価の列（手番側から見て高いほど良い）] [strategy: 危険度を集約する方式] [params: 恐れの調整値（全て指定）],
//   戻り値: [state: 恐れの状態。応手が空または方式が値を返さない時は nullopt],
//   副作用: [なし],
//   エラー: [replies が空の時は paranoia・panic_threshold の値によらず nullopt を返し、invalid_argument は送出しない] [paranoia が非有限または負ならinvalid_argument] [panic_threshold が [0, 1] の外または非有限ならinvalid_argument] [部品が送出する invalid_argument はそのまま伝播する]
// }
std::optional<FearState> fear_state_v0(std::span<const double> replies, const risk_search::RiskSearchStrategy& strategy,
                                       const FearStateParams& params) {
    // 応手が空なら、調整値の検査より先に nullopt を返す
    if (replies.empty())
        return std::nullopt;

    // 否定形で書き、NaN や inf も範囲外として扱う
    if (!(std::isfinite(params.paranoia) && params.paranoia >= 0.0))
        throw std::invalid_argument("fear_state_v0: paranoia must be finite and non-negative");
    if (!(params.panic_threshold >= 0.0 && params.panic_threshold <= 1.0) || !std::isfinite(params.panic_threshold))
        throw std::invalid_argument("fear_state_v0: panic_threshold must be in [0, 1]");

    // 危険度と最も恐ろしい応手を求める（方式の nullopt はここで伝える）
    const auto risk = fear_from_risk(replies, strategy, params.paranoia);
    if (!risk.has_value())
        return std::nullopt;

    FearState state;
    state.objective_risk = risk->objective_risk;
    state.unknown_fear = unknown_fear(replies);
    state.catastrophe_penalty = catastrophe_penalty(risk->objective_risk, params.catastrophe_threshold);
    state.escape_value = escape_value(replies, params.safe_threshold);
    state.scariest_index = risk->scariest_index;

    // v0 の式: paranoia で重み付けした和を 1.0 で頭打ちにする。paranoia=0 なら恐れは0
    if (params.paranoia == 0.0) {
        state.perceived_fear = 0.0;
    } else {
        const double weighted =
            params.paranoia * (state.objective_risk + state.unknown_fear + state.catastrophe_penalty);
        state.perceived_fear = std::min(1.0, weighted);
    }

    // Panic mode は知覚された恐れが閾値以上の時だけ
    state.panic = state.perceived_fear >= params.panic_threshold;
    return state;
}

} // namespace kadoka::specialty
