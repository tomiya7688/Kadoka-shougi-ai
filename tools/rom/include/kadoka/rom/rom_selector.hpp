#pragma once

// メタルスライムのロムの選択規則（基準評価の下限 Progress Floor の内で ROM スコアが最大の手を選ぶ）を提供する。
// 依存: 標準ライブラリのみ

#include <cstddef>
#include <optional>
#include <span>

namespace kadoka::rom {

/*
{
  "責務": { "RomCandidate": "選択の候補1手（元の合法手の添字・基準評価・ROM スコア）を表す" },
  "フィールド": {
    "index": "合法手の並びの添字（同点の決着に使う）",
    "base_score_cp": "基準評価（手番側視点のセンチポーン）",
    "rom_score": "ROM スコア（有限）"
  }
}
*/
struct RomCandidate {
    std::size_t index{0};
    int base_score_cp{0};
    double rom_score{0.0};
};

/*
{
  "責務": { "select_rom_index": "Progress Floor（基準評価の最大から epsilon_cp 以内）の候補の中で ROM スコアが最大の添字を選ぶ" },
  "処理": [
    "epsilon_cp が負なら拒否する",
    "ROM スコアが非有限なら拒否する",
    "候補が空なら nullopt を返す",
    "基準評価の最大値を求め、最大 - epsilon_cp 以上の候補だけを残す",
    "ROM スコアが最大の候補を選ぶ（同点は index の小さい方）"
  ],
  "引数": {
    "candidates": "候補の列",
    "epsilon_cp": "基準評価の下限の許容差（センチポーン。0 以上）"
  },
  "戻り値": { "index": "選んだ候補の index。候補が空なら nullopt" },
  "副作用": {},
  "エラー": { "invalid_argument": "epsilon_cp が負、または rom_score が非有限" }
}
*/
[[nodiscard]] std::optional<std::size_t> select_rom_index(std::span<const RomCandidate> candidates, int epsilon_cp);

} // namespace kadoka::rom
