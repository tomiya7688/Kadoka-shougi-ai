#include "kadoka/music/sonifier.hpp"

#include <cstddef>
#include <string>

namespace kadoka::music {

namespace {

/*
{
  "責務": { "in_board": "升の筋・段が盤の範囲（1〜9）にあるかを判定する" },
  "処理": ["1: 筋と段が 1 以上 kBoardSize 以下かを確認する"],
  "引数": ["square: 判定する升"],
  "戻り値": ["範囲内なら true"],
  "副作用": ["なし"],
  "エラー": ["例外は投げない"]
}
*/
bool in_board(const Square& square) {
    return square.file >= 1 && square.file <= kBoardSize && square.rank >= 1 && square.rank <= kBoardSize;
}

/*
{
  "責務": { "piece_index": "駒種を 0 始まりの番号へ変換する" },
  "処理": ["1: enum の値を整数へ変換して返す"],
  "引数": ["piece: 駒種"],
  "戻り値": ["0〜7 の番号"],
  "副作用": ["なし"],
  "エラー": ["例外は投げない"],
  "補足": ["駒種の並びを変えると音の写像が変わるため、契約版を上げること"]
}
*/
int piece_index(const PieceKind piece) {
    return static_cast<int>(piece);
}

} // namespace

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
  "エラー": ["例外は投げない"],
  "補足": ["値は #362 で実測後に確定する。PPQ 480 と MIDI の範囲 0〜127 に合わせた"]
}
*/
SonifierPreset first_sonifier_preset() {
    SonifierPreset preset;
    preset.name = std::string(kFirstPresetName);
    preset.tonic_pitch = 60;                // #362 主音 C4
    preset.scale_degrees = {0, 2, 4, 7, 9}; // #362 五音音階
    preset.pitch_low = 48;                  // #362 許容音域 C3
    preset.pitch_high = 96;                 // #362 許容音域 C7
    preset.base_velocity = 80;              // #362 MIDI 標準範囲内の既定強さ
    preset.capture_velocity_bonus = 20;     // #362 駒取りの強さ加算
    preset.check_velocity_bonus = 10;       // #362 王手の強さ加算
    preset.ticks_per_event = 240;           // #362 PPQ 480 の 8 分音符
    preset.drop_extra_ticks = 240;          // #362 打つ手の長さ加算
    preset.promote_extra_ticks = 240;       // #362 成る手の長さ加算
    return preset;
}

/*
{
  "責務": { "validate_move_event": "1手の値が Sonifier の入力として妥当かを検査する" },
  "処理": [
    "1: ply が 1 以上か確認する",
    "2: 升の筋・段が盤内か確認する",
    "3: 打ちは from を持たず、移動は from を持ち盤内であることを確認する",
    "4: captures と captured、promotes と drop の組み合わせを確認する"
  ],
  "引数": ["event: 検査する着手"],
  "戻り値": ["std::nullopt: 妥当。文字列: 拒否理由"],
  "副作用": ["なし"],
  "エラー": ["例外は投げない。拒否理由を戻り値で返す"],
  "補足": ["合法性や盤面との整合は検査しない"]
}
*/
std::optional<std::string> validate_move_event(const MoveEvent& event) {
    if (event.ply < 1)
        return std::string("ply は 1 以上である必要があります");
    if (!in_board(event.to))
        return std::string("移動先の升が盤の範囲外です");
    if (event.drop) {
        if (event.from.has_value())
            return std::string("打つ手は移動元の升を持てません");
        if (event.promotes)
            return std::string("打つ手は成れません");
    } else {
        if (!event.from.has_value())
            return std::string("移動する手は移動元の升が必要です");
        if (!in_board(*event.from))
            return std::string("移動元の升が盤の範囲外です");
    }
    if (event.captures != event.captured.has_value())
        return std::string("captures と captured の組み合わせが不正です");
    return std::nullopt;
}

/*
{
  "責務": { "sonify_move": "妥当な1手を1音へ決定論的に変換する" },
  "処理": [
    "1: 駒種の番号を音階の段数（5）で割った余りを音階の度数にする",
    "2: 段の区分 (rank-1)/3 に 12 を掛けて高さを決める",
    "3: 後手は主音の1オクターブ下とする",
    "4: 駒取り・王手で強さを足す（上限 127）",
    "5: 打ち・成りで長さを足し、開始位置は (ply-1) * ticks_per_event とする"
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
MusicNote sonify_move(const MoveEvent& event, const SonifierPreset& preset) {
    const std::size_t degree_count = preset.scale_degrees.size();
    const int degree = preset.scale_degrees[static_cast<std::size_t>(piece_index(event.piece)) % degree_count];
    const int octave_up = (event.to.rank - 1) / 3; // 段の区分 0〜2
    const int side_shift = event.side == Side::White ? -12 : 0;
    const int pitch = preset.tonic_pitch + side_shift + degree + 12 * octave_up;

    int velocity = preset.base_velocity;
    if (event.captures)
        velocity += preset.capture_velocity_bonus;
    if (event.check)
        velocity += preset.check_velocity_bonus;
    if (velocity > 127)
        velocity = 127;

    std::int64_t duration = preset.ticks_per_event;
    if (event.drop)
        duration += preset.drop_extra_ticks;
    if (event.promotes)
        duration += preset.promote_extra_ticks;

    MusicNote note;
    note.ply = event.ply;
    note.onset_tick = static_cast<std::int64_t>(event.ply - 1) * preset.ticks_per_event;
    note.duration_ticks = duration;
    note.pitch = pitch;
    note.velocity = velocity;
    return note;
}

/*
{
  "責務": { "sonify": "着手列を音の列へ変換する（決定論的）" },
  "処理": [
    "1: 各手を validate_move_event で検査し、拒否なら理由を返す",
    "2: ply が 1, 2, 3 ... の連番であることを確認し、違えば理由を返す",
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
SonifyResult sonify(std::span<const MoveEvent> events, const SonifierPreset& preset) {
    SonifyResult result;
    result.notes.reserve(events.size());
    for (std::size_t index = 0; index < events.size(); ++index) {
        const MoveEvent& event = events[index];
        if (auto reason = validate_move_event(event); reason.has_value()) {
            result.notes.clear();
            result.error = "手 " + std::to_string(index + 1) + ": " + *reason;
            return result;
        }
        if (event.ply != static_cast<int>(index) + 1) {
            result.notes.clear();
            result.error = "手 " + std::to_string(index + 1) + ": ply は連番である必要があります";
            return result;
        }
        result.notes.push_back(sonify_move(event, preset));
    }
    return result;
}

} // namespace kadoka::music
