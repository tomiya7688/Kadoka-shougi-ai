#pragma once

#include <cstddef>
#include <span>
#include <vector>

namespace kadoka::opponent_probing {

/*
{
  "責務": { "ProbeCandidate": "1つの候補手について、強さ（勝つための評価）と情報価値（相手の型を知る度合い）を保持する" },
  "フィールド": {
    "strength": "強さ。勝ち易さを表す [0,1] の正規化値（Core の評価を呼び出し側が写す）",
    "information": "情報価値。相手の反応から相手モデルの不確かさが減る度合いを表す [0,1] の正規化値"
  },
  "補足": [
    "相手モデルの推定と情報価値の算出は本モジュールの範囲外（未実装。依存: 対局評価 / Core、#286）",
    "値は有限値でなければならない。範囲外の値は validate_candidates で拒否する"
  ]
}
*/
struct ProbeCandidate {
    double strength = 0.0;
    double information = 0.0;
};

/*
{
  "責務": { "SelectionResult": "重み付き選択で選ばれた候補の添字と、その混合スコアを保持する" },
  "フィールド": {
    "index": "選ばれた候補の入力列上の添字（0 始まり）",
    "score": "選ばれた候補の混合スコア（(1 - weight) * strength + weight * information）"
  }
}
*/
struct SelectionResult {
    std::size_t index = 0;
    double score = 0.0;
};

/*
{
  "責務": { "validate_weight": "探り手の重みが 0 以上 1 以下の有限値かを確かめる" },
  "処理": [
    "重みが NaN または無限大なら拒否する",
    "重みが 0 未満または 1 より大きければ拒否する"
  ],
  "引数": { "weight": "探り手の重み（情報価値の寄与の割合）" },
  "戻り値": {},
  "副作用": { "状態": "なし" },
  "エラー": { "std::invalid_argument": "重みが [0,1] の有限値でない" },
  "補足": [
    "重み 0 は強さだけで選ぶ（探らない）、重み 1 は情報価値だけで選ぶ（強さを見ない）を表す",
    "NaN は比較で偽になるため、範囲を否定ではなく肯定の形で書いて拒否する"
  ]
}
*/
void validate_weight(double weight);

/*
{
  "責務": { "validate_candidates": "候補の列が空でなく、各候補の強さと情報価値が [0,1] の有限値かを確かめる" },
  "処理": [
    "候補が 1 つも無ければ拒否する",
    "各候補の strength と information が有限値で [0,1] の範囲にあるかを順に確かめる"
  ],
  "引数": { "candidates": "検査する候補の列" },
  "戻り値": {},
  "副作用": { "状態": "なし" },
  "エラー": {
    "std::invalid_argument": "候補が空、または強さ・情報価値が [0,1] の有限値でない"
  }
}
*/
void validate_candidates(std::span<const ProbeCandidate> candidates);

/*
{
  "責務": { "blended_score": "候補 1 つの強さと情報価値を重みで混ぜた混合スコアを返す" },
  "処理": [
    "強さに (1 - weight) を掛ける",
    "情報価値に weight を掛ける",
    "両者を足して返す"
  ],
  "引数": {
    "candidate": "混合する候補（値は validate_candidates で確かめ済みであること）",
    "weight": "探り手の重み。[0,1] の範囲であること"
  },
  "戻り値": { "score": "混合スコア。[0,1] の範囲に入る" },
  "副作用": { "状態": "なし" },
  "エラー": { "std::invalid_argument": "weight が [0,1] の有限値でない" },
  "補足": [
    "weight が 0 なら strength と完全に一致し、1 なら information と完全に一致する（浮動小数の誤差を生じない）"
  ]
}
*/
[[nodiscard]] double blended_score(const ProbeCandidate& candidate, double weight);

/*
{
  "責務": { "select_weighted": "強さと情報価値を重みで混ぜ、混合スコアが最大の候補を選ぶ" },
  "処理": [
    "重みと候補の値を検査する",
    "先頭の候補を最良の初期値とする",
    "以降の候補を順に見て、混合スコアが大きいもの、または同点で強さが大きいものに置き換える",
    "同点かつ強さも同じなら先に見た候補（添字の小さい候補）を残す"
  ],
  "引数": {
    "candidates": "選択の対象となる候補の列（空不可）",
    "weight": "探り手の重み（[0,1]）"
  },
  "戻り値": { "result": "選ばれた候補の添字と混合スコア" },
  "副作用": { "状態": "なし。入力は変更しない" },
  "エラー": {
    "std::invalid_argument": "重みが [0,1] の有限値でない、候補が空、または候補の値が範囲外"
  },
  "補足": [
    "同じ入力なら必ず同じ結果を返す（乱数を使わない）",
    "同点の判定は浮動小数の厳密な比較で行う。混合スコアは同じ式で計算するため、同じ入力では誤差が出ない"
  ]
}
*/
[[nodiscard]] SelectionResult select_weighted(std::span<const ProbeCandidate> candidates, double weight);

/*
{
  "責務": { "ProbeBudget": "探りの回数の上限と、最良の強さからの許容する強さの低下幅を保持する（勝率を犠牲にした過剰な探りを防ぐ制約）" },
  "フィールド": {
    "max_probes": "探り手を選べる回数の上限。0 なら探らない。既定値は default_max_probes（仮の値 #286）。",
    "max_strength_loss": "選ぶ候補の強さが最良の強さから下がってよい幅 [0,1]。既定値は default_max_strength_loss（仮の値 #286）。"
  },
  "補足": [
    "本構造体は値を持たない。値の妥当性は validate_budget で確かめる",
    "探りの回数は呼び出し側が数えて probes_used として渡す（本モジュールは状態を持たない）"
  ]
}
*/
struct ProbeBudget {
    std::size_t max_probes;
    double max_strength_loss;
};

/*
{
  "責務": { "validate_budget": "探りの予算が妥当か（強さの低下幅が [0,1] の有限値か）を確かめる" },
  "処理": ["max_strength_loss が有限値かつ [0,1] の範囲にあるかを肯定の形で確かめる", "max_probes は任意の値を許す（0 は探らない）"],
  "引数": { "budget": "検査する探りの予算" },
  "戻り値": {},
  "副作用": { "状態": "なし" },
  "エラー": { "std::invalid_argument": "max_strength_loss が [0,1] の有限値でない" }
}
*/
void validate_budget(const ProbeBudget& budget);

/*
{
  "責務": { "select_within_budget": "重み付き選択の結果を探りの予算で制限し、予算を超える探りの代わりに最も強い候補を返す" },
  "処理": [
    "重み・候補・予算を検査する",
    "強さが最大の候補（同点なら添字の小さい候補）を最強の候補とする",
    "探りの回数が上限に達していれば、最強の候補を返す",
    "select_weighted の結果の強さが最良の強さから max_strength_loss を超えて下がるなら、最強の候補を返す",
    "それ以外は select_weighted の結果を返す"
  ],
  "引数": {
    "candidates": "選択の対象となる候補の列（空不可）",
    "weight": "探り手の重み（[0,1]）",
    "budget": "探りの予算（回数の上限と強さの低下幅の上限）",
    "probes_used": "これまでに探りを行った回数"
  },
  "戻り値": { "result": "選ばれた候補の添字と混合スコア（最強の候補を返した時も同じ重みで求めた混合スコア）" },
  "副作用": { "状態": "なし。入力は変更しない" },
  "エラー": {
    "std::invalid_argument": "重み・候補・予算のいずれかが範囲外"
  },
  "補足": [
    "強さの低下幅が max_strength_loss と等しい候補は許す（境界を含む）",
    "同じ入力なら必ず同じ結果を返す（乱数を使わない）"
  ]
}
*/
[[nodiscard]] SelectionResult select_within_budget(std::span<const ProbeCandidate> candidates, double weight,
                                                   const ProbeBudget& budget, std::size_t probes_used);

/*
{
  "責務": { "default_probe_weight": "探り手の重みの既定値を与える定数（仮の値。対局評価で測るまでの暫定値（#286）" },
  "補足": [
    "仮の値（Issue #286）。0.1 は情報価値を 1 割だけ混ぜ、強さを主とするため",
    "重み 0 は探らないため既定値には採らない（探りの研究が成立しない）。退けた案は doc/ai/DUAL_CONTROL_PROBING_V1.md に書く"
  ]
}
*/
inline constexpr double default_probe_weight = 0.1; // 仮の値 #286

/*
{
  "責務": { "default_max_probes": "1 局あたりの探り手の回数の上限の既定値を与える定数（仮の値。対局評価で測るまでの暫定値（#286）" },
  "補足": ["仮の値（Issue #286）。3 回は探りを少数に限り、勝率への影響を抑えるため"]
}
*/
inline constexpr std::size_t default_max_probes = 3; // 仮の値 #286

/*
{
  "責務": { "default_max_strength_loss": "探る時に許す強さの低下幅の上限の既定値を与える定数（仮の値。対局評価で測るまでの暫定値（#286）" },
  "補足": ["仮の値（Issue #286）。0.05 は強さの 5 ポイント以内の低下に限るため"]
}
*/
inline constexpr double default_max_strength_loss = 0.05; // 仮の値 #286

/*
{
  "責務": { "default_probe_budget": "既定値の定数から探りの予算を作って返す" },
  "処理": ["default_max_probes と default_max_strength_loss を入れた ProbeBudget を返す"],
  "引数": {},
  "戻り値": { "budget": "既定値の探りの予算（validate_budget を通る）" },
  "副作用": { "状態": "なし" },
  "エラー": {},
  "補足": ["既定値は仮の値（Issue #286）。本関数は値の根拠を持たない"]
}
*/
[[nodiscard]] ProbeBudget default_probe_budget();

/*
{
  "責務": { "pareto_front": "強さと情報価値のトレードオフで、他のどの候補にも両方で劣らない候補（パレート最適）の添字を返す" },
  "処理": [
    "候補の値を検査する",
    "各候補 i について、強さ・情報価値の両方が以上で、どちらかが厳密に大きい候補 j が存在しなければ i を残す",
    "残した添字を入力列の順に並べて返す"
  ],
  "引数": { "candidates": "比較する候補の列（空不可）" },
  "戻り値": { "indices": "非劣な候補の添字の列（昇順）。少なくとも 1 つ含む" },
  "副作用": { "状態": "なし。入力は変更しない" },
  "エラー": { "std::invalid_argument": "候補が空、または候補の値が範囲外" },
  "補足": [
    "完全に同じ値の候補はどちらも残す（互いに厳密な優越ではないため）",
    "重みを動かして得られる選択肢のうち、どの重みでも選ばれ得る候補の範囲を研究する材料になる"
  ]
}
*/
[[nodiscard]] std::vector<std::size_t> pareto_front(std::span<const ProbeCandidate> candidates);

} // namespace kadoka::opponent_probing
