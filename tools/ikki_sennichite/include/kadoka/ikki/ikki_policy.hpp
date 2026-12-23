#pragma once

/*
{
  "責務": {
    "ikki_policy": "一揆千日の先後別の目的（先手は勝ち、後手は千日手）の切替、後手の効用、千日手サイクルの分類、着手の選択を Core に依存しない純粋関数として提供する"
  },
  "依存": ["標準ライブラリのみ"],
  "補足": [
    "千日手の判定（四回目の出現・連続王手の反則）は Core の adjudicate_repetition の結果を呼び出し側が RepetitionOutcome として渡す。この層は判定を作らない",
    "確率は呼び出し側が渡す P(win)・P(loss) を使う。P(draw) は履歴による決定的な 0 か 1 だけを使う（#356）",
    "数値（重み・閾値）はすべて仮の値（#356）。リーグ結果による自動調整の入口は IkkiConfig の差し替えとし、学習器は後続単位（#356）",
    "先手の効用には千日手への加点を入れない（#356 14 節）"
  ]
}
*/

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace kadoka::ikki {

/*
{
  "責務": { "Objective": "手番側の目的を表す。先手は勝ち、後手は千日手到達を主目的にする" },
  "補足": ["先後は対局開始時に固定し、途中で変えない（#356 完了条件 side-conditional objective router）"]
}
*/
enum class Objective : std::uint8_t {
    WinSeeking,
    RepetitionSeeking,
};

/*
{
  "責務": { "SennichiteMode": "後手の千日手目的で、強制勝ちが明白な局面の扱いを表す" },
  "補足": [
    "Strict は w_draw > w_win により、千日手を勝ちより優先する（公式の既定は Strict 寄り）",
    "Practical は勝ちの確率が practical_win_threshold 以上の手を先に選び、それ以外は千日手を優先する",
    "先手の目的では mode を使わない"
  ]
}
*/
enum class SennichiteMode : std::uint8_t {
    Strict,
    Practical,
};

/*
{
  "責務": { "RepetitionOutcome": "着手の結果として Core が判定した千日手の状態を、手番側の視点で表す" },
  "補足": [
    "None は千日手にならない。Draw は通常の千日手（指し直し）。MoverWins は相手が連続王手で負ける。MoverLoses は手番側が連続王手で負ける（反則）",
    "MoverLoses は手番側が連続王手をかけていた場合だけ起こる。通常の引き分けとして扱わない"
  ]
}
*/
enum class RepetitionOutcome : std::uint8_t {
    None,
    Draw,
    MoverWins,
    MoverLoses,
};

/*
{
  "責務": { "CycleQuality": "千日手サイクルの質を5種に分類する（#356 8 節）" },
  "補足": [
    "IllegalPerpetualCheck は連続王手の反則。通常の引き分けとして狙わない",
    "分類の閾値は IkkiConfig の仮の値（#356）"
  ]
}
*/
enum class CycleQuality : std::uint8_t {
    Forced,
    Stable,
    Fragile,
    LosingCycle,
    IllegalPerpetualCheck,
};

/*
{
  "責務": { "IkkiConfig": "一揆千日の重みと閾値を表す。すべて仮の値であり、リーグ結果による調整の入口になる（#356）" },
  "フィールド": {
    "w_draw": "千日手の重み（後手）。仮の値 1.0 （#356）",
    "w_win": "勝ちの重み（後手）。仮の値 0.8 （#356）。STRICT では w_draw より小さい必要がある",
    "w_loss": "負けの重み（後手）。仮の値 1.0 （#356）",
    "perpetual_penalty": "手番側が連続王手で負ける反則の罰。仮の値 10.0 （#356）",
    "practical_win_threshold": "PRACTICAL で勝ちを優先する勝ちの確率の下限。仮の値 0.6 （#356）",
    "forced_draw_threshold": "Forced と分類する千日手の確率の下限。仮の値 0.9 （#356）",
    "stable_draw_threshold": "Stable と分類する千日手の確率の下限。仮の値 0.6 （#356）",
    "losing_cycle_threshold": "LosingCycle と分類する脱出後の負けの確率の下限。仮の値 0.5 （#356）"
  },
  "補足": ["すべての値は 0 以上 1 以下（perpetual_penalty を除く）。範囲外は invalid_argument"]
}
*/
struct IkkiConfig {
    double w_draw = 1.0;                  // #356 仮の値
    double w_win = 0.8;                   // #356 仮の値
    double w_loss = 1.0;                  // #356 仮の値
    double perpetual_penalty = 10.0;      // #356 仮の値
    double practical_win_threshold = 0.6; // #356 仮の値
    double forced_draw_threshold = 0.9;   // #356 仮の値
    double stable_draw_threshold = 0.6;   // #356 仮の値
    double losing_cycle_threshold = 0.5;  // #356 仮の値
};

/*
{
  "責務": { "IkkiCandidate": "1つの合法手の判定結果（千日手の状態と、非千日手時の勝ち・負けの確率）を表す" },
  "フィールド": {
    "move": "USI 表記の手（trace 用の表示）",
    "repetition": "Core が判定した千日手の状態（手番側の視点）",
    "win": "着手後の局面の手番側の P(win)。repetition が None のときだけ使う（0 以上 1 以下）",
    "loss": "着手後の局面の手番側の P(loss)。repetition が None のときだけ使う（0 以上 1 以下）"
  },
  "補足": ["repetition が Draw・MoverWins・MoverLoses のときは win と loss を無視する"]
}
*/
struct IkkiCandidate {
    std::string move{};
    RepetitionOutcome repetition = RepetitionOutcome::None;
    double win = 0.0;
    double loss = 0.0;
};

/*
{
  "責務": { "CycleFacts": "サイクルの分類に使う事実（反則の有無・千日手の確率・脱出後の負けの確率）を表す" },
  "フィールド": {
    "illegal_perpetual": "連続王手の反則が含まれるか",
    "p_draw": "千日手になる確率（0 以上 1 以下）",
    "p_loss_after_escape": "相手が抜けた後に負ける確率（0 以上 1 以下）"
  }
}
*/
struct CycleFacts {
    bool illegal_perpetual = false;
    double p_draw = 0.0;
    double p_loss_after_escape = 0.0;
};

/*
{
  "責務": { "IkkiChoice": "着手選択の結果（選んだ候補の位置と効用）を表す" },
  "フィールド": {
    "index": "選んだ候補の位置。候補が無いときは empty",
    "utility": "選んだ候補の効用。候補が無いときは 0"
  }
}
*/
struct IkkiChoice {
    std::optional<std::size_t> index{};
    double utility = 0.0;
};

/*
{
  "責務": {
    "objective_for_side": "先後の別から手番側の目的を決める（先手は WinSeeking、後手は RepetitionSeeking）"
  },
  "処理": ["1: 先手なら WinSeeking を返す", "2: 後手なら RepetitionSeeking を返す"],
  "引数": { "is_sente": "先手（Black）なら true" },
  "戻り値": { "Objective": "手番側の目的" },
  "補足": ["先後の切替は対局開始時の先後で決まり、局面の途中では変わらない"]
}
*/
[[nodiscard]] Objective objective_for_side(bool is_sente);

/*
{
  "責務": {
    "validate_config": "重みと閾値の範囲を検査する"
  },
  "処理": [
    "1: 確率の閾値と重み（perpetual_penalty を除く）が 0 以上 1 以下かを確かめる",
    "2: perpetual_penalty が 0 以上かを確かめる"
  ],
  "引数": { "config": "検査する設定" },
  "戻り値": { "なし": "範囲外のときは例外を送出する" },
  "エラー": { "invalid_argument": "範囲外の値がある場合" }
}
*/
void validate_config(const IkkiConfig& config);

/*
{
  "責務": {
    "sente_utility": "先手の効用（P(win) - P(loss)）を返す。千日手への加点は入れない"
  },
  "処理": [
    "1: 千日手（Draw）は 0 とする（加点なし）",
    "2: MoverWins は +1、MoverLoses は -1 とする",
    "3: None は candidate の win と loss の差を返す"
  ],
  "引数": {
    "candidate": "判定済みの合法手",
    "config": "設定（検査のみに使う）"
  },
  "戻り値": { "double": "先手の効用" },
  "エラー": { "invalid_argument": "確率が範囲外、または config が不正の場合" }
}
*/
[[nodiscard]] double sente_utility(const IkkiCandidate& candidate, const IkkiConfig& config);

/*
{
  "責務": {
    "gote_utility": "後手の効用（w_draw・w_win・w_loss と反則の罰）を返す。千日手を主目的にする"
  },
  "処理": [
    "1: Draw は draw=1、win=0、loss=0 とする",
    "2: MoverWins は win=1、loss=0 とする",
    "3: MoverLoses は loss=1 とし、perpetual_penalty を引く（連続王手の反則を通常の引き分けとして扱わない）",
    "4: None は candidate の win と loss を使う",
    "5: w_draw*draw + w_win*win - w_loss*loss - 反則の罰 を返す"
  ],
  "引数": {
    "candidate": "判定済みの合法手",
    "config": "重みと閾値"
  },
  "戻り値": { "double": "後手の効用" },
  "エラー": { "invalid_argument": "確率が範囲外、または config が不正の場合" }
}
*/
[[nodiscard]] double gote_utility(const IkkiCandidate& candidate, const IkkiConfig& config);

/*
{
  "責務": {
    "ikki_utility": "目的に応じて先手または後手の効用を返す"
  },
  "処理": ["1: WinSeeking なら sente_utility を返す", "2: RepetitionSeeking なら gote_utility を返す"],
  "引数": {
    "objective": "手番側の目的",
    "candidate": "判定済みの合法手",
    "config": "重みと閾値"
  },
  "戻り値": { "double": "効用" },
  "エラー": { "invalid_argument": "確率が範囲外、または config が不正の場合" }
}
*/
[[nodiscard]] double ikki_utility(Objective objective, const IkkiCandidate& candidate, const IkkiConfig& config);

/*
{
  "責務": {
    "classify_cycle": "千日手サイクルを5種に分類する（FORCED・STABLE・FRAGILE・LOSING_CYCLE・ILLEGAL_PERPETUAL_CHECK）"
  },
  "処理": [
    "1: 反則を含むなら IllegalPerpetualCheck",
    "2: 脱出後の負けが losing_cycle_threshold 以上なら LosingCycle",
    "3: 千日手の確率が forced_draw_threshold 以上なら Forced",
    "4: 千日手の確率が stable_draw_threshold 以上なら Stable",
    "5: それ以外は Fragile"
  ],
  "引数": {
    "facts": "サイクルの事実",
    "config": "閾値"
  },
  "戻り値": { "CycleQuality": "分類結果" },
  "エラー": { "invalid_argument": "確率が範囲外、または config が不正の場合" }
}
*/
[[nodiscard]] CycleQuality classify_cycle(const CycleFacts& facts, const IkkiConfig& config);

/*
{
  "責務": {
    "cycle_quality_value": "CycleQuality = P(draw) - P(loss after escape) - 反則の罰 を返す"
  },
  "処理": ["1: p_draw - p_loss_after_escape を求める", "2: 反則があれば perpetual_penalty を引く"],
  "引数": {
    "facts": "サイクルの事実",
    "config": "反則の罰"
  },
  "戻り値": { "double": "サイクルの質の値" },
  "エラー": { "invalid_argument": "確率が範囲外、または config が不正の場合" }
}
*/
[[nodiscard]] double cycle_quality_value(const CycleFacts& facts, const IkkiConfig& config);

/*
{
  "責務": {
    "choose_ikki_move": "目的と千日手の扱いに従い、効用が最大の候補を選ぶ"
  },
  "処理": [
    "1: 設定を検査する。Strict の後手では w_draw > w_win を確かめる",
    "2: 候補が空なら empty を返す",
    "3: 各候補の効用を求める",
    "4: Practical の後手では、勝ちが明白な候補（MoverWins か P(win) >= practical_win_threshold）を先に並べる",
    "5: 順位（明白な勝ち、効用）が最大の候補を選ぶ。同点は先に並んだ候補"
  ],
  "引数": {
    "objective": "手番側の目的",
    "mode": "後手の千日手の扱い",
    "candidates": "判定済みの合法手（並びは合法手の生成順）",
    "config": "重みと閾値"
  },
  "戻り値": { "IkkiChoice": "選んだ候補の位置と効用" },
  "エラー": { "invalid_argument": "設定が不正、Strict で w_draw <= w_win、または確率が範囲外の場合" },
  "補足": ["同じ入力なら同じ結果になる。乱数は使わない"]
}
*/
[[nodiscard]] IkkiChoice choose_ikki_move(Objective objective, SennichiteMode mode,
                                          std::span<const IkkiCandidate> candidates, const IkkiConfig& config);

} // namespace kadoka::ikki
