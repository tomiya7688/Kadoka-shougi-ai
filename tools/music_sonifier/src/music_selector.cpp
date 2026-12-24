#include "kadoka/music/music_selector.hpp"

#include <cstddef>
#include <optional>
#include <span>
#include <string>

namespace kadoka::music {

/*
{
  "責務": { "select_music_move": "候補ごとに1手追加した音列の点を求め、合計点が最も高い候補を選ぶ" },
  "処理": [
    "1: 終局なら Terminal を返す",
    "2: 候補が空なら NoCandidates を返す",
    "3: 候補ごとに state の複製へ append_move し、拒否なら Rejected を返す（state は変えない）",
    "4: 複製の score の合計点を候補ごとに記録する",
    "5: 合計点が最も高い候補を選ぶ。同点は先頭を選ぶ"
  ],
  "引数": [
    "state: 現在の音列の状態（変更しない）",
    "candidates: 合法手から作った候補の着手（手数は state の次の手数）",
    "preset: Sonifier の写像",
    "terminal: 局面が終局か"
  ],
  "戻り値": ["MusicSelection: 選んだ候補と各候補の点、または理由"],
  "副作用": ["なし"],
  "エラー": ["例外は投げない。拒否と終局は戻り値で返す"],
  "補足": ["1手先のみを評価する。多手先の探索は含まない"]
}
*/
MusicSelection select_music_move(const MusicState& state, std::span<const MoveEvent> candidates,
                                 const SonifierPreset& preset, const bool terminal) {
    MusicSelection result;
    // 終局では着手を選ばない
    if (terminal) {
        result.status = SelectionStatus::Terminal;
        return result;
    }
    // 候補が無ければ選べない
    if (candidates.empty()) {
        result.status = SelectionStatus::NoCandidates;
        return result;
    }

    std::optional<std::size_t> best;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        // 状態を変えないため、候補ごとに複製へ追加する
        MusicState trial = state;
        if (const auto error = trial.append_move(candidates[i], preset)) {
            result.status = SelectionStatus::Rejected;
            result.totals.clear();
            result.error = "候補 " + std::to_string(i) + ": " + *error;
            return result;
        }
        const MusicScoreBreakdown breakdown = trial.score();
        result.totals.push_back(breakdown.total);
        // 同点は先に見つけた候補を残す（厳密な大小比較）
        if (!best || breakdown.total > result.totals[*best]) {
            best = i;
            result.score = breakdown;
        }
    }

    result.status = SelectionStatus::Selected;
    result.index = *best;
    return result;
}

} // namespace kadoka::music
