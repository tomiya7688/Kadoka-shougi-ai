#include "kadoka/rom/rom_selector.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace kadoka::rom {

/*
{
  "責務": { "select_rom_index": "Progress Floor の内で ROM スコアが最大の添字を選ぶ" },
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
std::optional<std::size_t> select_rom_index(std::span<const RomCandidate> candidates, const int epsilon_cp) {
    if (epsilon_cp < 0)
        throw std::invalid_argument("rom: epsilon_cp must be non-negative");
    for (const RomCandidate& candidate : candidates) {
        if (!std::isfinite(candidate.rom_score))
            throw std::invalid_argument("rom: rom_score must be finite");
    }
    if (candidates.empty())
        return std::nullopt;

    // 基準評価の最大値から許容差を引いた値を下限にする
    int best_base = candidates.front().base_score_cp;
    for (const RomCandidate& candidate : candidates)
        best_base = std::max(best_base, candidate.base_score_cp);
    const long long floor_cp = static_cast<long long>(best_base) - static_cast<long long>(epsilon_cp);

    // 下限以上の候補の中で ROM スコアが最大のものを選ぶ（同点は元の添字が小さい方）
    std::optional<RomCandidate> chosen;
    for (const RomCandidate& candidate : candidates) {
        if (static_cast<long long>(candidate.base_score_cp) < floor_cp)
            continue;
        if (!chosen.has_value() || candidate.rom_score > chosen->rom_score ||
            (candidate.rom_score == chosen->rom_score && candidate.index < chosen->index)) {
            chosen = candidate;
        }
    }
    // 最大の基準評価を持つ候補は必ず下限を満たすため、ここには到達しない
    if (!chosen.has_value())
        throw std::logic_error("rom: no candidate satisfies the progress floor");
    return chosen->index;
}

} // namespace kadoka::rom
