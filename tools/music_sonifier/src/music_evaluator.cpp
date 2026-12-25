#include "kadoka/music/music_evaluator.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>

namespace kadoka::music {

namespace {

// 音程の滑らかさで、半音1つあたりに引く点（既定値は #362）
constexpr std::int64_t kLeapPenaltyPerSemitone = 100;

// 大きな跳躍の割合（全体に対する比）に掛ける係数（既定値は #362）
constexpr std::int64_t kBigLeapPenaltyScale = 500;

/*
{
  "責務": { "pitch_class": "MIDI ノート番号を音度（0〜11）へ変換する" },
  "処理": ["1: 12 で割った余りを 0 以上にして返す"],
  "引数": ["pitch: MIDI ノート番号"],
  "戻り値": ["0〜11 の音度"],
  "副作用": ["なし"],
  "エラー": ["例外は投げない"]
}
*/
int pitch_class(const int pitch) {
    return ((pitch % 12) + 12) % 12;
}

/*
{
  "責務": { "clamp_points": "点を 0 から kMusicScoreMax の範囲に収める" },
  "処理": ["1: 下限 0 と上限 kMusicScoreMax で切り詰める"],
  "引数": ["points: 切り詰める点"],
  "戻り値": ["0〜kMusicScoreMax の点"],
  "副作用": ["なし"],
  "エラー": ["例外は投げない"]
}
*/
std::int64_t clamp_points(const std::int64_t points) {
    if (points < 0)
        return 0;
    if (points > kMusicScoreMax)
        return kMusicScoreMax;
    return points;
}

/*
{
  "責務": { "coherence_points": "音程の集計から滑らかさの点を求める" },
  "処理": [
    "1: 音が1つ以下で跳躍が無いなら満点とする",
    "2: 平均の跳躍（半音）に kLeapPenaltyPerSemitone を掛けて引く",
    "3: 大きな跳躍の割合に kBigLeapPenaltyScale を掛けて引く",
    "4: 0〜kMusicScoreMax に収める"
  ],
  "引数": [
    "interval_count: 音程の数（音の数 - 1）",
    "leap_sum: 音程の絶対値の和（半音）",
    "big_leap_count: 大きな跳躍の数"
  ],
  "戻り値": ["滑らかさの点（0〜1000）"],
  "副作用": ["なし"],
  "エラー": ["例外は投げない"]
}
*/
std::int64_t coherence_points(const std::int64_t interval_count, const std::int64_t leap_sum,
                              const std::int64_t big_leap_count) {
    if (interval_count <= 0)
        return kMusicScoreMax;
    const std::int64_t average_leap = leap_sum / interval_count;
    const std::int64_t big_leap_part = kBigLeapPenaltyScale * big_leap_count / interval_count;
    return clamp_points(kMusicScoreMax - kLeapPenaltyPerSemitone * average_leap - big_leap_part);
}

/*
{
  "責務": { "weighted_total": "成分の点を重みで合計し、0〜1000 の合計点にする" },
  "処理": [
    "1: 各成分に重みを掛けて合計する",
    "2: 重みの和は kMusicScoreMax なので、1000 で割って点に戻す",
    "3: 0〜kMusicScoreMax に収める"
  ],
  "引数": [
    "breakdown: 成分の点",
    "config: 重み"
  ],
  "戻り値": ["合計点（0〜1000）"],
  "副作用": ["なし"],
  "エラー": ["例外は投げない"]
}
*/
int weighted_total(const MusicScoreBreakdown& breakdown, const EvaluatorConfig& config) {
    const std::int64_t sum = static_cast<std::int64_t>(config.weight_coherence) * breakdown.coherence +
                             static_cast<std::int64_t>(config.weight_repetition) * breakdown.repetition +
                             static_cast<std::int64_t>(config.weight_motif) * breakdown.motif +
                             static_cast<std::int64_t>(config.weight_cadence) * breakdown.cadence;
    return static_cast<int>(clamp_points(sum / kMusicScoreMax));
}

} // namespace

/*
{
  "責務": { "validate_evaluator_config": "採点の設定が妥当かを検査する" },
  "処理": [
    "1: 主音の音度が0〜11か確認する",
    "2: 重みがすべて0以上で、和が kMusicScoreMax か確認する"
  ],
  "引数": ["config: 検査する設定"],
  "戻り値": ["std::nullopt: 妥当。文字列: 拒否理由"],
  "副作用": ["なし"],
  "エラー": ["例外は投げない。拒否理由を戻り値で返す"],
  "補足": ["MusicState と evaluate_notes は、妥当でない設定を拒否する"]
}
*/
std::optional<std::string> validate_evaluator_config(const EvaluatorConfig& config) {
    if (config.tonic_pitch_class < 0 || config.tonic_pitch_class > 11)
        return std::string("主音の音度は 0〜11 である必要があります");
    if (config.weight_coherence < 0 || config.weight_repetition < 0 || config.weight_motif < 0 ||
        config.weight_cadence < 0)
        return std::string("重みは 0 以上である必要があります");
    const int sum = config.weight_coherence + config.weight_repetition + config.weight_motif + config.weight_cadence;
    if (sum != kMusicScoreMax)
        return std::string("重みの和は 1000 である必要があります");
    return std::nullopt;
}

/*
{
  "責務": { "evaluate_notes": "音列を先頭から一括で採点する（差分更新を使わない参照実装）" },
  "処理": [
    "1: 設定を検査し、不正なら std::invalid_argument を投げる",
    "2: 音高の差分から滑らかさを求める（音が1つ以下は満点）",
    "3: 同音が閾値以上続く run の長さから反復の少なさを求める（run の長さ L は L - 閾値 + 1 を数える）",
    "4: 非同音の3音の並びのうち、再出現したものの割合から動機の再現を求める",
    "5: 最後の音の音度が主音かで終止を求め、重みで合計する"
  ],
  "引数": [
    "notes: 手数の順に並んだ音列",
    "config: 採点の設定"
  ],
  "戻り値": ["MusicScoreBreakdown: 成分と合計点（0〜1000）"],
  "副作用": ["なし"],
  "エラー": ["設定が妥当でない時は std::invalid_argument を投げる"],
  "補足": ["空の音列は全成分 0 とする"]
}
*/
MusicScoreBreakdown evaluate_notes(std::span<const MusicNote> notes, const EvaluatorConfig& config) {
    if (auto reason = validate_evaluator_config(config); reason.has_value())
        throw std::invalid_argument(*reason);

    MusicScoreBreakdown breakdown;
    if (notes.empty())
        return breakdown;

    const std::size_t count = notes.size();
    std::int64_t leap_sum = 0;
    std::int64_t big_leap_count = 0;
    for (std::size_t index = 1; index < count; ++index) {
        const int distance = std::abs(notes[index].pitch - notes[index - 1].pitch);
        leap_sum += distance;
        if (distance > kBigLeapSemitones)
            ++big_leap_count;
    }
    breakdown.coherence =
        static_cast<int>(coherence_points(static_cast<std::int64_t>(count) - 1, leap_sum, big_leap_count));

    // 同音が続く run ごとに、閾値以上の位置の数を数える
    std::int64_t degenerate = 0;
    std::size_t run_start = 0;
    for (std::size_t index = 1; index <= count; ++index) {
        if (index == count || notes[index].pitch != notes[run_start].pitch) {
            const auto run_length = static_cast<std::int64_t>(index - run_start);
            if (run_length >= kDegenerateRunThreshold)
                degenerate += run_length - kDegenerateRunThreshold + 1;
            run_start = index;
        }
    }
    breakdown.repetition =
        static_cast<int>(clamp_points(kMusicScoreMax - kMusicScoreMax * degenerate / static_cast<std::int64_t>(count)));

    // 非同音の3音の並びが再出現した割合
    std::int64_t trigram_total = 0;
    std::int64_t recurring = 0;
    std::set<std::array<int, 3>> seen;
    for (std::size_t index = 2; index < count; ++index) {
        const std::array<int, 3> trigram{notes[index - 2].pitch, notes[index - 1].pitch, notes[index].pitch};
        ++trigram_total;
        if (trigram[0] == trigram[1] && trigram[1] == trigram[2])
            continue;
        if (seen.contains(trigram))
            ++recurring;
        seen.insert(trigram);
    }
    breakdown.motif = trigram_total == 0 ? 0 : static_cast<int>(kMusicScoreMax * recurring / trigram_total);

    breakdown.cadence = pitch_class(notes[count - 1].pitch) == config.tonic_pitch_class ? kMusicScoreMax : 0;
    breakdown.total = weighted_total(breakdown, config);
    return breakdown;
}

/*
{
  "責務": { "MusicState": "設定を受け取り、空の状態を作る" },
  "引数": ["config: 採点の設定"],
  "エラー": ["設定が妥当でない時は std::invalid_argument を投げる"]
}
*/
MusicState::MusicState(const EvaluatorConfig& config) : config_(config) {
    if (auto reason = validate_evaluator_config(config); reason.has_value())
        throw std::invalid_argument(*reason);
}

/*
{
  "責務": { "append": "1音を末尾に追加し、内部値を更新する" },
  "処理": [
    "1: 2音目以降は直前の音との跳躍を音程の集計に加える",
    "2: 同音の連続数を更新し、閾値以上なら反復の数を1増やす",
    "3: 直近3音が非同音なら、その並びの出現を数え、再出現なら動機の数を増やす",
    "4: 直近2音を更新する"
  ],
  "引数": ["note: 追加する音"],
  "戻り値": ["なし"],
  "副作用": ["内部状態を変更する"],
  "エラー": ["例外は投げない"]
}
*/
void MusicState::append(const MusicNote& note) {
    if (notes_ == 0) {
        run_length_ = 1;
    } else {
        const int distance = std::abs(note.pitch - last_pitch_);
        leap_sum_ += distance;
        if (distance > kBigLeapSemitones)
            ++big_leap_count_;
        run_length_ = note.pitch == last_pitch_ ? run_length_ + 1 : 1;
    }
    if (run_length_ >= kDegenerateRunThreshold)
        ++degenerate_count_;

    if (notes_ >= 2) {
        const std::array<int, 3> trigram{previous_pitches_[0], previous_pitches_[1], note.pitch};
        ++trigram_total_;
        if (!(trigram[0] == trigram[1] && trigram[1] == trigram[2])) {
            const auto found = trigram_seen_.find(trigram);
            if (found != trigram_seen_.end()) {
                ++recurring_count_;
                ++found->second;
            } else {
                trigram_seen_.emplace(trigram, 1);
            }
        }
    }
    previous_pitches_[0] = previous_pitches_[1];
    previous_pitches_[1] = note.pitch;
    last_pitch_ = note.pitch;
    ++notes_;
}

/*
{
  "責務": { "append_move": "1手を Sonifier で音にして末尾に追加する" },
  "処理": [
    "1: validate_move_event で検査し、拒否なら理由を返して状態を変えない",
    "2: ply が size()+1 と一致するか確認し、違えば理由を返して状態を変えない",
    "3: sonify_move で音にし、append する"
  ],
  "引数": [
    "event: 追加する着手",
    "preset: Sonifier の写像"
  ],
  "戻り値": ["std::nullopt: 追加できた。文字列: 拒否理由"],
  "副作用": ["成功時に内部状態を変更する"],
  "エラー": ["拒否は戻り値で返し、例外は投げない"],
  "補足": ["取り消しは行わない。探索で試す時は、呼び出し側が別の MusicState を作る"]
}
*/
std::optional<std::string> MusicState::append_move(const MoveEvent& event, const SonifierPreset& preset) {
    if (auto reason = validate_move_event(event); reason.has_value())
        return reason;
    if (event.ply != static_cast<int>(notes_) + 1)
        return std::string("ply は現在の手数の次である必要があります");
    append(sonify_move(event, preset));
    return std::nullopt;
}

/*
{
  "責務": { "score": "現在の音列の点を返す" },
  "処理": [
    "1: 音が無ければ全成分 0 を返す",
    "2: 内部の集計値から、evaluate_notes と同じ式で各成分を求める",
    "3: 重みで合計する"
  ],
  "引数": ["なし"],
  "戻り値": ["MusicScoreBreakdown: 成分と合計点"],
  "副作用": ["なし"],
  "エラー": ["例外は投げない"],
  "補足": ["音が無い時は全成分 0"]
}
*/
MusicScoreBreakdown MusicState::score() const {
    MusicScoreBreakdown breakdown;
    if (notes_ == 0)
        return breakdown;
    const auto count = static_cast<std::int64_t>(notes_);
    breakdown.coherence = static_cast<int>(coherence_points(count - 1, leap_sum_, big_leap_count_));
    breakdown.repetition = static_cast<int>(clamp_points(kMusicScoreMax - kMusicScoreMax * degenerate_count_ / count));
    breakdown.motif = trigram_total_ == 0 ? 0 : static_cast<int>(kMusicScoreMax * recurring_count_ / trigram_total_);
    breakdown.cadence = pitch_class(last_pitch_) == config_.tonic_pitch_class ? kMusicScoreMax : 0;
    breakdown.total = weighted_total(breakdown, config_);
    return breakdown;
}

/*
{
  "責務": { "size": "追加済みの音の数を返す" },
  "引数": ["なし"],
  "戻り値": ["追加済みの音の数"],
  "副作用": ["なし"],
  "エラー": ["例外は投げない"]
}
*/
std::size_t MusicState::size() const {
    return notes_;
}

} // namespace kadoka::music
