#pragma once

/* {
  "責務": "[一揆千日（#356）の純粋部分: 先後別の目的切替・後手の効用・千日手サイクルの品質・千日手の出現状態・先後別の集計を、Core に依存せずに計算する]",
  "依存": "[標準ライブラリのみ] [千日手の成立判定・連続王手の反則判定は Core（#217）の結果を入力として受け取る（接続は未実施）]"
} */

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace kadoka::ichiki_sennichite {

/* {
  "責務": "[Side: 対局開始時に固定される手番の側（先手・後手）を表す]",
  "値": "[Sente: 先手（勝ちを狙う）] [Gote: 後手（千日手を狙う）]"
} */
enum class Side : std::uint8_t {
    Sente,
    Gote,
};

/* {
  "責務": "[GoteDrawPolicy: 後手が強制勝ちの局面でも千日手を優先するかの方針を表す]",
  "値": "[Strict: 千日手を強く優先する（公式 default 寄り）] [Practical: 勝ちが十分明確なら勝ちを優先し、それ以外は千日手を優先する]"
} */
enum class GoteDrawPolicy : std::uint8_t {
    Strict,
    Practical,
};

/* {
  "責務": "[CycleQuality: 千日手サイクルを品質ごとに分類する（#356 の 8. Cycle Quality）]",
  "値": "[Forced: 相手に逃げ道が無く千日手が強制される] [Stable: 相手が抜けても引き分けが保たれやすい] [Fragile: 相手の抜けで崩れやすい] [LosingCycle: 千日手に入ると負けやすい] [IllegalPerpetualCheck: 連続王手による反則で、通常の千日手として数えられない]"
} */
enum class CycleQuality : std::uint8_t {
    Forced,
    Stable,
    Fragile,
    LosingCycle,
    IllegalPerpetualCheck,
};

/* {
  "責務": "[GameOutcome: 1局の結果を先後に依らない形で表す]",
  "値": "[SenteWin: 先手の勝ち] [GoteWin: 後手の勝ち] [Sennichite: 千日手による引き分け] [OtherDraw: 千日手以外の引き分け]"
} */
enum class GameOutcome : std::uint8_t {
    SenteWin,
    GoteWin,
    Sennichite,
    OtherDraw,
};

/* {
  "責務": "[SideObjective: 先後それぞれの評価で千日手項をどう扱うかをまとめる（#356 の 1. Side-Conditional Objective）]",
  "フィールド": "[repetition_enabled: 千日手の項を評価に入れるか（先手は false で通常の評価のまま）] [w_win: 勝ちの確率の重み] [w_draw: 千日手の確率の重み] [w_loss: 負けの確率の重み（引く側）]"
} */
struct SideObjective {
    /* 先手では false にし、千日手の項で評価を汚さない（#356 の 14） */
    bool repetition_enabled = false;
    /* 勝ちの確率の重み（0 以上で有限） */
    double w_win = 0.0;
    /* 千日手の確率の重み（0 以上で有限） */
    double w_draw = 0.0;
    /* 負けの確率の重み（0 以上で有限、評価から引く） */
    double w_loss = 0.0;
};

/* {
  "責務": "[GoteProbabilities: 後手の評価に使う結果確率の見積もりをまとめる]",
  "フィールド": "[p_win: 後手の勝ち確率（0〜1）] [p_draw: 千日手の確率（0〜1）] [p_loss: 後手の負け確率（0〜1）]",
  "補足": "[p_win + p_draw + p_loss は 1 を超えてはならない]"
} */
struct GoteProbabilities {
    /* 後手の勝ち確率 */
    double p_win = 0.0;
    /* 千日手の確率 */
    double p_draw = 0.0;
    /* 後手の負け確率 */
    double p_loss = 0.0;
};

/* {
  "責務": "[GoteTerms: 後手の評価に加える構造上の項（ボーナスと危険）をまとめる]",
  "フィールド": "[funnel_bonus: 千日手へ絞る漏斗のボーナス（0〜1）] [cycle_stability: サイクルの安定度（0〜1）] [escape_risk: 相手の逃げによる危険（0〜1）] [perpetual_check_risk: 連続王手の反則に近い危険（0〜1）]"
} */
struct GoteTerms {
    /* 千日手へ絞る漏斗のボーナス */
    double funnel_bonus = 0.0;
    /* サイクルの安定度 */
    double cycle_stability = 0.0;
    /* 相手の逃げによる危険 */
    double escape_risk = 0.0;
    /* 連続王手の反則に近い危険 */
    double perpetual_check_risk = 0.0;
};

/* {
  "責務": "[CycleObservation: 1つの千日手サイクルの観測値をまとめる（Core が与える値を含む）]",
  "フィールド": "[p_draw: サイクルで千日手になる確率（0〜1）] [p_loss_after_escape: 相手が抜けた後に負ける確率（0〜1）] [has_escape_edge: 相手の逃げ手が存在するか] [perpetual_check_illegal: Core が連続王手の反則と判定したか]"
} */
struct CycleObservation {
    /* サイクルで千日手になる確率 */
    double p_draw = 0.0;
    /* 相手が抜けた後に負ける確率 */
    double p_loss_after_escape = 0.0;
    /* 相手の逃げ手が存在するか */
    bool has_escape_edge = false;
    /* Core が連続王手の反則と判定したか（true なら千日手として数えない） */
    bool perpetual_check_illegal = false;
};

/* {
  "責務": "[DrawFunnelTerms: 千日手へ絞る漏斗の値を構成する項をまとめる（#356 の 5. Draw Funnel）]",
  "フィールド": "[reachability: 千日手へ到達できる度合い（0〜1）] [cycle_stability: サイクルの安定度（0〜1）] [return_pressure: 相手に戻り手を強いる圧力（0〜1）] [escape_quality: 相手の逃げ手の質（0〜1）] [tactical_risk: 戦術的な危険（0〜1）]"
} */
struct DrawFunnelTerms {
    /* 千日手へ到達できる度合い */
    double reachability = 0.0;
    /* サイクルの安定度 */
    double cycle_stability = 0.0;
    /* 相手に戻り手を強いる圧力 */
    double return_pressure = 0.0;
    /* 相手の逃げ手の質 */
    double escape_quality = 0.0;
    /* 戦術的な危険 */
    double tactical_risk = 0.0;
};

/* {
  "責務": "[RepetitionState: 履歴から求めた現局面の出現状態を表す（#356 の 3. Repetition State の一部）]",
  "フィールド": "[occurrence_count: 現局面の出現回数（現局面を含む）] [cycle_length: 直前の同一局面までの手数（無ければ 0）]"
} */
struct RepetitionState {
    /* 現局面の出現回数（現局面を含む、1以上） */
    std::size_t occurrence_count = 0;
    /* 直前の同一局面までの手数（無ければ 0） */
    std::size_t cycle_length = 0;
};

/* {
  "責務": "[SideTally: 先後の片方について、局数と結果の内訳を数える]",
  "フィールド": "[games: 局数] [wins: 勝ち] [losses: 負け] [sennichite: 千日手] [other_draws: 千日手以外の引き分け]"
} */
struct SideTally {
    /* 局数 */
    std::size_t games = 0;
    /* 勝ち */
    std::size_t wins = 0;
    /* 負け */
    std::size_t losses = 0;
    /* 千日手 */
    std::size_t sennichite = 0;
    /* 千日手以外の引き分け */
    std::size_t other_draws = 0;
};

/* {
  "責務": "[SplitMetrics: 先後別の勝率・千日手率・負け率を別々に集計する（#356 の 24. Primary KPI）]",
  "処理": "[1: 結果ごとに先後の内訳へ数える] [2: 率は局数が 0 なら値を持たない（0 を仮定しない。#356）]",
  "フィールド": "[tallies: 先手と後手の内訳]",
  "副作用": "[record が内訳を書き換える]"
} */
class SplitMetrics {
  public:
    /* {
      "責務": "[record: 1局の結果を、指定した側の内訳へ数える]",
      "処理": "[1: 局数を1増やす] [2: 勝ち・負けを先後に応じて数える] [3: 千日手・千日手以外の引き分けを数える]",
      "引数": "[side: 集計する側] [outcome: 1局の結果]",
      "戻り値": "[なし]",
      "副作用": "[内訳を更新する]",
      "エラー": "[なし]"
    } */
    void record(Side side, GameOutcome outcome) noexcept;

    /* {
      "責務": "[tally: 指定した側の内訳を返す]",
      "処理": "[1: 内部の内訳を参照して返す]",
      "引数": "[side: 側]",
      "戻り値": "[tally: 内訳への参照]",
      "副作用": "[なし]",
      "エラー": "[なし]"
    } */
    [[nodiscard]] const SideTally& tally(Side side) const noexcept;

    /* {
      "責務": "[win_rate: 指定した側の勝率を返す]",
      "処理": "[1: 局数が 0 なら値なし] [2: 勝ち ÷ 局数 を返す]",
      "引数": "[side: 側]",
      "戻り値": "[rate: 勝率。局数が 0 なら値なし]",
      "副作用": "[なし]",
      "エラー": "[なし]"
    } */
    [[nodiscard]] std::optional<double> win_rate(Side side) const noexcept;

    /* {
      "責務": "[sennichite_rate: 指定した側の千日手率を返す]",
      "処理": "[1: 局数が 0 なら値なし] [2: 千日手 ÷ 局数 を返す]",
      "引数": "[side: 側]",
      "戻り値": "[rate: 千日手率。局数が 0 なら値なし]",
      "副作用": "[なし]",
      "エラー": "[なし]"
    } */
    [[nodiscard]] std::optional<double> sennichite_rate(Side side) const noexcept;

    /* {
      "責務": "[loss_rate: 指定した側の負け率を返す]",
      "処理": "[1: 局数が 0 なら値なし] [2: 負け ÷ 局数 を返す]",
      "引数": "[side: 側]",
      "戻り値": "[rate: 負け率。局数が 0 なら値なし]",
      "副作用": "[なし]",
      "エラー": "[なし]"
    } */
    [[nodiscard]] std::optional<double> loss_rate(Side side) const noexcept;

  private:
    /* 先手と後手の内訳（添字は Side の値） */
    std::array<SideTally, 2> tallies_{};
};

/* {
  "責務": "[side_name: 手番の側を表示用の機械名へ変換する]",
  "処理": "[1: Sente と Gote の固定の文字列を返す]",
  "引数": "[side: 側]",
  "戻り値": "[name: 機械名（静的な文字列）]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
[[nodiscard]] std::string_view side_name(Side side) noexcept;

/* {
  "責務": "[cycle_quality_name: サイクルの品質を表示用の機械名へ変換する]",
  "処理": "[1: 品質ごとの固定の文字列を返す]",
  "引数": "[quality: サイクルの品質]",
  "戻り値": "[name: 機械名（静的な文字列）]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
[[nodiscard]] std::string_view cycle_quality_name(CycleQuality quality) noexcept;

/* {
  "責務": "[objective_for_side: 手番の側と後手の方針から、評価で使う目的の重みを求める（先後非対称の切替）]",
  "処理": "[1: 先手は千日手の項を無効にし、通常の評価に任せる] [2: 後手は方針ごとの重みを返す] [3: Strict は w_draw が w_win より大きい]",
  "引数": "[side: 手番の側] [policy: 後手の千日手方針（先手では使わない）]",
  "戻り値": "[objective: 先後別の重み]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
[[nodiscard]] SideObjective objective_for_side(Side side, GoteDrawPolicy policy) noexcept;

/* {
  "責務": "[gote_utility: 後手の千日手志向の効用を求める（#356 の 10. 後手専用評価）]",
  "処理": "[1: 千日手の項が無効なら 0 を返し、通常の評価に任せる] [2: 入力の範囲を検査する] [3: w_draw・p_draw・w_win・p_win の和から w_loss・p_loss と危険項を引いた値を返す]",
  "引数": "[objective: 先後別の重み] [probabilities: 結果確率] [terms: 構造上の項]",
  "戻り値": "[utility: 後手の効用（千日手の項が無効なら 0）]",
  "副作用": "[なし]",
  "エラー": "[確率・項・重みが範囲外、または非有限なら std::invalid_argument]"
} */
[[nodiscard]] double gote_utility(const SideObjective& objective, const GoteProbabilities& probabilities,
                                  const GoteTerms& terms);

/* {
  "責務": "[cycle_quality_value: サイクルの品質値を求める（#356 の 8. CycleQuality）]",
  "処理": "[1: p_draw から p_loss_after_escape を引く] [2: Core が反則と判定した場合は kPerpetualCheckPenalty を引く]",
  "引数": "[observation: サイクルの観測値]",
  "戻り値": "[value: 品質値（大きいほどよい）]",
  "副作用": "[なし]",
  "エラー": "[確率が範囲外、または非有限なら std::invalid_argument]"
} */
[[nodiscard]] double cycle_quality_value(const CycleObservation& observation);

/* {
  "責務": "[classify_cycle: サイクルを FORCED・STABLE・FRAGILE・LOSING_CYCLE・ILLEGAL_PERPETUAL_CHECK のいずれかに分類する]",
  "処理": "[1: 反則なら IllegalPerpetualCheck] [2: p_loss_after_escape が p_draw より大きければ LosingCycle] [3: 逃げ手が無く p_draw が kForcedDrawThreshold 以上なら Forced] [4: 品質値が kStableCycleThreshold 以上なら Stable] [5: それ以外は Fragile]",
  "引数": "[observation: サイクルの観測値]",
  "戻り値": "[quality: 分類]",
  "副作用": "[なし]",
  "エラー": "[確率が範囲外、または非有限なら std::invalid_argument]"
} */
[[nodiscard]] CycleQuality classify_cycle(const CycleObservation& observation);

/* {
  "責務": "[draw_funnel_value: 千日手へ絞る漏斗の値を求める（#356 の 5. Draw Funnel）]",
  "処理": "[1: 各項の範囲を検査する] [2: reachability・cycle_stability・return_pressure の和から escape_quality・tactical_risk を引く]",
  "引数": "[terms: 漏斗の項]",
  "戻り値": "[value: 漏斗の値]",
  "副作用": "[なし]",
  "エラー": "[項が 0〜1 の範囲外、または非有限なら std::invalid_argument]"
} */
[[nodiscard]] double draw_funnel_value(const DrawFunnelTerms& terms);

/* {
  "責務": "[build_repetition_state: 局面の履歴から、現局面の出現回数と直前の同一局面までの手数を求める]",
  "処理": "[1: 履歴が空なら例外] [2: 現局面（末尾）と同じ鍵の出現回数を数える] [3: 直前の同一局面までの距離を求める]",
  "引数": "[history: 局面の鍵の履歴（古い順、末尾が現局面）]",
  "戻り値": "[state: 出現状態]",
  "副作用": "[なし]",
  "エラー": "[履歴が空なら std::invalid_argument]"
} */
[[nodiscard]] RepetitionState build_repetition_state(std::span<const std::uint64_t> history);

} /* namespace kadoka::ichiki_sennichite */
