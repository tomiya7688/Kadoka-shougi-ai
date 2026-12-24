#include "kadoka/music/music_selector.hpp"

#include <algorithm>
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

namespace {

/*
{
  "責務": { "score_line": "候補の着手と1つの手順を音列の複製へ順に追加し、その点を求める" },
  "処理": [
    "1: state の複製へ first を追加し、拒否なら理由を返す",
    "2: 手順の各着手を順に追加し、拒否なら理由を返す",
    "3: 複製の合計点を total へ書く"
  ],
  "引数": [
    "state: 現在の音列の状態（変更しない）",
    "first: 候補の着手",
    "continuation: 後に続く手順（空なら候補だけ）",
    "preset: Sonifier の写像",
    "total: 手順を追加した後の合計点（出力）"
  ],
  "戻り値": ["std::optional<std::string>: 拒否理由。妥当なら empty"],
  "副作用": ["total へ書き込む。state は変えない"],
  "エラー": ["例外は投げない。拒否は戻り値で返す"]
}
*/
std::optional<std::string> score_line(const MusicState& state, const MoveEvent& first,
                                      std::span<const MoveEvent> continuation, const SonifierPreset& preset,
                                      int& total) {
    // 状態を変えないため、複製へ順に追加する
    MusicState trial = state;
    if (auto error = trial.append_move(first, preset))
        return error;
    for (const MoveEvent& event : continuation) {
        if (auto error = trial.append_move(event, preset))
            return error;
    }
    total = trial.score().total;
    return std::nullopt;
}

} // namespace

/*
{
  "責務": { "select_music_line": "候補ごとに先の手順を音列へ追加して点を求め、集約点が最も高い候補を選ぶ多手先の純粋な着手選択を提供する" },
  "処理": [
    "1: 終局なら Terminal を返す",
    "2: 候補が空なら NoCandidates を返す",
    "3: 候補ごとに、手順ごとに score_line で点を求め、拒否なら Rejected を返す",
    "4: 手順が空の候補は候補だけの点を1つの手順とみなし、Best は最大、Mean は整数の平均で集約する",
    "5: 集約点が最も高い候補を選ぶ。同点は先頭を選ぶ"
  ],
  "引数": [
    "state: 現在の音列の状態（変更しない）",
    "candidates: 候補ごとの着手と後続の手順の集合",
    "preset: Sonifier の写像",
    "terminal: 局面が終局か",
    "aggregate: 手順の点のまとめ方"
  ],
  "戻り値": ["LineSelection: 選んだ候補と集約点、または理由"],
  "副作用": ["なし"],
  "エラー": ["例外は投げない。拒否と終局は戻り値で返す"],
  "補足": ["手順の列挙は呼び出し側の責務で、この関数は与えられた手順だけを評価する"]
}
*/
LineSelection select_music_line(const MusicState& state, std::span<const CandidateLines> candidates,
                                const SonifierPreset& preset, const bool terminal, const LineAggregate aggregate) {
    LineSelection result;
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
        const CandidateLines& candidate = candidates[i];
        // 手順が無い候補は、候補の着手だけを1つの手順とみなす
        const std::size_t line_count = candidate.continuations.empty() ? 1 : candidate.continuations.size();
        long long sum = 0;
        int best_line = 0;
        for (std::size_t j = 0; j < line_count; ++j) {
            std::span<const MoveEvent> continuation;
            if (!candidate.continuations.empty())
                continuation = candidate.continuations[j];
            int total = 0;
            if (const auto error = score_line(state, candidate.first, continuation, preset, total)) {
                result.status = SelectionStatus::Rejected;
                result.totals.clear();
                result.error = "候補 " + std::to_string(i) + " の手順 " + std::to_string(j) + ": " + *error;
                return result;
            }
            sum += total;
            best_line = (j == 0) ? total : std::max(best_line, total);
        }
        const int value =
            (aggregate == LineAggregate::Best) ? best_line : static_cast<int>(sum / static_cast<long long>(line_count));
        result.totals.push_back(value);
        // 同点は先に見つけた候補を残す（厳密な大小比較）
        if (!best || value > result.totals[*best])
            best = i;
    }

    result.status = SelectionStatus::Selected;
    result.index = *best;
    return result;
}

} // namespace kadoka::music
