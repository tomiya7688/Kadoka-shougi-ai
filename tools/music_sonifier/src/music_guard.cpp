#include "kadoka/music/music_guard.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::music {

/*
{
  "責務": { "validate_degeneracy_config": "退化の判定しきい値が妥当かを検査する" },
  "処理": [
    "1: max_same_pitch_run が 2 以上か確認する",
    "2: min_distinct_pitches が 1 以上か確認する",
    "3: max_trigram_share_permille が 1〜1000 か確認する"
  ],
  "引数": ["config: 検査する設定"],
  "戻り値": ["std::nullopt: 妥当。文字列: 拒否理由"],
  "副作用": ["なし"],
  "エラー": ["例外は投げない。拒否理由を戻り値で返す"],
  "補足": ["detect_degeneracy は、妥当でない設定を std::invalid_argument で拒否する"]
}
*/
std::optional<std::string> validate_degeneracy_config(const DegeneracyConfig& config) {
    if (config.max_same_pitch_run < 2)
        return "同音の反復の上限は2以上である必要があります";
    if (config.min_distinct_pitches < 1)
        return "音の種類の下限は1以上である必要があります";
    if (config.max_trigram_share_permille < 1 || config.max_trigram_share_permille > 1000)
        return "3音の並びの割合の上限は1〜1000である必要があります";
    return std::nullopt;
}

/*
{
  "責務": { "detect_degeneracy": "音列の退化を規則で検出する" },
  "処理": [
    "1: 設定を検査し、不正なら std::invalid_argument を投げる",
    "2: 同じ音高が続く最長の数と、使われた音高の種類を数える",
    "3: 連続する3音の並びの出現を数え、最も多い並びの千分率を求める",
    "4: 反復・音の種類の偏り・3音の並びの偏りを、しきい値と比べて理由に加える"
  ],
  "引数": [
    "notes: 手数の順に並んだ音列",
    "config: 判定のしきい値"
  ],
  "戻り値": ["DegeneracyReport: 集計値と検出理由"],
  "副作用": ["なし"],
  "エラー": ["設定が妥当でない時は std::invalid_argument を投げる"],
  "補足": ["空の音列は退化なしとする（集計値は 0）"]
}
*/
DegeneracyReport detect_degeneracy(const std::span<const MusicNote> notes, const DegeneracyConfig& config) {
    if (const auto error = validate_degeneracy_config(config))
        throw std::invalid_argument(*error);

    DegeneracyReport report;
    report.note_count = notes.size();
    if (notes.empty())
        return report;

    // 同じ音高の連続の最長と、音高の種類を数える
    std::set<int> pitches;
    int run = 0;
    for (std::size_t i = 0; i < notes.size(); ++i) {
        pitches.insert(notes[i].pitch);
        run = (i > 0 && notes[i].pitch == notes[i - 1].pitch) ? run + 1 : 1;
        if (run > report.longest_same_pitch_run)
            report.longest_same_pitch_run = run;
    }
    report.distinct_pitches = pitches.size();

    // 連続する3音の並びの出現数（同音だけの並びも数える）
    std::map<std::array<int, 3>, std::int64_t> counts;
    std::int64_t windows = 0;
    for (std::size_t i = 2; i < notes.size(); ++i) {
        counts[{notes[i - 2].pitch, notes[i - 1].pitch, notes[i].pitch}] += 1;
        windows += 1;
    }
    std::int64_t top = 0;
    for (const auto& [trigram, count] : counts) {
        if (count > top)
            top = count;
    }
    if (windows > 0)
        report.top_trigram_share_permille = static_cast<int>(top * 1000 / windows);

    // 反復・音の種類の偏り・3音の並びの偏りを理由として記録する
    if (report.longest_same_pitch_run > config.max_same_pitch_run)
        report.reasons.push_back("同じ音の反復が上限を超えています");
    if (notes.size() >= config.min_notes_for_diversity &&
        report.distinct_pitches < static_cast<std::size_t>(config.min_distinct_pitches))
        report.reasons.push_back("音の種類が少なすぎます");
    if (report.top_trigram_share_permille > config.max_trigram_share_permille)
        report.reasons.push_back("同じ3音の並びに偏っています");
    report.flagged = !report.reasons.empty();
    return report;
}

} // namespace kadoka::music
