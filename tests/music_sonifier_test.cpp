#include "kadoka/music/music_evaluator.hpp"
#include "kadoka/music/sonifier.hpp"

#include <cstdint>
#include <iostream>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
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
    "make_move": "テスト用の着手を作る"
  },
  "処理": [
    "1: 手数・側・駒種・移動先を設定する",
    "2: 移動元を設定する（打ちの時は無し）"
  ],
  "引数": {
    "ply": "手数",
    "side": "着手した側",
    "piece": "駒種",
    "to": "移動先",
    "from": "移動元（打ちの時は std::nullopt）"
  },
  "戻り値": [
    "MoveEvent: 作った着手"
  ]
}
*/
MoveEvent make_move(const int ply, const Side side, const PieceKind piece, const Square to,
                    const std::optional<Square> from) {
    MoveEvent event;
    event.ply = ply;
    event.side = side;
    event.piece = piece;
    event.to = to;
    event.from = from;
    event.drop = !from.has_value();
    return event;
}

/*
{
  "責務": {
    "make_note": "テスト用の音を作る"
  },
  "処理": [
    "1: 手数と音高を設定し、長さと強さは固定値にする"
  ],
  "引数": {
    "ply": "手数",
    "pitch": "MIDI ノート番号"
  },
  "戻り値": [
    "MusicNote: 作った音"
  ]
}
*/
MusicNote make_note(const int ply, const int pitch) {
    MusicNote note;
    note.ply = ply;
    note.onset_tick = static_cast<std::int64_t>(ply - 1) * 240;
    note.duration_ticks = 240;
    note.pitch = pitch;
    note.velocity = 80;
    return note;
}

/*
{
  "責務": {
    "notes_from_pitches": "音高の列から音の列を作る（手数は 1 始まりの連番）"
  },
  "処理": [
    "1: 各音高に手数を付けて音を作る"
  ],
  "引数": {
    "pitches": "MIDI ノート番号の列"
  },
  "戻り値": [
    "std::vector<MusicNote>: 作った音の列"
  ]
}
*/
std::vector<MusicNote> notes_from_pitches(const std::vector<int>& pitches) {
    std::vector<MusicNote> notes;
    for (std::size_t index = 0; index < pitches.size(); ++index)
        notes.push_back(make_note(static_cast<int>(index) + 1, pitches[index]));
    return notes;
}

/*
{
  "責務": {
    "same_breakdown": "2つの点の内訳が成分ごとに一致するかを判定する"
  },
  "処理": [
    "1: 4成分と合計を比べる"
  ],
  "引数": {
    "left": "比較する点",
    "right": "比較する点"
  },
  "戻り値": [
    "一致すれば true"
  ]
}
*/
bool same_breakdown(const MusicScoreBreakdown& left, const MusicScoreBreakdown& right) {
    return left.coherence == right.coherence && left.repetition == right.repetition && left.motif == right.motif &&
           left.cadence == right.cadence && left.total == right.total;
}

/*
{
  "責務": {
    "test_first_preset": "第1プリセットの値と、全組み合わせの音高・強さ・長さの範囲を検査する"
  },
  "処理": [
    "1: 既定の値（主音・音階・音域・強さ・長さ）を確認する",
    "2: 全駒種・全段・両側・駒取り・王手・打ち・成りの組み合わせで音高が音域に収まるか確認する",
    "3: 強さが 0〜127、長さが正であることを確認する"
  ],
  "引数": {},
  "戻り値": ["なし"]
}
*/
void test_first_preset() {
    const SonifierPreset preset = first_sonifier_preset();
    check(preset.name == "first_sonifier_preset_v1", "プリセット名が一致しません");
    check(preset.tonic_pitch == 60, "主音が C4 ではありません");
    check(preset.pitch_low == 48 && preset.pitch_high == 96, "音域が想定と異なります");
    check(preset.ticks_per_event == 240, "1手の長さが想定と異なります");

    const PieceKind pieces[] = {PieceKind::Pawn, PieceKind::Lance,  PieceKind::Knight, PieceKind::Silver,
                                PieceKind::Gold, PieceKind::Bishop, PieceKind::Rook,   PieceKind::King};
    for (const PieceKind piece : pieces) {
        for (int rank = 1; rank <= 9; ++rank) {
            for (const Side side : {Side::Black, Side::White}) {
                for (const bool captures : {false, true}) {
                    for (const bool check_flag : {false, true}) {
                        for (const bool drop : {false, true}) {
                            MoveEvent event = make_move(1, side, piece, Square{5, rank},
                                                        drop ? std::nullopt : std::optional<Square>(Square{5, 5}));
                            event.captures = captures;
                            event.captured = captures ? std::optional<PieceKind>(PieceKind::Gold) : std::nullopt;
                            event.check = check_flag;
                            event.promotes = !drop && rank <= 3 && piece == PieceKind::Pawn;
                            check(!validate_move_event(event).has_value(), "妥当な手が拒否されました");
                            const MusicNote note = sonify_move(event, preset);
                            check(note.pitch >= preset.pitch_low && note.pitch <= preset.pitch_high,
                                  "音高が音域の外に出ました");
                            check(note.velocity >= 0 && note.velocity <= 127, "強さが MIDI の範囲外です");
                            check(note.duration_ticks > 0, "長さが正ではありません");
                        }
                    }
                }
            }
        }
    }

    // 具体値: 先手の歩（度数0・段区分0）は主音そのもの。
    const MusicNote pawn = sonify_move(make_move(1, Side::Black, PieceKind::Pawn, Square{5, 1}, Square{5, 2}), preset);
    check(pawn.pitch == 60, "先手の歩の音高が主音ではありません");
    check(pawn.velocity == 80 && pawn.duration_ticks == 240, "通常手の強さや長さが想定と異なります");

    // 具体値: 後手の飛（度数 2・段区分 2・後手は1オクターブ下）、駒取りと王手。
    MoveEvent rook = make_move(3, Side::White, PieceKind::Rook, Square{2, 9}, Square{2, 8});
    rook.captures = true;
    rook.captured = PieceKind::Silver;
    rook.check = true;
    const MusicNote rook_note = sonify_move(rook, preset);
    check(rook_note.pitch == 74, "後手の飛の音高が想定と異なります");
    check(rook_note.velocity == 110, "駒取りと王手の強さが想定と異なります");
    check(rook_note.onset_tick == 480, "開始位置が ply に対応していません");
}

/*
{
  "責務": {
    "test_validation": "MoveEvent の妥当性と sonify の拒否（連番違い・不正な手）を検査する"
  },
  "処理": [
    "1: 不正な手（ply 0、盤外、打ちに移動元、移動に移動元なし、captures と captured の不一致、打つ手の成り）を拒否する",
    "2: 連番でない ply の列を sonify が拒否し、空の列は空の音列を返すことを確認する"
  ],
  "引数": {},
  "戻り値": ["なし"]
}
*/
void test_validation() {
    const SonifierPreset preset = first_sonifier_preset();
    const MoveEvent valid = make_move(1, Side::Black, PieceKind::Pawn, Square{7, 7}, Square{7, 6});
    check(!validate_move_event(valid).has_value(), "妥当な手が拒否されました");

    MoveEvent bad_ply = valid;
    bad_ply.ply = 0;
    check(validate_move_event(bad_ply).has_value(), "ply 0 が拒否されません");

    MoveEvent off_board = valid;
    off_board.to = Square{10, 1};
    check(validate_move_event(off_board).has_value(), "盤外の移動先が拒否されません");

    MoveEvent drop_with_from = valid;
    drop_with_from.drop = true;
    check(validate_move_event(drop_with_from).has_value(), "打ちに移動元があるのが拒否されません");

    MoveEvent move_without_from = valid;
    move_without_from.from = std::nullopt;
    check(validate_move_event(move_without_from).has_value(), "移動元の無い移動が拒否されません");

    MoveEvent capture_mismatch = valid;
    capture_mismatch.captures = true;
    check(validate_move_event(capture_mismatch).has_value(), "captures と captured の不一致が拒否されません");

    MoveEvent drop_promote = make_move(1, Side::Black, PieceKind::Pawn, Square{5, 5}, std::nullopt);
    drop_promote.promotes = true;
    check(validate_move_event(drop_promote).has_value(), "打つ手の成りが拒否されません");

    const std::vector<MoveEvent> gap = {
        make_move(1, Side::Black, PieceKind::Pawn, Square{7, 7}, Square{7, 6}),
        make_move(3, Side::White, PieceKind::Pawn, Square{3, 3}, Square{3, 4}),
    };
    const SonifyResult rejected = sonify(gap, preset);
    check(rejected.error.has_value(), "連番でない ply が拒否されません");
    check(rejected.notes.empty(), "拒否時に音が残っています");

    const SonifyResult empty = sonify({}, preset);
    check(!empty.error.has_value() && empty.notes.empty(), "空の着手列の扱いが想定と異なります");
}

/*
{
  "責務": {
    "test_sonify_determinism": "同じ着手列と同じプリセットから、同じ音列が得られることを確認する"
  },
  "処理": [
    "1: 同じ着手列を2回 sonify し、音列が一致することを確認する",
    "2: 音列の長さと手数の対応を確認する"
  ],
  "引数": {},
  "戻り値": ["なし"]
}
*/
void test_sonify_determinism() {
    const SonifierPreset preset = first_sonifier_preset();
    std::vector<MoveEvent> events = {
        make_move(1, Side::Black, PieceKind::Pawn, Square{7, 7}, Square{7, 6}),
        make_move(2, Side::White, PieceKind::Pawn, Square{3, 3}, Square{3, 4}),
        make_move(3, Side::Black, PieceKind::Bishop, Square{8, 8}, Square{2, 2}),
    };
    events[2].captures = true;
    events[2].captured = PieceKind::Bishop;
    const SonifyResult first = sonify(events, preset);
    const SonifyResult second = sonify(events, preset);
    check(!first.error.has_value(), "妥当な着手列が拒否されました");
    check(first.notes.size() == events.size(), "音の数が手の数と一致しません");
    for (std::size_t index = 0; index < first.notes.size(); ++index) {
        const MusicNote& left = first.notes[index];
        const MusicNote& right = second.notes[index];
        check(left.pitch == right.pitch && left.velocity == right.velocity && left.onset_tick == right.onset_tick &&
                  left.duration_ticks == right.duration_ticks,
              "同じ入力で音列が一致しません");
    }
}

/*
{
  "責務": {
    "test_rule_scores": "rule-based 採点の既知の例（同音反復・動機・跳躍・終止）の点を検査する"
  },
  "処理": [
    "1: 空の音列と1音の音列の点を確認する",
    "2: 同音4回（反復の減点、終止は主音）の点を確認する",
    "3: 6音の循環（動機の再現、終止は主音以外）の点を確認する",
    "4: 大きな跳躍（滑らかさが0）の点を確認する"
  ],
  "引数": {},
  "戻り値": ["なし"]
}
*/
void test_rule_scores() {
    const EvaluatorConfig config;
    const MusicScoreBreakdown empty = evaluate_notes({}, config);
    check(empty.total == 0 && empty.coherence == 0, "空の音列の点が0ではありません");

    const std::vector<MusicNote> one = notes_from_pitches({60});
    const MusicScoreBreakdown single = evaluate_notes(one, config);
    check(single.coherence == 1000 && single.repetition == 1000, "1音の滑らかさと反復の点が満点ではありません");
    // 合計: 300 + 300 + 0 + 200 = 800
    check(single.cadence == 1000 && single.total == 800, "主音で終わる1音の合計点が想定と異なります");

    // 同音4回: 反復 1000 - 1000*2/4 = 500、終止は主音。合計 300 + 150 + 0 + 200 = 650。
    const MusicScoreBreakdown repeated = evaluate_notes(notes_from_pitches({60, 60, 60, 60}), config);
    check(repeated.coherence == 1000, "同音の滑らかさが満点ではありません");
    check(repeated.repetition == 500, "同音反復の減点が想定と異なります");
    check(repeated.motif == 0, "同音だけの並びが動機として数えられました");
    check(repeated.total == 650, "同音4回の合計点が想定と異なります");

    // 6音の循環: 動機 250、滑らかさ 800、終止（64 は主音でない）0。合計 240 + 300 + 50 + 0 = 590。
    const MusicScoreBreakdown cycle = evaluate_notes(notes_from_pitches({60, 62, 64, 60, 62, 64}), config);
    check(cycle.coherence == 800, "循環の滑らかさが想定と異なります");
    check(cycle.repetition == 1000, "循環に同音反復は無いはずです");
    check(cycle.motif == 250, "動機の再現が想定と異なります");
    check(cycle.cadence == 0, "主音でない終わりの終止点が0ではありません");
    check(cycle.total == 590, "循環の合計点が想定と異なります");

    // 15半音の跳躍: 平均 15 で滑らかさは 0 に収まる。
    const MusicScoreBreakdown leap = evaluate_notes(notes_from_pitches({60, 75}), config);
    check(leap.coherence == 0, "大きな跳躍の滑らかさが0になっていません");
}

/*
{
  "責務": {
    "test_incremental_matches_full": "MusicState の差分更新が、各手の時点の全計算と一致することを確認する"
  },
  "処理": [
    "1: 固定の擬似乱数（線形合同法）で音高の列を作る（同音の連続と循環を含む）",
    "2: 1音ずつ append し、その時点の score と evaluate_notes の結果を比べる"
  ],
  "引数": {},
  "戻り値": ["なし"]
}
*/
void test_incremental_matches_full() {
    const EvaluatorConfig config;
    const std::vector<int> choices = {60, 62, 64, 67, 69, 72, 48, 84};
    std::uint32_t seed = 12345;
    for (int trial = 0; trial < 40; ++trial) {
        MusicState state(config);
        std::vector<MusicNote> notes;
        for (int ply = 1; ply <= 30; ++ply) {
            seed = seed * 1664525u + 1013904223u;
            const std::size_t pick = (seed >> 16) % choices.size();
            // 同音を続けて反復の経路を通す
            const int pitch = (seed & 0x8u) != 0 && !notes.empty() ? notes.back().pitch : choices[pick];
            const MusicNote note = make_note(ply, pitch);
            notes.push_back(note);
            state.append(note);
            const MusicScoreBreakdown incremental = state.score();
            const MusicScoreBreakdown full = evaluate_notes(notes, config);
            check(same_breakdown(incremental, full), "差分更新と全計算の点が一致しません");
        }
        check(state.size() == notes.size(), "追加数が一致しません");
    }
}

/*
{
  "責務": {
    "test_append_move": "MusicState.append_move が Sonifier の音を積み、ply の不一致を状態を変えずに拒否することを確認する"
  },
  "処理": [
    "1: 連番の着手を append_move で積み、各時点の点が sonify + evaluate_notes と一致することを確認する",
    "2: ply が飛んだ着手と不正な着手を拒否し、size が変わらないことを確認する"
  ],
  "引数": {},
  "戻り値": ["なし"]
}
*/
void test_append_move() {
    const EvaluatorConfig config;
    const SonifierPreset preset = first_sonifier_preset();
    const std::vector<MoveEvent> events = {
        make_move(1, Side::Black, PieceKind::Pawn, Square{7, 7}, Square{7, 6}),
        make_move(2, Side::White, PieceKind::Pawn, Square{3, 3}, Square{3, 4}),
        make_move(3, Side::Black, PieceKind::Silver, Square{4, 9}, Square{4, 8}),
        make_move(4, Side::White, PieceKind::Gold, Square{5, 1}, std::nullopt),
    };
    MusicState state(config);
    for (std::size_t index = 0; index < events.size(); ++index) {
        const auto rejected = state.append_move(events[index], preset);
        check(!rejected.has_value(), "連番の着手が拒否されました");
        const SonifyResult sonified = sonify(std::span(events).first(index + 1), preset);
        check(!sonified.error.has_value(), "sonify が連番の着手を拒否しました");
        check(same_breakdown(state.score(), evaluate_notes(sonified.notes, config)),
              "append_move の結果が sonify + evaluate_notes と一致しません");
    }

    MoveEvent skipped = make_move(7, Side::Black, PieceKind::Pawn, Square{1, 7}, Square{1, 6});
    check(state.append_move(skipped, preset).has_value(), "ply の飛んだ着手が拒否されません");
    check(state.size() == events.size(), "拒否された着手で状態が変わりました");

    MoveEvent invalid = make_move(5, Side::Black, PieceKind::Pawn, Square{1, 7}, Square{1, 6});
    invalid.captures = true;
    check(state.append_move(invalid, preset).has_value(), "不正な着手が拒否されません");
    check(state.size() == events.size(), "不正な着手で状態が変わりました");
}

/*
{
  "責務": {
    "test_config_validation": "採点の設定の検査（重みの和、主音の範囲）と、MusicState の構築時の拒否を確認する"
  },
  "処理": [
    "1: 既定の設定が妥当であることを確認する",
    "2: 重みの和が1000でない設定、主音の音度が範囲外の設定、負の重みを拒否する",
    "3: 不正な設定で MusicState と evaluate_notes が std::invalid_argument を投げることを確認する"
  ],
  "引数": {},
  "戻り値": ["なし"]
}
*/
void test_config_validation() {
    const EvaluatorConfig config;
    check(!validate_evaluator_config(config).has_value(), "既定の設定が拒否されました");

    EvaluatorConfig bad_sum = config;
    bad_sum.weight_motif = 100;
    check(validate_evaluator_config(bad_sum).has_value(), "重みの和が1000でない設定が拒否されません");

    EvaluatorConfig bad_tonic = config;
    bad_tonic.tonic_pitch_class = 12;
    check(validate_evaluator_config(bad_tonic).has_value(), "主音の範囲外が拒否されません");

    EvaluatorConfig negative = config;
    negative.weight_coherence = -100;
    negative.weight_repetition = 600;
    check(validate_evaluator_config(negative).has_value(), "負の重みが拒否されません");

    bool state_threw = false;
    try {
        MusicState state(bad_sum);
    } catch (const std::invalid_argument&) {
        state_threw = true;
    }
    check(state_threw, "MusicState が不正な設定を拒否しません");

    bool evaluate_threw = false;
    try {
        (void)evaluate_notes(notes_from_pitches({60}), bad_tonic);
    } catch (const std::invalid_argument&) {
        evaluate_threw = true;
    }
    check(evaluate_threw, "evaluate_notes が不正な設定を拒否しません");
}

/*
{
  "責務": {
    "test_side_mirror": "先後反転で音高だけが1オクターブ下がり、他の値が変わらないことを全組み合わせで検査する"
  },
  "処理": [
    "1: 全駒種・全段・駒取り・王手・打ち・成りの組み合わせで、先手の手と後手の手（移動元・移動先・種類は同じ）を作る",
    "2: 後手の音高が先手の音高より 12 低いことを確認する",
    "3: 強さと長さが先後で同じであることを確認する"
  ],
  "引数": {},
  "戻り値": ["なし"]
}
*/
void test_side_mirror() {
    const SonifierPreset preset = first_sonifier_preset();
    const PieceKind pieces[] = {PieceKind::Pawn, PieceKind::Lance,  PieceKind::Knight, PieceKind::Silver,
                                PieceKind::Gold, PieceKind::Bishop, PieceKind::Rook,   PieceKind::King};
    for (const PieceKind piece : pieces) {
        for (int rank = 1; rank <= 9; ++rank) {
            for (const bool captures : {false, true}) {
                for (const bool drop : {false, true}) {
                    MoveEvent black = make_move(1, Side::Black, piece, Square{5, rank},
                                                drop ? std::nullopt : std::optional<Square>(Square{5, 5}));
                    black.captures = captures;
                    black.captured = captures ? std::optional<PieceKind>(PieceKind::Gold) : std::nullopt;
                    black.promotes = !drop && rank <= 3 && piece == PieceKind::Pawn;
                    MoveEvent white = black;
                    white.side = Side::White;
                    const MusicNote black_note = sonify_move(black, preset);
                    const MusicNote white_note = sonify_move(white, preset);
                    check(black_note.pitch - white_note.pitch == 12, "先後反転で音高が1オクターブ下がっていません");
                    check(black_note.velocity == white_note.velocity, "先後で強さが変わりました");
                    check(black_note.duration_ticks == white_note.duration_ticks, "先後で長さが変わりました");
                }
            }
        }
    }
}

} // namespace

int main() {
    const std::vector<std::pair<const char*, void (*)()>> tests = {
        {"first_preset", test_first_preset},
        {"side_mirror", test_side_mirror},
        {"validation", test_validation},
        {"sonify_determinism", test_sonify_determinism},
        {"rule_scores", test_rule_scores},
        {"incremental_matches_full", test_incremental_matches_full},
        {"append_move", test_append_move},
        {"config_validation", test_config_validation},
    };
    int failed = 0;
    for (const auto& [name, test] : tests) {
        try {
            test();
        } catch (const std::exception& error) {
            ++failed;
            std::cerr << "FAILED " << name << ": " << error.what() << '\n';
        }
    }
    if (failed != 0) {
        std::cerr << failed << " 件の検査が失敗しました\n";
        return 1;
    }
    std::cout << "music_sonifier_test: " << tests.size() << " 件の検査が成功しました\n";
    return 0;
}
