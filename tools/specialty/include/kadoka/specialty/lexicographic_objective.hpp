#pragma once

/*
{
  "責務": "辞書順目的関数（負けない > 勝つ > 相手に判断を要求する）の純粋な選択部を提供する。局面や評価器に依存しない",
  "依存": "標準ライブラリのみ。損失リスク・勝ち・圧力の各値は呼び出し側が算出して渡す"
}
*/

#include <cstddef>
#include <span>
#include <vector>

namespace kadoka::specialty {

/*
{
  "責務": "LexicographicCandidate: 合法手1つ分の辞書順比較に使う3つの成分と、最後の同点解消用の副次値を表す",
  "フィールド": {
    "loss_risk": "負けやすさ（[0,1]。小さいほど負けにくい）。不確かさ調整済みの値を渡す",
    "win_value": "勝ちへの近さ（[-1,1]。大きいほど勝ちに近い）",
    "pressure": "相手へ判断を要求する度合い（[0,1]。大きいほど良い）",
    "secondary": "副次的な局面評価（有限。大きいほど良い。最後の同点解消に使う）"
  },
  "副作用": "なし",
  "エラー": "範囲外・非有限の値は select_lexicographic が invalid_argument を投げる"
}
*/
struct LexicographicCandidate {
    double loss_risk{0.0};
    double win_value{0.0};
    double pressure{0.0};
    double secondary{0.0};
};

/*
{
  "責務": "LexicographicProfile: 辞書順の各段の閾値と同程度（epsilon）の幅を表す。値は呼び出し側が実測から決める（既定値は持たない）",
  "フィールド": {
    "risk_gate": "負けにくさの足切り。loss_risk がこの値を超える候補は次段へ送らない（[0,1]）",
    "risk_epsilon": "最も負けにくい候補からこの幅以内を同程度とみなす（>= 0）",
    "win_epsilon": "最も勝ちに近い候補からこの幅以内を同程度とみなす（>= 0）",
    "pressure_epsilon": "最も圧力の高い候補からこの幅以内を同程度とみなす（>= 0）"
  },
  "副作用": "なし",
  "エラー": "範囲外・非有限の値は select_lexicographic が invalid_argument を投げる"
}
*/
struct LexicographicProfile {
    double risk_gate{0.0};
    double risk_epsilon{0.0};
    double win_epsilon{0.0};
    double pressure_epsilon{0.0};
};

/*
{
  "責務": "LexicographicMode: 辞書順選択の結果が通常選択か、全候補が足切りを超えたための least-bad 接続かを表す",
  "値": {
    "Normal": "足切りを通過した候補から辞書順で選んだ",
    "LeastBad": "全候補が足切りを超えたため、最も負けにくい候補を選んだ（#15 の least-bad helper へ接続する口）"
  }
}
*/
enum class LexicographicMode { Normal, LeastBad };

/*
{
  "責務": "LexicographicDecision: 辞書順選択の結果（選んだ添字と各段の生き残り集合）を表す。集合は添字の昇順",
  "フィールド": {
    "mode": "選択の種類",
    "selected": "選んだ候補の添字",
    "safe_set": "負けにくさの段を通過した添字（LeastBad のときは空）",
    "win_set": "勝ちの段を通過した添字（LeastBad のときは空）",
    "pressure_set": "圧力の段を通過した添字（LeastBad のときは空）"
  },
  "副作用": "なし",
  "エラー": "なし"
}
*/
struct LexicographicDecision {
    LexicographicMode mode{LexicographicMode::Normal};
    std::size_t selected{0};
    std::vector<std::size_t> safe_set{};
    std::vector<std::size_t> win_set{};
    std::vector<std::size_t> pressure_set{};
};

/*
{
  "責務": "validate_lexicographic_input: 候補と閾値が辞書順選択の前提（有限・範囲内・空でない）を満たすかを検査する",
  "処理": [
    "1: 候補が空でないか確かめる",
    "2: 各候補の loss_risk が [0,1]、win_value が [-1,1]、pressure が [0,1]、secondary が有限かを否定形で確かめる",
    "3: profile の risk_gate が [0,1]、各 epsilon が有限かつ 0 以上かを否定形で確かめる"
  ],
  "引数": {
    "candidates": "辞書順で比べる候補の列",
    "profile": "閾値と epsilon"
  },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件を満たさなければ invalid_argument"
}
*/
void validate_lexicographic_input(std::span<const LexicographicCandidate> candidates,
                                  const LexicographicProfile& profile);

/*
{
  "責務": "select_lexicographic: 負けない、勝つ、相手に判断を要求するの順で候補を絞り、1手を決定的に選ぶ",
  "処理": [
    "1: validate_lexicographic_input で入力を検査する",
    "2: 最小の loss_risk を求め、risk_gate を超えていれば LeastBad とし、最小の loss_risk の候補（同値は添字の小さい方）を選んで返す",
    "3: 最小の loss_risk から risk_epsilon 以内かつ risk_gate 以下の候補を safe_set とする（負けない段）",
    "4: safe_set の中で最大の win_value から win_epsilon 以内の候補を win_set とする（勝つ段）",
    "5: win_set の中で最大の pressure から pressure_epsilon 以内の候補を pressure_set とする（判断を要求する段）",
    "6: pressure_set の中で secondary が最大の候補を選ぶ（同値は添字の小さい方）"
  ],
  "引数": {
    "candidates": "合法手ごとの成分の列（空不可）",
    "profile": "閾値と epsilon"
  },
  "戻り値": "decision: 選んだ添字と各段の生き残り集合",
  "副作用": "なし",
  "エラー": "validate_lexicographic_input の条件を満たさなければ invalid_argument"
}
*/
[[nodiscard]] LexicographicDecision select_lexicographic(std::span<const LexicographicCandidate> candidates,
                                                         const LexicographicProfile& profile);

} // namespace kadoka::specialty
