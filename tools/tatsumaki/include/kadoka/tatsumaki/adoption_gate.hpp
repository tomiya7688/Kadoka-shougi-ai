#pragma once

// たつまき（Issue #337 / #428）の採用ゲートを定義する。
// 専門領域の中だけで、たつまきと同予算の汎用対照を直接対局させた結果から、採用・据え置き・不採用を決める純粋関数。
// 対局の実行、盤面からの特徴量、学習は含まない（それぞれ #217・#16・学習の完了後に接続する）。

#include <cstdint>
#include <string_view>

namespace kadoka::shogi::tatsumaki {

// {
//   責務: [GateVerdict: 採用ゲートの判定結果（採用・据え置き・不採用）を表す],
//   補足: [Adopt は有意に勝ち、Reject は有意に負け、Hold は判断材料が足りないか有意差がない]
// }
enum class GateVerdict : std::uint8_t {
    Adopt,
    Hold,
    Reject,
};

// {
//   責務: [AdoptionEvidence: 専門領域内の直接対局の集計と、同予算・安全性の確認結果を保持する],
//   フィールド: {
//     specialist_wins: "たつまき（専門側）の勝ち数（領域内の局面だけ）",
//     generic_wins: "汎用対照の勝ち数（領域内の局面だけ）",
//     draws: "引き分け・千日手・未決着の数。判定には使わず、報告にだけ使う",
//     safety_violations: "たつまきが安全下限を破った手の数。0 より大きければ採用しない",
//     specialist_node_budget: "たつまきの 1 手あたりのノード上限",
//     generic_node_budget: "汎用対照の 1 手あたりのノード上限。専門側と同じでなければならない",
//     territory_positions_only: "判定に使った局面がすべて専門領域の中か。領域外の fallback 結果を混ぜていれば false"
//   },
//   補足: [領域外の fallback の勝率を専門領域の成績と混ぜない（#428）]
// }
struct AdoptionEvidence {
    std::uint64_t specialist_wins{0};
    std::uint64_t generic_wins{0};
    std::uint64_t draws{0};
    std::uint64_t safety_violations{0};
    std::uint64_t specialist_node_budget{0};
    std::uint64_t generic_node_budget{0};
    bool territory_positions_only{true};
};

// {
//   責務: [GateThresholds: 採用ゲートの判定に使う区切りを保持する],
//   フィールド: {
//     min_decided_games: "判定に必要な決着局数の下限（既定 100、#337 暫定）",
//     alpha: "片側符号検定の有意水準（既定 0.05、#337 暫定）。0 より大きく 0.5 以下であること"
//   },
//   補足: [区切りは #337 の実測後に定める。現行の値は動作確認のための仮の値]
// }
struct GateThresholds {
    std::uint64_t min_decided_games{100}; // #337 暫定値: 実測後に定める
    double alpha{0.05};                   // #337 暫定値: 実測後に定める
};

// {
//   責務: [GateDecision: 採用ゲートの判定結果と根拠を保持する],
//   フィールド: {
//     verdict: "採用・据え置き・不採用",
//     reason: "判定の理由（固定の日本語の文）",
//     decided_games: "決着局数（勝ち + 負け）",
//     specialist_p_value: "専門側が有意に勝ったかの片側 p 値",
//     generic_p_value: "汎用対照が有意に勝ったかの片側 p 値"
//   }
// }
struct GateDecision {
    GateVerdict verdict{GateVerdict::Hold};
    std::string_view reason{};
    std::uint64_t decided_games{0};
    double specialist_p_value{1.0};
    double generic_p_value{1.0};
};

// {
//   責務: [validate_gate_thresholds: 採用ゲートの区切りが使える範囲かを確かめる],
//   処理: [1: min_decided_games が 1 以上か確かめる 2: alpha が 0 より大きく 0.5 以下か確かめる],
//   引数: [thresholds: 確かめる区切り],
//   エラー: [std::invalid_argument: 範囲外の値]
// }
void validate_gate_thresholds(const GateThresholds& thresholds);

// {
//   責務: [judge_specialist_adoption: 専門領域内の直接対局の集計から、採用・据え置き・不採用を決める],
//   処理: [
//     1: 区切りを確かめる（範囲外は例外）
//     2: 領域外の局面を混ぜていれば Reject（理由: 領域外の局面が混ざっている）
//     3: 予算が違えば Reject（理由: 同予算でない）
//     4: 安全下限の違反が 1 つでもあれば Reject（理由: 安全下限の違反）
//     5: 決着局数が下限に届かなければ Hold（理由: 決着局数が不足）
//     6: 専門側が勝ち越し、片側 p 値が alpha 以下なら Adopt
//     7: 汎用対照が勝ち越し、その片側 p 値が alpha 以下なら Reject（理由: 有意に劣る）
//     8: それ以外は Hold（理由: 有意差がない）
//   ],
//   引数: [evidence: 直接対局の集計と確認結果] [thresholds: 判定の区切り],
//   戻り値: [decision: 判定結果と根拠],
//   エラー: [std::invalid_argument: 区切りが範囲外]
//   補足: [勝率だけでは採用しない（#428）。判定は同条件の未学習評価の結果に対して使う]
// }
[[nodiscard]] GateDecision judge_specialist_adoption(const AdoptionEvidence& evidence,
                                                     const GateThresholds& thresholds);

} // namespace kadoka::shogi::tatsumaki
