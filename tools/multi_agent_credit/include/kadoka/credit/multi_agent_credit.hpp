#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace kadoka::credit {

/* {
  "責務": "4人対局の最終結果（点数）を各人の寄与へ分け、寄与を局所判断へ配分する純粋な規則を定める",
  "フィールド": ["kPlayerCount: 対局の人数（4人麻雀）", "kSumTolerance: 浮動小数の和の許容誤差"],
  "補足": ["学習本体・麻雀の局の記録・Core への接続は未実装（依存: 学習基盤 / Core / 麻雀の局の記録。Issue #278）"]
} */
inline constexpr std::size_t kPlayerCount = 4;
inline constexpr double kSumTolerance = 1e-9;

/* {
  "責務": "最終結果を寄与へ変換する方式を名前で指定する",
  "フィールド": ["rank_difference: 順位の差（同順位は同じ順位）から寄与を求める", "score_difference: 点数の差（平均からの差）から寄与を求める"]
} */
enum class CreditMethod : std::uint8_t { rank_difference, score_difference };

/* {
  "責務": "4人の最終点数を1局分の入力として固定する",
  "フィールド": ["points: 席0から席3の最終点数（整数）"]
} */
using FinalPoints = std::array<std::int64_t, kPlayerCount>;

/* {
  "責務": "4人分の寄与（浮動小数）を固定する",
  "フィールド": ["席0から席3の寄与。方式により合計は 0 になる"]
} */
using PlayerCredits = std::array<double, kPlayerCount>;

/* {
  "責務": "4人分の局所判断ごとの配分（席ごとの可変長の値）を固定する",
  "フィールド": ["席ごとに、その人の各局所判断へ配る値の列"]
} */
using PlayerDecisionValues = std::array<std::vector<double>, kPlayerCount>;

/* {
  "責務": "1局分の計算結果（寄与と局所判断への配分）をまとめる",
  "フィールド": ["credits: 席ごとの寄与", "allocation: 席ごと・局所判断ごとの配分"]
} */
struct GameCreditResult {
    PlayerCredits credits{};
    PlayerDecisionValues allocation{};
};

/* {
  "責務": "最終点数から各席の順位を求める（同点は同じ順位、1が最上位の競技順位）",
  "処理": ["各席について、自分より高い点数の席の数に1を足す"],
  "引数": {"points": "席ごとの最終点数"},
  "戻り値": "席ごとの順位（1から4）",
  "副作用": "なし",
  "エラー": "なし",
  "補足": ["例: {30000, 25000, 25000, 20000} は {1, 2, 2, 4}"]
} */
std::array<int, kPlayerCount> ranks_from_points(const FinalPoints& points);

/* {
  "責務": "順位の差から各席の寄与を求める（(人数 - 順位) から平均を引く）",
  "処理": ["順位から (人数 - 順位) を求める", "平均を引いて合計 0 の寄与にする"],
  "引数": {"points": "席ごとの最終点数"},
  "戻り値": "席ごとの寄与。合計は 0",
  "副作用": "なし",
  "エラー": "なし",
  "補足": ["同順位の席は同じ寄与になる"]
} */
PlayerCredits rank_difference_credit(const FinalPoints& points);

/* {
  "責務": "点数の差から各席の寄与を求める（点数から平均を引く）",
  "処理": ["平均点を求める", "各席の点数から平均点を引く"],
  "引数": {"points": "席ごとの最終点数"},
  "戻り値": "席ごとの寄与。合計は 0",
  "副作用": "なし",
  "エラー": "なし",
  "補足": ["点数は整数のまま扱い、平均は小数で表す"]
} */
PlayerCredits score_difference_credit(const FinalPoints& points);

/* {
  "責務": "局所判断の生の重みを、非負で合計 1 の重みへ正規化する",
  "処理": ["空でないことと各値が有限な非負であることを検査する", "合計が 0 なら一様な重みにする", "合計で割って合計 1 にする"],
  "引数": {"raw": "局所判断ごとの生の重み（非負）"},
  "戻り値": "非負で合計 1 の重み",
  "副作用": "なし",
  "エラー": "空・負の値・NaN・無限大の場合 std::invalid_argument",
  "補足": ["全部 0 の場合は一様（1 / 件数）にする。Issue #278 は全部 0 の扱いを定めていないため、安全側の既定として一様を採る"]
} */
std::vector<double> normalize_weights(std::span<const double> raw);

/* {
  "責務": "各席の寄与を、その人の局所判断へ正規化した重みで配分する",
  "処理": ["各席の重みを正規化する", "寄与に重みを掛けて局所判断ごとの値を求める"],
  "引数": {"credits": "席ごとの寄与", "raw_weights": "席ごと・局所判断ごとの生の重み"},
  "戻り値": "席ごと・局所判断ごとの配分",
  "副作用": "なし",
  "エラー": "席の局所判断が 0 件、または重みが不正な場合 std::invalid_argument",
  "補足": ["各席の配分の和は、その席の寄与と一致する（誤差は kSumTolerance 以内）"]
} */
PlayerDecisionValues allocate_credit(const PlayerCredits& credits, const PlayerDecisionValues& raw_weights);

/* {
  "責務": "配分の和が寄与の和と一致することを検査する（全体の和と席ごとの和の両方）",
  "処理": ["寄与の和と配分の全体の和の差を確かめる", "席ごとに配分の和と寄与の差を確かめる"],
  "引数": {"credits": "席ごとの寄与", "allocation": "席ごと・局所判断ごとの配分"},
  "戻り値": "なし（不一致なら例外）",
  "副作用": "なし",
  "エラー": "いずれかの差が kSumTolerance を超えた場合 std::invalid_argument",
  "補足": ["寄与の和が 0 であることは credit_game が別に検査する"]
} */
void check_allocation_sum(const PlayerCredits& credits, const PlayerDecisionValues& allocation);

/* {
  "責務": "1局の最終点数と局所判断の重みから、寄与の計算・配分・和の検査までをまとめて行う",
  "処理": ["方式に応じて寄与を求める", "寄与の和が 0 であることを検査する", "寄与を局所判断へ配分する", "配分の和を検査する"],
  "引数": {"points": "席ごとの最終点数", "raw_weights": "席ごと・局所判断ごとの生の重み", "method": "寄与の求め方"},
  "戻り値": "寄与と配分をまとめた GameCreditResult",
  "副作用": "なし",
  "エラー": "重みが不正な場合、または検査が失敗した場合 std::invalid_argument",
  "補足": ["学習データへの接続は行わない（未実装。依存: 学習基盤 / 麻雀の局の記録）"]
} */
GameCreditResult credit_game(const FinalPoints& points, const PlayerDecisionValues& raw_weights, CreditMethod method);

} // namespace kadoka::credit
