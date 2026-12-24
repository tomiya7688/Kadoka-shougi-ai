#include "kadoka/music/midi_export.hpp"

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace kadoka::music;

/*
{
  "責務": {
    "check": "条件がfalseならテストを失敗させる"
  },
  "処理": [
    "1: 条件を確認する",
    "2: falseなら失敗理由を例外で通知する"
  ],
  "引数": {
    "condition": "検証条件",
    "message": "失敗理由"
  },
  "戻り値": [
    ""
  ]
}
*/
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": {
    "make_note": "試験用の MusicNote を作る"
  },
  "処理": [
    "1: 各フィールドを設定した MusicNote を返す"
  ],
  "引数": {
    "onset": "開始の ticks",
    "duration": "長さの ticks",
    "pitch": "MIDI ノート番号",
    "velocity": "強さ"
  },
  "戻り値": [
    "MusicNote: 試験用の音"
  ]
}
*/
MusicNote make_note(std::int64_t onset, std::int64_t duration, int pitch, int velocity) {
    MusicNote note;
    note.onset_tick = onset;
    note.duration_ticks = duration;
    note.pitch = pitch;
    note.velocity = velocity;
    return note;
}

/*
{
  "責務": {
    "header": "形式 0・1トラック・PPQ 480 のヘッダの既定バイト列を返す"
  },
  "処理": [
    "1: MThd、長さ 6、形式 0、トラック数 1、PPQ 480 を並べる"
  ],
  "引数": {
    "track_length": "トラックの長さ（ヘッダの後に続く MTrk の長さの指定に使う）"
  },
  "戻り値": [
    "std::vector<std::uint8_t>: ヘッダと MTrk の見出し（長さの4バイト付き）"
  ]
}
*/
std::vector<std::uint8_t> header(std::uint8_t track_length) {
    return {'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0x01, 0xE0, 'M', 'T', 'r', 'k', 0, 0, 0, track_length};
}

/*
{
  "責務": {
    "tempo_and_program": "テンポ 120 BPM と音色 0 の先頭イベントのバイト列を返す"
  },
  "処理": [
    "1: テンポ（500000 マイクロ秒）と音色 0 の指定を並べる"
  ],
  "引数": [],
  "戻り値": [
    "std::vector<std::uint8_t>: 先頭の10バイト"
  ]
}
*/
std::vector<std::uint8_t> tempo_and_program() {
    return {0x00, 0xFF, 0x51, 0x03, 0x07, 0xA1, 0x20, 0x00, 0xC0, 0x00};
}

/*
{
  "責務": {
    "end_of_track": "トラック終端のバイト列を返す"
  },
  "処理": [
    "1: 差分0とトラック終端のメタイベントを並べる"
  ],
  "引数": [],
  "戻り値": [
    "std::vector<std::uint8_t>: 終端の4バイト"
  ]
}
*/
std::vector<std::uint8_t> end_of_track() {
    return {0x00, 0xFF, 0x2F, 0x00};
}

/*
{
  "責務": {
    "concat": "複数のバイト列を1つにつなぐ"
  },
  "処理": [
    "1: 順に末尾へ追加する"
  ],
  "引数": {
    "parts": "つなぐバイト列の並び"
  },
  "戻り値": [
    "std::vector<std::uint8_t>: つないだ結果"
  ]
}
*/
std::vector<std::uint8_t> concat(const std::vector<std::vector<std::uint8_t>>& parts) {
    std::vector<std::uint8_t> out;
    for (const auto& part : parts)
        out.insert(out.end(), part.begin(), part.end());
    return out;
}

/*
{
  "責務": {
    "test_single_note_bytes": "1音の既知のバイト列と完全一致することを確認する"
  },
  "処理": [
    "1: 開始0・長さ480・音高60・強さ80の1音を符号化する",
    "2: 既知の SMF のバイト列と比べる"
  ],
  "引数": [],
  "戻り値": ["なし"],
  "エラー": ["不一致なら例外を投げる"]
}
*/
void test_single_note_bytes() {
    const std::vector<MusicNote> notes = {make_note(0, 480, 60, 80)};
    const auto result = encode_midi(notes, MidiExportConfig{});
    check(!result.error.has_value(), "1音の符号化が拒否された");
    const auto expected = concat(
        {header(0x17), tempo_and_program(), {0x00, 0x90, 0x3C, 0x50}, {0x83, 0x60, 0x80, 0x3C, 0x00}, end_of_track()});
    check(result.bytes == expected, "1音の既知のバイト列と一致しない");
}

/*
{
  "責務": {
    "test_variable_length_delta": "128 ticks の差分が2バイトの可変長数（81 00）になることを確認する"
  },
  "処理": [
    "1: 開始128・長さ1の音を符号化する",
    "2: 差分の2バイトと消音の差分1を含む既知のバイト列と比べる"
  ],
  "引数": [],
  "戻り値": ["なし"],
  "エラー": ["不一致なら例外を投げる"]
}
*/
void test_variable_length_delta() {
    const std::vector<MusicNote> notes = {make_note(128, 1, 60, 80)};
    const auto result = encode_midi(notes, MidiExportConfig{});
    check(!result.error.has_value(), "可変長の差分の符号化が拒否された");
    const auto expected = concat(
        {header(0x17), tempo_and_program(), {0x81, 0x00, 0x90, 0x3C, 0x50}, {0x01, 0x80, 0x3C, 0x00}, end_of_track()});
    check(result.bytes == expected, "可変長の差分が既知の値と一致しない");
}

/*
{
  "責務": {
    "test_note_off_before_note_on_at_same_tick": "同時刻では消音が発音より先に並ぶことを確認する"
  },
  "処理": [
    "1: 音Aを0〜100、音Bを100〜150に置く",
    "2: 時刻100で音Aの消音が音Bの発音より先に並ぶ既知のバイト列と比べる"
  ],
  "引数": [],
  "戻り値": ["なし"],
  "エラー": ["不一致なら例外を投げる"]
}
*/
void test_note_off_before_note_on_at_same_tick() {
    const std::vector<MusicNote> notes = {make_note(0, 100, 60, 80), make_note(100, 50, 62, 80)};
    const auto result = encode_midi(notes, MidiExportConfig{});
    check(!result.error.has_value(), "同時刻の並びの符号化が拒否された");
    const auto expected = concat({header(0x1E),
                                  tempo_and_program(),
                                  {0x00, 0x90, 0x3C, 0x50},
                                  {0x64, 0x80, 0x3C, 0x00},
                                  {0x00, 0x90, 0x3E, 0x50},
                                  {0x32, 0x80, 0x3E, 0x00},
                                  end_of_track()});
    check(result.bytes == expected, "同時刻の消音と発音の並びが既知の値と一致しない");
}

/*
{
  "責務": {
    "test_empty_and_order_independent": "空の音列と入力順の違いを確認する"
  },
  "処理": [
    "1: 空の音列は、テンポと終端だけの有効なファイルになる",
    "2: 同じ音を逆順に渡しても、同じバイト列になる"
  ],
  "引数": [],
  "戻り値": ["なし"],
  "エラー": ["不一致なら例外を投げる"]
}
*/
void test_empty_and_order_independent() {
    const auto empty = encode_midi({}, MidiExportConfig{});
    check(!empty.error.has_value(), "空の音列が拒否された");
    check(empty.bytes == concat({header(0x0E), tempo_and_program(), end_of_track()}),
          "空の音列の既知のバイト列と一致しない");

    const std::vector<MusicNote> forward = {make_note(0, 100, 60, 80), make_note(100, 50, 62, 80)};
    const std::vector<MusicNote> backward = {forward[1], forward[0]};
    check(encode_midi(forward, MidiExportConfig{}).bytes == encode_midi(backward, MidiExportConfig{}).bytes,
          "入力の順序でバイト列が変わった");
    check(encode_midi(forward, MidiExportConfig{}).bytes == encode_midi(forward, MidiExportConfig{}).bytes,
          "同じ入力で同じバイト列にならなかった");
}

/*
{
  "責務": {
    "test_rejections": "範囲外の音と設定が拒否され、バイト列が空になることを確認する"
  },
  "処理": [
    "1: 音の高さ、強さ、長さ、開始、設定の範囲外を順に符号化する",
    "2: どれも error があり bytes が空であることを確認する",
    "3: 差分時刻が上限を超える場合も拒否されることを確認する"
  ],
  "引数": [],
  "戻り値": ["なし"],
  "エラー": ["拒否されない場合は例外を投げる"]
}
*/
void test_rejections() {
    const std::vector<std::vector<MusicNote>> bad_notes = {
        {make_note(0, 1, 128, 80)},         {make_note(0, 1, -1, 80)}, {make_note(0, 1, 60, 0)},
        {make_note(0, 1, 60, 128)},         {make_note(0, 0, 60, 80)}, {make_note(-1, 1, 60, 80)},
        {make_note(0, 0x10000000, 60, 80)},
    };
    for (const auto& notes : bad_notes) {
        const auto result = encode_midi(notes, MidiExportConfig{});
        check(result.error.has_value(), "範囲外の音が拒否されなかった");
        check(result.bytes.empty(), "拒否時にバイト列が空になっていない");
    }

    const std::vector<MusicNote> one = {make_note(0, 1, 60, 80)};
    const std::vector<MidiExportConfig> bad_configs = {
        MidiExportConfig{0, 120, 0, 0},     MidiExportConfig{480, 0, 0, 0},    MidiExportConfig{480, 1001, 0, 0},
        MidiExportConfig{480, 120, 128, 0}, MidiExportConfig{480, 120, -1, 0}, MidiExportConfig{480, 120, 0, 16},
    };
    for (const auto& config : bad_configs) {
        const auto result = encode_midi(one, config);
        check(result.error.has_value(), "範囲外の設定が拒否されなかった");
        check(result.bytes.empty(), "設定の拒否時にバイト列が空になっていない");
    }
}

} // namespace

int main() {
    const std::vector<std::pair<std::string, void (*)()>> tests = {
        {"single_note_bytes", test_single_note_bytes},
        {"variable_length_delta", test_variable_length_delta},
        {"note_off_before_note_on_at_same_tick", test_note_off_before_note_on_at_same_tick},
        {"empty_and_order_independent", test_empty_and_order_independent},
        {"rejections", test_rejections},
    };
    int failed = 0;
    for (const auto& [name, test] : tests) {
        try {
            test();
        } catch (const std::exception& error) {
            ++failed;
            std::cerr << name << ": " << error.what() << '\n';
        }
    }
    if (failed == 0)
        std::cout << "midi_export_test: all tests passed\n";
    return failed == 0 ? 0 : 1;
}
