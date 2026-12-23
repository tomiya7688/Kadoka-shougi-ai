#pragma once

/*
{
  "責務": {
    "sonifier": "棋譜の着手列（MoveEvent）を決定論的に音（MusicNote）へ変換する Sonifier の契約・入力形式・第1プリセットを提供する"
  },
  "依存": ["標準ライブラリのみ"],
  "補足": [
    "Core の盤面・合法手からの MoveEvent 生成は含まない。呼び出し側が作って渡す",
    "同じ MoveEvent 列と同じ SonifierPreset なら、必ず同じ MusicNote 列になる",
    "数値の既定値は MIDI の標準範囲（0〜127）と PPQ 480 に合わせた。第1プリセットの値は #362 で実測後に確定する"
  ]
}
*/

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::music {

// Sonifier の契約名（versioned contract の識別子）
inline constexpr std::string_view kSonifierContractName = "shogi_sonification";

// Sonifier の契約版。写像を変えたら数を上げる（同じ版なら同じ音になる）
inline constexpr int kSonifierContractVersion = 1;

// 第1プリセットの名前
inline constexpr std::string_view kFirstPresetName = "first_sonifier_preset_v1";

// 盤の筋・段の範囲（1〜9）
inline constexpr int kBoardSize = 9;

/*
{
  "責務": { "Side": "着手した側（先手・後手）を表す" }
}
*/
enum class Side {
    Black,
    White,
};

/*
{
  "責務": { "PieceKind": "成る前の駒種（玉・飛・角・金・銀・桂・香・歩）を表す" },
  "補足": ["成駒は別の種類にせず、MoveEvent の promotes で表す"]
}
*/
enum class PieceKind {
    Pawn,
    Lance,
    Knight,
    Silver,
    Gold,
    Bishop,
    Rook,
    King,
};

/*
{
  "責務": { "Square": "盤上の升を筋と段（1〜9）で表す" },
  "補足": ["file は筋（1〜9）、rank は段（1〜9）。範囲外は validate_move_event が拒否する"]
}
*/
struct Square {
    int file = 0;
    int rank = 0;
};

/*
{
  "責務": { "MoveEvent": "1手の着手を Core 非依存の値として表す（Sonifier の入力）" },
  "フィールド": {
    "ply": "1始まりの手数。sonify は 1, 2, 3 ... の連番を要求する",
    "side": "着手した側",
    "piece": "動かした駒種（成る前の駒種）",
    "from": "移動元の升。打ちの時は無し",
    "to": "移動先の升",
    "drop": "持駒を打つ手か",
    "promotes": "成る手か",
    "captures": "駒を取る手か",
    "captured": "取られた駒種。captures が真の時だけ値を持つ",
    "check": "王手をかける手か"
  },
  "副作用": ["なし"],
  "補足": ["盤面との整合（駒の存在・合法性）は検査しない。合法手の保証は将棋側の責務"]
}
*/
struct MoveEvent {
    int ply = 0;
    Side side = Side::Black;
    PieceKind piece = PieceKind::Pawn;
    std::optional<Square> from;
    Square to;
    bool drop = false;
    bool promotes = false;
    bool captures = false;
    std::optional<PieceKind> captured;
    bool check = false;
};

/*
{
  "責務": { "MusicNote": "1手から変換された1音を表す（Sonifier の出力、MusicEvaluator の入力）" },
  "フィールド": {
    "ply": "元の手数",
    "onset_tick": "発音の開始位置（PPQ 単位）",
    "duration_ticks": "音の長さ（PPQ 単位）",
    "pitch": "MIDI ノート番号",
    "velocity": "強さ（MIDI 0〜127）"
  }
}
*/
struct MusicNote {
    int ply = 0;
    std::int64_t onset_tick = 0;
    std::int64_t duration_ticks = 0;
    int pitch = 0;
    int velocity = 0;
};

/*
{
  "責務": { "SonifierPreset": "棋譜から音への写像の値を1組にまとめる（交換可能な写像の単位）" },
  "フィールド": {
    "name": "プリセット名",
    "tonic_pitch": "主音の MIDI ノート番号（先手の基準）",
    "scale_degrees": "主音からの半音数の5個（五音音階の度数）",
    "pitch_low": "許容する最低の MIDI ノート番号",
    "pitch_high": "許容する最高の MIDI ノート番号",
    "base_velocity": "通常の手の強さ",
    "capture_velocity_bonus": "駒を取る手に加える強さ",
    "check_velocity_bonus": "王手に加える強さ",
    "ticks_per_event": "1手あたりの時間（PPQ 単位）",
    "drop_extra_ticks": "打つ手に加える長さ（PPQ 単位）",
    "promote_extra_ticks": "成る手に加える長さ（PPQ 単位）"
  },
  "補足": [
    "数値は #362 で仕様が固まるまでの設定値。MIDI の標準範囲と PPQ 480 に合わせた",
    "変更すると契約版（kSonifierContractVersion）を上げる"
  ]
}
*/
struct SonifierPreset {
    std::string name;
    int tonic_pitch = 0;
    std::array<int, 5> scale_degrees{};
    int pitch_low = 0;
    int pitch_high = 0;
    int base_velocity = 0;
    int capture_velocity_bonus = 0;
    int check_velocity_bonus = 0;
    std::int64_t ticks_per_event = 0;
    std::int64_t drop_extra_ticks = 0;
    std::int64_t promote_extra_ticks = 0;
};

/*
{
  "責務": { "first_sonifier_preset": "第1プリセット（五音音階・主音 C4・PPQ 480）を返す" },
  "処理": [
    "1: 主音 60（C4）、音階 0,2,4,7,9、許容音域 48〜96 を設定する #362",
    "2: 強さ 80、駒取り +20、王手 +10 を設定する #362",
    "3: 1手 240 ticks、打ち +240、成り +240 を設定する #362"
  ],
  "引数": ["なし"],
  "戻り値": ["SonifierPreset: 第1プリセット"],
  "副作用": ["なし"],
  "補足": ["値は #362 で実測後に確定する。確定までは本プリセットを既定として扱う"]
}
*/
SonifierPreset first_sonifier_preset();

/*
{
  "責務": { "validate_move_event": "1手の値が Sonifier の入力として妥当かを検査する" },
  "処理": [
    "1: ply が1以上か確認する",
    "2: 升の筋・段が1〜9か確認する",
    "3: 打ちは from を持たず、移動は from を持つことを確認する",
    "4: captures と captured、promotes と drop の組み合わせを確認する"
  ],
  "引数": ["event: 検査する着手"],
  "戻り値": ["std::nullopt: 妥当。文字列: 拒否理由"],
  "副作用": ["なし"],
  "エラー": ["例外は投げない。拒否理由を戻り値で返す"],
  "補足": ["合法性や盤面との整合は検査しない"]
}
*/
std::optional<std::string> validate_move_event(const MoveEvent& event);

/*
{
  "責務": { "SonifyResult": "sonify の結果（音の列、または拒否理由）を表す" },
  "フィールド": {
    "notes": "変換された音の列。error があれば空",
    "error": "拒否理由。無ければ std::nullopt"
  }
}
*/
struct SonifyResult {
    std::vector<MusicNote> notes;
    std::optional<std::string> error;
};

/*
{
  "責務": { "sonify_move": "妥当な1手を1音へ決定論的に変換する" },
  "処理": [
    "1: 駒種を音階の度数（駒種の番号を5で割った余り）へ写す",
    "2: 段の区分（(rank-1)/3）で1オクターブ単位の高さを決める",
    "3: 先手は主音、後手は主音の1オクターブ下とする",
    "4: 駒取り・王手で強さを足し、打ち・成りで長さを足す",
    "5: 開始位置は (ply-1) * ticks_per_event とする"
  ],
  "引数": [
    "event: 検査済みの着手",
    "preset: 写像の値"
  ],
  "戻り値": ["MusicNote: 変換された音"],
  "副作用": ["なし"],
  "エラー": ["event が妥当でない場合の動作は未定義。呼び出し前に validate_move_event で検査する"],
  "補足": ["出力の音高は preset の pitch_low〜pitch_high に収まる（テストで検査）"]
}
*/
MusicNote sonify_move(const MoveEvent& event, const SonifierPreset& preset);

/*
{
  "責務": { "sonify": "着手列を音の列へ変換する（決定論的）" },
  "処理": [
    "1: 各手を validate_move_event で検査する",
    "2: ply が 1, 2, 3 ... の連番であることを確認する",
    "3: 妥当な手を sonify_move で順に変換する"
  ],
  "引数": [
    "events: 着手列（手数の順）",
    "preset: 写像の値"
  ],
  "戻り値": ["SonifyResult: 音の列、または拒否理由"],
  "副作用": ["なし"],
  "エラー": ["拒否された場合は notes を空にし、error に理由を入れる"],
  "補足": ["空の着手列は、空の音列を返す（エラーではない）"]
}
*/
SonifyResult sonify(std::span<const MoveEvent> events, const SonifierPreset& preset);

} // namespace kadoka::music
