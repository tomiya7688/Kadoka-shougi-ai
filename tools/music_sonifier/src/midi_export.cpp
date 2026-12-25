#include "kadoka/music/midi_export.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::music {

namespace {

// 差分時刻の上限（MIDI の可変長数の4バイト上限）
constexpr std::int64_t kMaxDeltaTicks = 0x0FFFFFFF;

/*
{
  "責務": { "MidiEvent": "トラック内の1つの発音・消音・テンポ等の時刻つきイベントを表す（内部用）" },
  "フィールド": {
    "tick": "絶対時刻（ticks）",
    "order": "同時刻の並び順。消音を0、発音を1とする",
    "index": "元の音の番号（同じ条件の並べ替えを安定させる）",
    "status": "MIDI のステータスバイト",
    "pitch": "音の高さ",
    "velocity": "強さ"
  }
}
*/
struct MidiEvent {
    std::int64_t tick = 0;
    int order = 0;
    std::size_t index = 0;
    std::uint8_t status = 0;
    std::uint8_t pitch = 0;
    std::uint8_t velocity = 0;
};

/*
{
  "責務": { "append_u16_be": "16ビットの値を大きい方のバイトから書き足す（内部用）" },
  "処理": ["1: 上位8ビット、下位8ビットの順に末尾へ書く"],
  "引数": {
    "out": "書き足し先",
    "value": "0〜65535 の値"
  },
  "戻り値": ["なし"],
  "副作用": ["out の末尾へ2バイト追加する"]
}
*/
void append_u16_be(std::vector<std::uint8_t>& out, std::uint32_t value) {
    out.push_back(static_cast<std::uint8_t>((value >> 8) & 0xFF));
    out.push_back(static_cast<std::uint8_t>(value & 0xFF));
}

/*
{
  "責務": { "append_u32_be": "32ビットの値を大きい方のバイトから書き足す（内部用）" },
  "処理": ["1: 上位から下位へ8ビットずつ末尾へ書く"],
  "引数": {
    "out": "書き足し先",
    "value": "32ビットの値"
  },
  "戻り値": ["なし"],
  "副作用": ["out の末尾へ4バイト追加する"]
}
*/
void append_u32_be(std::vector<std::uint8_t>& out, std::uint32_t value) {
    for (int shift = 24; shift >= 0; shift -= 8)
        out.push_back(static_cast<std::uint8_t>((value >> shift) & 0xFF));
}

/*
{
  "責務": { "append_vlq": "差分時刻を MIDI の可変長数（7ビットずつ）で書き足す（内部用）" },
  "処理": [
    "1: 下位7ビットから作り、上位の塊には継続ビットを立てる",
    "2: 上位の塊から順に末尾へ書く"
  ],
  "引数": {
    "out": "書き足し先",
    "value": "0〜0x0FFFFFFF の差分時刻"
  },
  "戻り値": ["なし"],
  "副作用": ["out の末尾へ1〜4バイト追加する"]
}
*/
void append_vlq(std::vector<std::uint8_t>& out, std::uint32_t value) {
    std::uint8_t buffer[4];
    int count = 0;
    do {
        buffer[count++] = static_cast<std::uint8_t>(value & 0x7F);
        value >>= 7;
    } while (value != 0);
    for (int i = count - 1; i >= 0; --i)
        out.push_back(static_cast<std::uint8_t>(buffer[i] | (i != 0 ? 0x80 : 0x00)));
}

/*
{
  "責務": { "validate_config": "MIDI 書き出しの設定が範囲内かを検査する（内部用）" },
  "処理": [
    "1: PPQ、テンポ、音色、チャンネルの範囲を確認する",
    "2: 範囲外なら理由を返す"
  ],
  "引数": { "config": "検査する設定" },
  "戻り値": ["std::optional<std::string>: 拒否理由。妥当なら std::nullopt"],
  "副作用": ["なし"]
}
*/
std::optional<std::string> validate_config(const MidiExportConfig& config) {
    if (config.ticks_per_quarter < 1 || config.ticks_per_quarter > 32767)
        return "ticks_per_quarter は 1〜32767 の範囲で指定してください";
    if (config.tempo_bpm < 1 || config.tempo_bpm > 1000)
        return "tempo_bpm は 1〜1000 の範囲で指定してください";
    if (config.program < 0 || config.program > 127)
        return "program は 0〜127 の範囲で指定してください";
    if (config.channel < 0 || config.channel > 15)
        return "channel は 0〜15 の範囲で指定してください";
    return std::nullopt;
}

/*
{
  "責務": { "validate_note": "1つの音が MIDI の範囲に収まるかを検査する（内部用）" },
  "処理": [
    "1: 高さ（0〜127）、強さ（1〜127）、長さ（1以上）、開始（0以上）を確認する",
    "2: 範囲外なら、音の番号を含む理由を返す"
  ],
  "引数": {
    "note": "検査する音",
    "index": "音の番号（理由に入れる）"
  },
  "戻り値": ["std::optional<std::string>: 拒否理由。妥当なら std::nullopt"],
  "副作用": ["なし"]
}
*/
std::optional<std::string> validate_note(const MusicNote& note, std::size_t index) {
    const std::string where = "notes[" + std::to_string(index) + "]: ";
    if (note.pitch < 0 || note.pitch > 127)
        return where + "pitch は 0〜127 の範囲で指定してください";
    if (note.velocity < 1 || note.velocity > 127)
        return where + "velocity は 1〜127 の範囲で指定してください";
    if (note.duration_ticks < 1)
        return where + "duration_ticks は 1 以上で指定してください";
    if (note.onset_tick < 0)
        return where + "onset_tick は 0 以上で指定してください";
    return std::nullopt;
}

} // namespace

/*
{
  "責務": { "encode_midi": "MusicNote の列を Standard MIDI File（形式 0・1トラック）のバイト列へ符号化する" },
  "処理": [
    "1: 設定の範囲を検査し、範囲外なら拒否する",
    "2: 各音の高さ（0〜127）・強さ（1〜127）・長さ（1以上）・開始（0以上）を検査し、拒否する",
    "3: 各音の発音と消音を1つのイベント列にし、時刻順に並べる（同時刻は消音を先に置く）",
    "4: テンポ・音色・イベント・トラックの終端を可変長の差分時刻つきで書く",
    "5: ヘッダとトラックの長さを付けて返す"
  ],
  "引数": [
    "notes: 書き出す音の列（開始の順序は問わない）",
    "config: 書き出しの設定"
  ],
  "戻り値": ["MidiExportResult: バイト列、または拒否理由"],
  "副作用": ["なし"],
  "エラー": [
    "例外は投げない。設定や音が範囲外なら error に理由を入れて返す",
    "差分時刻が 0x0FFFFFFF を超える時も拒否する"
  ],
  "補足": ["音の並びが空でも、テンポとトラック終端だけの有効なファイルを返す"]
}
*/
MidiExportResult encode_midi(std::span<const MusicNote> notes, const MidiExportConfig& config) {
    MidiExportResult result;
    if (auto error = validate_config(config)) {
        result.error = std::move(error);
        return result;
    }

    std::vector<MidiEvent> events;
    events.reserve(notes.size() * 2);
    const auto channel = static_cast<std::uint8_t>(config.channel);
    for (std::size_t i = 0; i < notes.size(); ++i) {
        if (auto error = validate_note(notes[i], i)) {
            result.error = std::move(error);
            return result;
        }
        const auto pitch = static_cast<std::uint8_t>(notes[i].pitch);
        const auto velocity = static_cast<std::uint8_t>(notes[i].velocity);
        events.push_back({notes[i].onset_tick, 1, i, static_cast<std::uint8_t>(0x90 | channel), pitch, velocity});
        events.push_back(
            {notes[i].onset_tick + notes[i].duration_ticks, 0, i, static_cast<std::uint8_t>(0x80 | channel), pitch, 0});
    }
    std::stable_sort(events.begin(), events.end(), [](const MidiEvent& a, const MidiEvent& b) {
        if (a.tick != b.tick)
            return a.tick < b.tick;
        if (a.order != b.order)
            return a.order < b.order;
        return a.index < b.index;
    });

    // トラックの内容を先に作り、長さを後で書く
    std::vector<std::uint8_t> track;
    // テンポ（1拍のマイクロ秒数を3バイトで書く）。時刻0
    const auto microseconds_per_quarter = static_cast<std::uint32_t>(60000000 / config.tempo_bpm);
    append_vlq(track, 0);
    track.insert(track.end(), {0xFF, 0x51, 0x03});
    track.push_back(static_cast<std::uint8_t>((microseconds_per_quarter >> 16) & 0xFF));
    track.push_back(static_cast<std::uint8_t>((microseconds_per_quarter >> 8) & 0xFF));
    track.push_back(static_cast<std::uint8_t>(microseconds_per_quarter & 0xFF));
    // 音色の指定（プログラムチェンジ）。時刻0
    append_vlq(track, 0);
    track.push_back(static_cast<std::uint8_t>(0xC0 | channel));
    track.push_back(static_cast<std::uint8_t>(config.program));

    std::int64_t previous_tick = 0;
    for (const auto& event : events) {
        const std::int64_t delta = event.tick - previous_tick;
        if (delta > kMaxDeltaTicks) {
            result.error = "差分時刻が MIDI の上限（0x0FFFFFFF）を超えています";
            return result;
        }
        append_vlq(track, static_cast<std::uint32_t>(delta));
        track.push_back(event.status);
        track.push_back(event.pitch);
        track.push_back(event.velocity);
        previous_tick = event.tick;
    }
    // トラックの終端。最後のイベントの時刻に置く
    append_vlq(track, 0);
    track.insert(track.end(), {0xFF, 0x2F, 0x00});

    // ヘッダ（形式 0、トラック 1、PPQ）
    result.bytes.reserve(14 + 8 + track.size());
    result.bytes.insert(result.bytes.end(), {'M', 'T', 'h', 'd'});
    append_u32_be(result.bytes, 6);
    append_u16_be(result.bytes, 0);
    append_u16_be(result.bytes, 1);
    append_u16_be(result.bytes, static_cast<std::uint32_t>(config.ticks_per_quarter));
    // トラック
    result.bytes.insert(result.bytes.end(), {'M', 'T', 'r', 'k'});
    append_u32_be(result.bytes, static_cast<std::uint32_t>(track.size()));
    result.bytes.insert(result.bytes.end(), track.begin(), track.end());
    return result;
}

} // namespace kadoka::music
