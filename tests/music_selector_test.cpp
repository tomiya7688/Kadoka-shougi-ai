#include "kadoka/music/music_guard.hpp"
#include "kadoka/music/music_selector.hpp"

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <optional>
#include <span>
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
    "make_move": "テスト用の着手を作る（非成り・駒取りなし）"
  },
  "処理": [
    "1: 手数・側・駒種・移動先・移動元を設定する"
  ],
  "引数": {
    "ply": "手数",
    "side": "着手した側",
    "piece": "駒種",
    "from": "移動元",
    "to": "移動先"
  },
  "戻り値": [
    "MoveEvent: 作った着手"
  ]
}
*/
MoveEvent make_move(const int ply, const Side side, const PieceKind piece, const Square from, const Square to) {
    MoveEvent event;
    event.ply = ply;
    event.side = side;
    event.piece = piece;
    event.from = from;
    event.to = to;
    return event;
}

/*
{
  "責務": {
    "make_note": "テスト用の音を作る"
  },
  "処理": [
    "1: 手数と音高を設定し、他の値は固定にする"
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
    note.pitch = pitch;
    note.duration_ticks = 240;
    note.velocity = 80;
    return note;
}

/*
{
  "責務": {
    "test_selector_empty_and_terminal": "候補が空・終局の時に選ばず、状態を変えないことを確認する"
  },
  "処理": [
    "1: 候補が空なら NoCandidates を返すことを確認する",
    "2: 終局なら候補があっても Terminal を返すことを確認する",
    "3: どちらでも状態の手数が変わらないことを確認する"
  ],
  "引数": {},
  "戻り値": [""]
}
*/
void test_selector_empty_and_terminal() {
    const SonifierPreset preset = first_sonifier_preset();
    MusicState state(EvaluatorConfig{});
    const std::vector<MoveEvent> none;
    const auto empty = select_music_move(state, none, preset, false);
    check(empty.status == SelectionStatus::NoCandidates, "空の候補は NoCandidates");
    check(empty.totals.empty(), "空の候補では点を記録しない");

    const std::vector<MoveEvent> candidates = {
        make_move(1, Side::Black, PieceKind::Pawn, {7, 7}, {7, 6}),
    };
    const auto terminal = select_music_move(state, candidates, preset, true);
    check(terminal.status == SelectionStatus::Terminal, "終局は Terminal");
    check(terminal.totals.empty(), "終局では点を記録しない");
    check(state.size() == 0, "選択は状態を変えない");
}

/*
{
  "責務": {
    "test_selector_rejects_bad_candidate": "妥当でない候補があれば Rejected を返し、理由を残すことを確認する"
  },
  "処理": [
    "1: 手数が次の手数と違う候補を含む時に Rejected を返すことを確認する",
    "2: 理由に候補の番号が入ることを確認する"
  ],
  "引数": {},
  "戻り値": [""]
}
*/
void test_selector_rejects_bad_candidate() {
    const SonifierPreset preset = first_sonifier_preset();
    MusicState state(EvaluatorConfig{});
    const std::vector<MoveEvent> candidates = {
        make_move(1, Side::Black, PieceKind::Pawn, {7, 7}, {7, 6}),
        make_move(3, Side::Black, PieceKind::Pawn, {7, 7}, {7, 6}),
    };
    const auto result = select_music_move(state, candidates, preset, false);
    check(result.status == SelectionStatus::Rejected, "手数の違う候補は Rejected");
    check(result.error.has_value(), "拒否理由が入る");
    check(result.error->find("候補 1") != std::string::npos, "拒否理由に候補番号が入る");
    check(result.totals.empty(), "拒否時は点を残さない");
}

/*
{
  "責務": {
    "test_selector_matches_manual_argmax": "選んだ候補が、候補ごとに別々に求めた点の最大と一致することを確認する"
  },
  "処理": [
    "1: 既に数手ある状態を作る",
    "2: 各候補を別の状態に追加して点を求める",
    "3: 選ばれた番号が最大点の候補と一致し、同点なら先頭になることを確認する",
    "4: 選ばれた点が追加後の状態の score と一致することを確認する"
  ],
  "引数": {},
  "戻り値": [""]
}
*/
void test_selector_matches_manual_argmax() {
    const SonifierPreset preset = first_sonifier_preset();
    MusicState state(EvaluatorConfig{});
    const std::vector<MoveEvent> history = {
        make_move(1, Side::Black, PieceKind::Rook, {2, 8}, {2, 5}),
        make_move(2, Side::White, PieceKind::Bishop, {8, 2}, {5, 5}),
        make_move(3, Side::Black, PieceKind::Gold, {5, 9}, {4, 8}),
    };
    for (const MoveEvent& event : history) {
        check(!state.append_move(event, preset).has_value(), "履歴の追加は成功する");
    }
    const std::vector<MoveEvent> candidates = {
        make_move(4, Side::White, PieceKind::Silver, {4, 1}, {3, 2}),
        make_move(4, Side::White, PieceKind::Pawn, {5, 7}, {5, 6}),
        make_move(4, Side::White, PieceKind::Gold, {6, 1}, {5, 2}),
    };

    std::vector<int> manual;
    for (const MoveEvent& candidate : candidates) {
        MusicState trial = state;
        check(!trial.append_move(candidate, preset).has_value(), "候補は妥当");
        manual.push_back(trial.score().total);
    }
    std::size_t expected = 0;
    for (std::size_t i = 1; i < manual.size(); ++i) {
        if (manual[i] > manual[expected])
            expected = i;
    }

    const auto result = select_music_move(state, candidates, preset, false);
    check(result.status == SelectionStatus::Selected, "妥当な候補があれば Selected");
    check(result.totals == manual, "候補ごとの点が手動の計算と一致する");
    check(result.index == expected, "最大点の候補を選ぶ");
    check(result.score.total == manual[expected], "選んだ候補の点を返す");
    check(state.size() == history.size(), "選択は状態を変えない");
}

/*
{
  "責務": {
    "test_selector_tie_takes_first": "同点の候補があれば先頭を選ぶことを確認する"
  },
  "処理": [
    "1: 同じ着手を2つ並べて同点にする",
    "2: 先頭の番号 0 が選ばれることを確認する"
  ],
  "引数": {},
  "戻り値": [""]
}
*/
void test_selector_tie_takes_first() {
    const SonifierPreset preset = first_sonifier_preset();
    MusicState state(EvaluatorConfig{});
    const MoveEvent same = make_move(1, Side::Black, PieceKind::Pawn, {7, 7}, {7, 6});
    const std::vector<MoveEvent> candidates = {same, same};
    const auto result = select_music_move(state, candidates, preset, false);
    check(result.status == SelectionStatus::Selected, "同点でも選ぶ");
    check(result.totals.size() == 2 && result.totals[0] == result.totals[1], "候補の点が同じ");
    check(result.index == 0, "同点は先頭を選ぶ");
}

/*
{
  "責務": {
    "test_degeneracy_constant_run": "同じ音の連続を反復として検出することを確認する"
  },
  "処理": [
    "1: 同じ音高の10音を検査する",
    "2: 反復・音の種類・3音の並びの偏りの理由が入ることを確認する",
    "3: 最長の連続数と千分率が 10 と 1000 になることを確認する"
  ],
  "引数": {},
  "戻り値": [""]
}
*/
void test_degeneracy_constant_run() {
    std::vector<MusicNote> notes;
    for (int ply = 1; ply <= 10; ++ply)
        notes.push_back(make_note(ply, 60));
    const DegeneracyReport report = detect_degeneracy(notes, DegeneracyConfig{});
    check(report.flagged, "同音の10音は退化とする");
    check(report.longest_same_pitch_run == 10, "最長の連続は 10");
    check(report.distinct_pitches == 1, "音の種類は 1");
    check(report.top_trigram_share_permille == 1000, "3音の並びは全て同じ");
    check(report.reasons.size() == 3, "3つの理由が入る");
}

/*
{
  "責務": {
    "test_degeneracy_varied_cycle": "変化のある循環は退化として検出しないことを確認する"
  },
  "処理": [
    "1: 5音の循環を2周（10音）検査する",
    "2: 退化なしになることを確認する",
    "3: 3音の並びの占有が 200 千分率になることを確認する"
  ],
  "引数": {},
  "戻り値": [""]
}
*/
void test_degeneracy_varied_cycle() {
    const std::vector<int> cycle = {60, 62, 64, 67, 69};
    std::vector<MusicNote> notes;
    for (int ply = 1; ply <= 10; ++ply)
        notes.push_back(make_note(ply, cycle[static_cast<std::size_t>((ply - 1) % 5)]));
    const DegeneracyReport report = detect_degeneracy(notes, DegeneracyConfig{});
    check(!report.flagged, "変化のある循環は退化としない");
    check(report.reasons.empty(), "理由は空");
    check(report.longest_same_pitch_run == 1, "同音の連続は 1");
    check(report.top_trigram_share_permille == 250, "10音の8窓のうち最多の並びは2回（2/8 = 250）");
}

/*
{
  "責務": {
    "test_degeneracy_empty_and_config": "空の音列と設定の検査を確認する"
  },
  "処理": [
    "1: 空の音列は退化なし・集計 0 とすることを確認する",
    "2: 不正な設定の検査が拒否理由を返すことを確認する",
    "3: 不正な設定で detect_degeneracy が例外を投げることを確認する"
  ],
  "引数": {},
  "戻り値": [""]
}
*/
void test_degeneracy_empty_and_config() {
    const DegeneracyReport empty = detect_degeneracy(std::span<const MusicNote>{}, DegeneracyConfig{});
    check(!empty.flagged && empty.note_count == 0 && empty.longest_same_pitch_run == 0, "空の音列は退化なしで集計は 0");

    DegeneracyConfig bad_run;
    bad_run.max_same_pitch_run = 1;
    check(validate_degeneracy_config(bad_run).has_value(), "反復の上限 1 は拒否");
    DegeneracyConfig bad_share;
    bad_share.max_trigram_share_permille = 0;
    check(validate_degeneracy_config(bad_share).has_value(), "割合 0 は拒否");
    check(!validate_degeneracy_config(DegeneracyConfig{}).has_value(), "既定値は妥当");

    bool thrown = false;
    try {
        const std::vector<MusicNote> notes = {make_note(1, 60)};
        (void)detect_degeneracy(notes, bad_run);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    check(thrown, "不正な設定は std::invalid_argument を投げる");
}

} // namespace

/*
{
  "責務": {
    "main": "選択と退化検出のテストを順に実行し、失敗数を返す"
  },
  "処理": [
    "1: テストの名前と関数の組を順に実行する",
    "2: 失敗したテストの名前と理由を標準エラーへ出す",
    "3: 失敗数が 0 なら 0 を返す"
  ],
  "引数": {},
  "戻り値": ["0: 全て成功。1 以上: 失敗したテストの数"]
}
*/
int main() {
    const std::vector<std::pair<const char*, void (*)()>> tests = {
        {"selector_empty_and_terminal", test_selector_empty_and_terminal},
        {"selector_rejects_bad_candidate", test_selector_rejects_bad_candidate},
        {"selector_matches_manual_argmax", test_selector_matches_manual_argmax},
        {"selector_tie_takes_first", test_selector_tie_takes_first},
        {"degeneracy_constant_run", test_degeneracy_constant_run},
        {"degeneracy_varied_cycle", test_degeneracy_varied_cycle},
        {"degeneracy_empty_and_config", test_degeneracy_empty_and_config},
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
        std::cout << "music_selector_test: all tests passed\n";
    return failed == 0 ? 0 : 1;
}
