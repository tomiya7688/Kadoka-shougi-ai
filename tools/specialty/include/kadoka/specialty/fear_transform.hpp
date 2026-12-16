#pragma once

// {
//   責務: [Risk Search の出力（応手評価の列と危険度）を Fear（恐れ）へ変換する v0 を提供する],
//   依存: [kadoka_shogi_risk_search]
// }

#include "kadoka/risk_search/risk_search_strategy.hpp"

#include <cstddef>
#include <optional>
#include <span>

namespace kadoka::specialty {

// {
//   責務: [FearResult: 応手評価から求めた客観的な危険度・恐れ・最も恐ろしい応手の添字をまとめる],
//   フィールド: [objective_risk: 平均評価から危険度を引いた非負の差（0以上）]
//              [fear: paranoia を掛けて 1.0 で頭打ちにした恐れ（0以上1.0以下）]
//              [scariest_index: 最小評価の応手の添字（同値なら先頭）]
// }
struct FearResult {
    // 平均評価から危険度を引いた非負の差
    double objective_risk = 0.0;
    // paranoia を掛けて 1.0 で頭打ちにした恐れ
    double fear = 0.0;
    // 最も恐ろしい応手の添字（同値なら先頭）
    std::size_t scariest_index = 0;
};

// {
//   責務: [fear_from_risk: 応手評価の列と危険度の方式から FearResult を求める],
//   処理: [1: 応手が空なら nullopt を返す] [2: paranoia が有限かつ0以上かを確かめる] [3: 応手評価が全て有限かを確かめる] [4: 方式で危険度を集約し、集約できなければ nullopt を返す] [5: 危険度が非有限なら invalid_argument を送出する] [6: 各評価を件数で割って逐次加算した平均から危険度を引いた差を objective_risk にする（和を使わずオーバーフローを避ける）] [7: 差が非有限なら invalid_argument を送出し、0以上に丸める] [8: paranoia が0なら fear を0にし、それ以外は paranoia を掛けて1.0で頭打ちにし fear にする] [9: 最小値の添字を scariest_index にする],
//   引数: [replies: 応手ごとの評価の列（手番側から見て高いほど良い）] [strategy: 危険度を集約する方式] [paranoia: 恐れの強さ（有限で0以上）],
//   戻り値: [result: 変換の結果。応手が空または方式が値を返さない時は nullopt],
//   副作用: [なし],
//   エラー: [paranoia が非有限または負ならinvalid_argument] [非有限の応手評価があればinvalid_argument] [方式の危険度が非有限ならinvalid_argument] [求めた objective_risk が非有限ならinvalid_argument]
// }
[[nodiscard]] std::optional<FearResult>
fear_from_risk(std::span<const double> replies, const risk_search::RiskSearchStrategy& strategy, double paranoia);

// {
//   責務: [fear_adjusted_score: 局面評価から恐れの重みを引いた調整後の評価を求める],
//   処理: [1: lambda が有限かつ0以上か、fear が [0,1] の範囲かを確かめる] [2: board_value が有限かを確かめる] [3: board_value - lambda * fear を返す],
//   引数: [board_value: 局面評価（手番側から見て高いほど良い）] [fear: 恐れ（0以上1.0以下）] [lambda: 恐れの重み（有限で0以上）],
//   戻り値: [score: 調整後の評価],
//   副作用: [なし],
//   エラー: [lambda が非有限または負、fear が [0,1] の外、board_value が非有限ならinvalid_argument]
// }
[[nodiscard]] double fear_adjusted_score(double board_value, double fear, double lambda);

} // namespace kadoka::specialty
