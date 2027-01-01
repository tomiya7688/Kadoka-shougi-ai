#pragma once

/*
{
  "責務": {
    "midi_export": "MusicNote の列を Standard MIDI File（形式 0・1トラック）のバイト列へ決定論的に書き出す純粋な符号化を提供する"
  },
  "依存": ["kadoka/music/sonifier.hpp"],
  "補足": [
    "ファイルへの書き込みは含まない。呼び出し側がバイト列を保存する（副作用なし）",
    "同じ MusicNote 列と同じ設定なら、必ず同じバイト列になる",
    "#323 の GUI と結び付けた書き出し操作は含まない。WAV は対象外",
    "設定値（PPQ 480、120 BPM、音色 0）は仕様が固まるまでの既定値。#362 / #323 で確定する"
  ]
}
*/

#include "kadoka/music/sonifier.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::music {

/*
{
  "責務": { "MidiExportConfig": "MIDI 書き出しの設定（分解能・テンポ・音色・チャンネル）を表す" },
  "フィールド": {
    "ticks_per_quarter": "四分音符あたりの ticks（PPQ）。1〜32767。既定 480（#362 の設定値に合わせる）",
    "tempo_bpm": "テンポ（1分あたりの四分音符の数）。1〜1000。既定 120（#362 の仮の値）",
    "program": "GM の音色番号。0〜127。既定 0（Acoustic Grand Piano、#362 の仮の値）",
    "channel": "MIDI チャンネル。0〜15。既定 0"
  },
  "補足": ["範囲外の設定は encode_midi が拒否する"]
}
*/
struct MidiExportConfig {
    int ticks_per_quarter = 480;
    int tempo_bpm = 120;
    int program = 0;
    int channel = 0;
};

/*
{
  "責務": { "MidiExportResult": "encode_midi の結果（バイト列、または拒否理由）を表す" },
  "フィールド": {
    "bytes": "Standard MIDI File のバイト列。error があれば空",
    "error": "拒否理由。無ければ std::nullopt"
  }
}
*/
struct MidiExportResult {
    std::vector<std::uint8_t> bytes;
    std::optional<std::string> error;
};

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
MidiExportResult encode_midi(std::span<const MusicNote> notes, const MidiExportConfig& config);

} // namespace kadoka::music
