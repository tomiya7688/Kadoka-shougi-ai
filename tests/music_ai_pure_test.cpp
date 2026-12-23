#include "kadoka/music/music_ai.hpp"

#include <cmath>
#include <functional>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::music::DegeneracyFlags;
using kadoka::music::MoveEvent;
using kadoka::music::MusicEvaluator;
using kadoka::music::MusicGuard;
using kadoka::music::MusicScore;
using kadoka::music::MusicSelection;
using kadoka::music::MusicState;
using kadoka::music::MusicWeights;
using kadoka::music::NoteEvent;
using kadoka::music::PieceKind;
using kadoka::music::RuleMusicEvaluator;
using kadoka::music::select_move;
using kadoka::music::Side;
using kadoka::music::SonifierPreset;
using kadoka::music::sonify_move;
using kadoka::music::validate_move;
using kadoka::music::validate_preset;

/*
{
  "責務": { "require": "条件が偽なら失敗理由を付けて例外を送出する" },
  "処理": ["条件を確かめる", "偽なら例外を送出する"],
  "引数": { "condition": "期待する条件", "message": "失敗時の理由" },
  "戻り値": {},
  "エラー": { "std::runtime_error": "条件が偽" }
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": { "near": "2つの実数が許容誤差内で等しいかを判定する" },
  "処理": ["差の絶対値を求める", "許容誤差と比べる"],
  "引数": { "a": "比較する値", "b": "比較する値", "tolerance": "許容誤差" },
  "戻り値": { "equal": "許容誤差内なら true" }
}
*/
bool near(const double a, const double b, const double tolerance = 1e-9) {
    return std::fabs(a - b) <= tolerance;
}

/*
{
  "責務": { "make_move": "テストで使う通常の着手を作る" },
  "処理": ["移動先と駒の種類を設定する", "移動元は1一から1一へ固定する"],
  "引数": {
    "to_file": "移動先の筋",
    "to_rank": "移動先の段",
    "piece": "駒の種類",
    "side": "先後"
  },
  "戻り値": { "move": "作成した着手" }
}
*/
MoveEvent make_move(const int to_file, const int to_rank, const PieceKind piece = PieceKind::Pawn,
                    const Side side = Side::Black) {
    MoveEvent move;
    move.side = side;
    move.piece = piece;
    move.from_file = 1;
    move.from_rank = 1;
    move.to_file = to_file;
    move.to_rank = to_rank;
    return move;
}

/*
{
  "責務": { "make_note": "テストで使う音を作る（状態テスト用）" },
  "処理": ["音高だけを設定する"],
  "引数": { "pitch": "MIDI ノート番号" },
  "戻り値": { "note": "作成した音" }
}
*/
NoteEvent make_note(const int pitch) {
    NoteEvent note;
    note.pitch = pitch;
    note.duration_beats = 1.0;
    note.velocity = 64;
    return note;
}

/*
{
  "責務": { "test_pitch_table": "基準音からの音高が筋と段の規則どおりになるかを検証する" },
  "処理": ["筋ごとの度数を確かめる", "段ごとのオクターブを確かめる"]
}
*/
void test_pitch_table() {
    const SonifierPreset preset;
    require(sonify_move(make_move(1, 1), preset).pitch == 48, "1筋1段は基準音");
    require(sonify_move(make_move(2, 1), preset).pitch == 50, "2筋は長2度上");
    require(sonify_move(make_move(3, 1), preset).pitch == 52, "3筋は長3度上");
    require(sonify_move(make_move(4, 1), preset).pitch == 55, "4筋は完全5度上");
    require(sonify_move(make_move(5, 1), preset).pitch == 57, "5筋は長6度上");
    require(sonify_move(make_move(6, 1), preset).pitch == 48, "6筋は1筋と同じ度数に戻る");
    require(sonify_move(make_move(1, 4), preset).pitch == 60, "4段は1オクターブ上");
    require(sonify_move(make_move(1, 7), preset).pitch == 72, "7段は2オクターブ上");
}

/*
{
  "責務": { "test_sonify_deterministic": "同じ着手と版からは必ず同じ音になることを検証する" },
  "処理": ["同じ入力を2回変換する", "全フィールドが一致することを確かめる"]
}
*/
void test_sonify_deterministic() {
    const SonifierPreset preset;
    const MoveEvent move = make_move(7, 5, PieceKind::Rook, Side::White);
    const NoteEvent first = sonify_move(move, preset);
    const NoteEvent second = sonify_move(move, preset);
    require(first.pitch == second.pitch, "pitch は一致する");
    require(near(first.duration_beats, second.duration_beats), "duration は一致する");
    require(first.velocity == second.velocity, "velocity は一致する");
    require(first.channel == second.channel, "channel は一致する");
    require(first.tension_event == second.tension_event, "tension_event は一致する");
}

/*
{
  "責務": { "test_duration_and_drop": "駒の音価と打ちによる係数を検証する" },
  "処理": ["歩と玉の音価を確かめる", "打ちは音価を半分にすることを確かめる"]
}
*/
void test_duration_and_drop() {
    const SonifierPreset preset;
    require(near(sonify_move(make_move(1, 1, PieceKind::Pawn), preset).duration_beats, 0.25), "歩の音価");
    require(near(sonify_move(make_move(1, 1, PieceKind::King), preset).duration_beats, 1.5), "玉の音価");

    MoveEvent drop = make_move(1, 1, PieceKind::Gold);
    drop.is_drop = true;
    drop.from_file = 0;
    drop.from_rank = 0;
    require(near(sonify_move(drop, preset).duration_beats, 0.375), "打ちは金の音価の半分");
}

/*
{
  "責務": { "test_velocity_and_flags": "駒取り・王手・成りによる強さと緊張イベントを検証する" },
  "処理": [
    "何もない手の強さを確かめる",
    "駒取りと王手と成りを加えた強さを確かめる",
    "上限の127で丸められることを確かめる",
    "緊張イベントの判定を確かめる"
  ]
}
*/
void test_velocity_and_flags() {
    const SonifierPreset preset;
    require(sonify_move(make_move(1, 1), preset).velocity == 64, "基準の強さ");
    require(!sonify_move(make_move(1, 1), preset).tension_event, "静かな手は緊張でない");

    MoveEvent capture = make_move(1, 1);
    capture.capture = true;
    require(sonify_move(capture, preset).velocity == 88, "駒取りの加算");
    require(sonify_move(capture, preset).tension_event, "駒取りは緊張イベント");

    MoveEvent all = capture;
    all.check = true;
    all.promoted = true;
    require(sonify_move(all, preset).velocity == 112, "駒取り・王手・成りの加算");

    SonifierPreset loud = preset;
    loud.base_velocity = 120;
    require(sonify_move(all, loud).velocity == 127, "強さは127で丸める");
}

/*
{
  "責務": { "test_side_flip": "先後の反転はチャンネルだけを変えることを検証する" },
  "処理": ["同じ駒と座標で先後だけ変えた着手を比べる", "音高・音価・強さが同じでチャンネルだけ異なることを確かめる"]
}
*/
void test_side_flip() {
    const SonifierPreset preset;
    const NoteEvent black = sonify_move(make_move(3, 5, PieceKind::Bishop, Side::Black), preset);
    const NoteEvent white = sonify_move(make_move(3, 5, PieceKind::Bishop, Side::White), preset);
    require(black.pitch == white.pitch, "先後で音高は変わらない");
    require(near(black.duration_beats, white.duration_beats), "先後で音価は変わらない");
    require(black.velocity == white.velocity, "先後で強さは変わらない");
    require(black.channel == 0 && white.channel == 1, "チャンネルだけ先手0と後手1で分かれる");
}

/*
{
  "責務": { "test_invalid_inputs": "座標・打ち・設定の不正入力が例外になることを検証する" },
  "処理": ["範囲外の座標を拒否する", "打ちと移動元の不整合を拒否する", "写像の範囲外の値を拒否する"]
}
*/
void test_invalid_inputs() {
    const SonifierPreset preset;
    bool thrown = false;

    thrown = false;
    try {
        sonify_move(make_move(0, 1), preset);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "筋0は拒否する");

    thrown = false;
    try {
        sonify_move(make_move(1, 10), preset);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "段10は拒否する");

    MoveEvent bad_drop = make_move(1, 1);
    bad_drop.is_drop = true;
    thrown = false;
    try {
        validate_move(bad_drop);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "打ちで移動元が0以外なら拒否する");

    MoveEvent no_origin = make_move(1, 1);
    no_origin.from_file = 0;
    thrown = false;
    try {
        validate_move(no_origin);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "打ちでない時の移動元0は拒否する");

    SonifierPreset high = preset;
    high.base_pitch = 95;
    thrown = false;
    try {
        validate_preset(high);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "基準音95は拒否する");

    high.base_pitch = 94;
    validate_preset(high);
}

/*
{
  "責務": { "test_state_append": "音列状態が増分で更新され、元の状態を変えないことを検証する" },
  "処理": [
    "追加しても元の状態が変わらないことを確かめる",
    "窓を超えた古い音が捨てられることを確かめる",
    "フレーズ内の位置が循環することを確かめる",
    "緊張の連続数が静かな手で0に戻ることを確かめる"
  ]
}
*/
void test_state_append() {
    const MusicState empty;
    const MusicState one = empty.append(make_note(48));
    require(empty.total_notes() == 0 && empty.recent().empty(), "元の状態は変わらない");
    require(one.total_notes() == 1 && one.recent().size() == 1, "追加後の状態を得る");

    MusicState windowed(3, 4);
    for (int i = 0; i < 5; ++i)
        windowed = windowed.append(make_note(48 + i));
    require(windowed.recent().size() == 3, "窓の大きさを超えない");
    require(windowed.recent().front().pitch == 50, "古い音から捨てる");
    require(windowed.total_notes() == 5, "総数は窓と無関係に数える");

    MusicState phrase(32, 4);
    for (int i = 0; i < 4; ++i)
        phrase = phrase.append(make_note(48));
    require(phrase.phrase_position() == 0, "フレーズ長4で循環する");
    phrase = phrase.append(make_note(48));
    require(phrase.phrase_position() == 1, "循環後は1から数える");

    NoteEvent capture = make_note(48);
    capture.tension_event = true;
    MusicState tense = empty.append(capture).append(capture);
    require(tense.tension() == 2, "緊張イベントが続くと連続数が増える");
    tense = tense.append(make_note(50));
    require(tense.tension() == 0, "静かな手で緊張は0に戻る");

    bool thrown = false;
    try {
        MusicState bad(0, 4);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "窓0は拒否する");
}

/*
{
  "責務": { "test_rule_evaluator": "規則評価の4項目と重み付き合計を検証する" },
  "処理": [
    "空の音列の値を確かめる",
    "同音の反復は反復項目を0にすることを確かめる",
    "大きな跳躍が跳躍項目を下げることを確かめる",
    "末尾が主音でなければ終止項目が0になることを確かめる",
    "不正な重みと跳躍上限を拒否する"
  ]
}
*/
void test_rule_evaluator() {
    const RuleMusicEvaluator evaluator;

    const MusicScore empty = evaluator.evaluate(MusicState());
    require(near(empty.scale, 1.0) && near(empty.leap, 1.0) && near(empty.repetition, 1.0), "空の音列は3項目が1");
    require(near(empty.cadence, 0.0), "空の音列の終止は0");
    require(near(empty.total, 0.8), "空の音列の合計は重み0.8");

    MusicState repeated;
    for (int i = 0; i < 5; ++i)
        repeated = repeated.append(make_note(48));
    const MusicScore same = evaluator.evaluate(repeated);
    require(near(same.repetition, 0.0), "同音の反復は反復項目0");
    require(near(same.leap, 1.0) && near(same.cadence, 1.0), "同音は跳躍なし、主音で終止");
    require(near(same.total, 0.7), "同音反復の合計は0.7");

    MusicState leap;
    leap = leap.append(make_note(48)).append(make_note(84));
    require(near(evaluator.evaluate(leap).leap, 0.0), "オクターブ超えの跳躍は跳躍項目0");

    MusicState not_tonic;
    not_tonic = not_tonic.append(make_note(48)).append(make_note(50));
    require(near(evaluator.evaluate(not_tonic).cadence, 0.0), "末尾が主音でないと終止0");

    MusicWeights zero;
    zero.scale = zero.leap = zero.repetition = zero.cadence = 0.0;
    bool thrown = false;
    try {
        RuleMusicEvaluator bad(SonifierPreset(), zero);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "重みの合計が0は拒否する");

    MusicWeights negative;
    negative.leap = -0.1;
    thrown = false;
    try {
        RuleMusicEvaluator bad(SonifierPreset(), negative);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "負の重みは拒否する");

    thrown = false;
    try {
        RuleMusicEvaluator bad(SonifierPreset(), MusicWeights(), 25);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "跳躍上限25は拒否する");
}

/*
{
  "責務": { "test_guard": "単純反復と長い同音連続の検出を検証する" },
  "処理": [
    "4音未満では検出しないことを確かめる",
    "同音が続く音列を検出することを確かめる",
    "変化のある音列は検出しないことを確かめる",
    "不正な許容値を拒否する"
  ]
}
*/
void test_guard() {
    const MusicGuard guard;

    MusicState short_state;
    short_state = short_state.append(make_note(48)).append(make_note(48)).append(make_note(48));
    require(!guard.inspect(short_state).any(), "3音では検出しない");

    MusicState constant = short_state.append(make_note(48));
    const DegeneracyFlags flags = guard.inspect(constant);
    require(flags.constant_run && flags.trivial_repetition, "同音4つは両方検出する");

    MusicState varied;
    for (const int pitch : {48, 50, 52, 55, 57})
        varied = varied.append(make_note(pitch));
    require(!guard.inspect(varied).any(), "変化のある音列は検出しない");

    bool thrown = false;
    try {
        MusicGuard bad(1, 0.5);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "同音連続の許容長1は拒否する");

    thrown = false;
    try {
        MusicGuard bad(4, 1.5);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "隣接同音割合1.5は拒否する");
}

/*
{
  "責務": { "test_select_move": "着手選択の空候補・同点・罰則・決定性を検証する" },
  "処理": [
    "空の候補を拒否する",
    "同点では先に並んだ候補を選ぶ",
    "退化した候補が罰則で下がることを確かめる",
    "同じ入力で同じ結果になることを確かめる"
  ]
}
*/
void test_select_move() {
    const SonifierPreset preset;
    const RuleMusicEvaluator evaluator;
    const MusicGuard guard;

    bool thrown = false;
    try {
        select_move(MusicState(), {}, preset, evaluator, guard, 0.5);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "候補が空なら拒否する");

    thrown = false;
    try {
        select_move(MusicState(), {make_move(1, 1)}, preset, evaluator, guard, -1.0);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "負の罰則は拒否する");

    const std::vector<MoveEvent> tied{make_move(2, 2), make_move(2, 2)};
    const MusicSelection tie = select_move(MusicState(), tied, preset, evaluator, guard, 0.5);
    require(tie.index == 0, "同点は先に並んだ候補");

    /* 同じ音が3つ続いた後の候補。1つ目は4つ目の同音で同音連続になり、罰則の対象になる */
    MusicState run;
    for (int i = 0; i < 3; ++i)
        run = run.append(make_note(48));
    const MusicGuard run_guard(4, 1.0);
    const std::vector<MoveEvent> moves{make_move(1, 1), make_move(3, 1)};

    const MusicSelection no_penalty = select_move(run, moves, preset, evaluator, run_guard, 0.0);
    require(no_penalty.index == 0, "罰則0なら得点の高い同音が選ばれる");
    require(no_penalty.flags.constant_run, "同音連続が検出される");

    const MusicSelection penalized = select_move(run, moves, preset, evaluator, run_guard, 0.5);
    require(penalized.index == 1, "罰則が大きいと退化した候補を避ける");
    require(!penalized.flags.any(), "選ばれた候補は退化していない");
    require(near(penalized.final_score, penalized.score.total), "罰則のない候補の最終得点は合計と等しい");

    const MusicSelection again = select_move(run, moves, preset, evaluator, run_guard, 0.5);
    require(again.index == penalized.index && near(again.final_score, penalized.final_score),
            "同じ入力は同じ結果になる");
}

/*
{
  "責務": { "run_test": "1つの試験を実行し、結果を表示する" },
  "処理": ["試験を実行する", "例外があれば失敗として表示する"],
  "引数": { "name": "試験名", "body": "試験本体" },
  "戻り値": { "passed": "成功なら true" }
}
*/
bool run_test(const std::string& name, const std::function<void()>& body) {
    try {
        body();
        std::cout << "[PASS] " << name << '\n';
        return true;
    } catch (const std::exception& error) {
        std::cout << "[FAIL] " << name << ": " << error.what() << '\n';
        return false;
    }
}

} // namespace

/*
{
  "責務": { "main": "音楽AI純粋部分の試験を全て実行し、失敗があれば非0を返す" },
  "処理": ["各試験を実行する", "失敗件数を数える", "失敗が無ければ0を返す"],
  "戻り値": { "exit_code": "全試験が成功すれば0" }
}
*/
int main() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests{
        {"pitch_table", test_pitch_table},
        {"sonify_deterministic", test_sonify_deterministic},
        {"duration_and_drop", test_duration_and_drop},
        {"velocity_and_flags", test_velocity_and_flags},
        {"side_flip", test_side_flip},
        {"invalid_inputs", test_invalid_inputs},
        {"state_append", test_state_append},
        {"rule_evaluator", test_rule_evaluator},
        {"guard", test_guard},
        {"select_move", test_select_move},
    };
    int failures = 0;
    for (const auto& [name, body] : tests) {
        if (!run_test(name, body))
            ++failures;
    }
    std::cout << "失敗: " << failures << " / " << tests.size() << '\n';
    return failures == 0 ? 0 : 1;
}
