#pragma once

/* {
  "責務": "Gaka の強さのガード preset（GAKA_PURE と GAKA_NEAR_EQUAL）と、そのガードつきの 1 手選択を提供する",
  "依存": ["kadoka_shogi_core（Position・Move・合法手生成）", "gaka の board_art_renderer・art_evaluator・art_selector"]
} */

#include "kadoka/gaka/art_evaluator.hpp"
#include "kadoka/gaka/art_selector.hpp"
#include "kadoka/gaka/board_art_renderer.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string_view>

namespace kadoka::gaka {

/* {
  "責務": "StrengthGuard: 将棋の強さをどこまで残すかの比較用 preset を表す（公式 identity は Art-first のため既定は Pure）",
  "補足": "Pure: 将棋の値を使わず ArtScore の最大を選ぶ（GAKA_PURE）。NearEqual: 将棋の最善手と epsilon 以内の手に候補を絞ってから ArtScore の最大を選ぶ（GAKA_NEAR_EQUAL）。GAKA_SURVIVAL は仕様が無いため未実装（Issue #370、doc/ai/tree/GAKA_V1.md の後続単位）"
} */
enum class StrengthGuard : std::uint8_t {
    Pure = 0,
    NearEqual,
};

/* {
  "責務": "ShogiValueFn: 局面で指す手の将棋側の値を返す関数（大きいほど良い。手番側の視点）",
  "引数": ["position: 手を指す前の局面", "move: 指す合法手"],
  "戻り値": "将棋側の値（有限の実数）",
  "補足": "値の求め方（探索・評価関数）は呼び出し側が決める。Gaka 側は値の大小だけを使う"
} */
using ShogiValueFn = std::function<double(const shogi::Position& position, const shogi::Move& move)>;

/* {
  "責務": "GuardedSelection: ガードつき 1 手選択の結果（通常の選択結果と、ガードを通った候補数）を保持する",
  "フィールド": ["selection: 選ばれた手と ArtScore などの内訳（SelectionResult）", "guard_candidates: ガードを通った候補数（Pure では合法手の数と同じ）"],
  "副作用": "なし",
  "エラー": "なし"
} */
struct GuardedSelection {
    SelectionResult selection{};
    std::size_t guard_candidates{0};
};

/* {
  "責務": "guard_preset_name: ガード preset の名前（GAKA_PURE・GAKA_NEAR_EQUAL）を返す",
  "処理": ["1: guard ごとの固定文字列を返す"],
  "引数": ["guard: ガード preset"],
  "戻り値": "preset 名（artifact と個体 ID の説明に使う）",
  "副作用": "なし",
  "エラー": "定義外の値は unknown を返す"
} */
[[nodiscard]] std::string_view guard_preset_name(StrengthGuard guard) noexcept;

/* {
  "責務": "select_guarded_painting: ガードの規則で候補を絞り、その中で手後の ArtScore が最大の手を選ぶ",
  "処理": ["1: 設定・epsilon・将棋値関数を検査する", "2: 合法手を生成する", "3: Pure なら全合法手を候補にする", "4: NearEqual なら各手の将棋値を求め、最大値から epsilon 以内の手を候補にする", "5: 候補の手後 ArtScore が最大の手を選ぶ（同点は先に出た手を残す）"],
  "引数": ["position: 現局面", "preset: 描画の preset", "config: 絵評価器の設定", "guard: ガード preset", "epsilon: NearEqual の許容差（0 以上の有限値。Pure では使わない）", "shogi_value: 将棋値関数（NearEqual では必須。Pure では空でよい）"],
  "戻り値": "GuardedSelection（合法手が無ければ move は nullopt、理由は no_legal_moves）",
  "副作用": "なし",
  "エラー": "設定・epsilon・将棋値関数が不正、または将棋値が有限でない時は std::invalid_argument"
} */
[[nodiscard]] GuardedSelection select_guarded_painting(const shogi::Position& position, RenderPreset preset,
                                                       const ArtEvaluatorConfig& config, StrengthGuard guard,
                                                       double epsilon, const ShogiValueFn& shogi_value);

} // namespace kadoka::gaka
