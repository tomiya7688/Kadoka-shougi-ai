#include "kadoka/music/music_guard.hpp"
#include "kadoka/music/music_selector.hpp"

#include <algorithm>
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
/*
{
  "責務": {
    "line_total": "候補の着手と手順を複製へ追加して合計点を求める（期待値の計算）"
  },
  "処理": [
    "1: state の複製へ first と手順を順に追加する",
    "2: 合計点を返す"
  ],
  "引数": {
    "state": "現在の音列の状態",
    "first": "候補の着手",
    "continuation": "後に続く手順",
    "preset": "Sonifier の写像"
  },
  "戻り値": [
    "int: 手順を追加した後の合計点"
  ]
}
*/
int line_total(const MusicState& state, const MoveEvent& first, const std::vector<MoveEvent>& continuation,
               const SonifierPreset& preset) {
    MusicState trial = state;
    check(!trial.append_move(first, preset).has_value(), "期待値の計算では着手が妥当");
    for (const MoveEvent& event : continuation)
        check(!trial.append_move(event, preset).has_value(), "期待値の計算では手順が妥当");
    return trial.score().total;
}

/*
{
  "責務": {
    "test_line_empty_terminal_and_single_ply": "多手先の選択で、空・終局の扱いと、手順が無い場合の一手先との一致を確認する"
  },
  "処理": [
    "1: 空の候補は NoCandidates、終局は Terminal を返すことを確認する",
    "2: 手順が無い候補の点が select_music_move の点と一致することを確認する",
    "3: どの場合も状態の手数が変わらないことを確認する"
  ],
  "引数": {},
  "戻り値": [""]
}
*/
void test_line_empty_terminal_and_single_ply() {
    const SonifierPreset preset = first_sonifier_preset();
    MusicState state(EvaluatorConfig{});
    const std::vector<CandidateLines> none;
    check(select_music_line(state, none, preset, false, LineAggregate::Best).status == SelectionStatus::NoCandidates,
          "空の候補は NoCandidates");
    const std::vector<CandidateLines> one = {
        CandidateLines{make_move(1, Side::Black, PieceKind::Pawn, {7, 7}, {7, 6}), {}}};
    const auto terminal = select_music_line(state, one, preset, true, LineAggregate::Mean);
    check(terminal.status == SelectionStatus::Terminal, "終局は Terminal");
    check(terminal.totals.empty(), "終局では点を記録しない");

    const std::vector<MoveEvent> candidates = {
        make_move(1, Side::Black, PieceKind::Pawn, {7, 7}, {7, 6}),
        make_move(1, Side::Black, PieceKind::Silver, {4, 8}, {5, 7}),
    };
    std::vector<CandidateLines> lines;
    for (const MoveEvent& candidate : candidates)
        lines.push_back(CandidateLines{candidate, {}});
    const auto single = select_music_move(state, candidates, preset, false);
    const auto multi = select_music_line(state, lines, preset, false, LineAggregate::Best);
    check(multi.status == SelectionStatus::Selected, "手順が無くても候補は選べる");
    check(multi.totals == single.totals, "手順が無い時の点は一手先の点と一致する");
    check(multi.index == single.index, "手順が無い時の選択は一手先の選択と一致する");
    check(state.size() == 0, "多手先の選択も状態を変えない");
}

/*
{
  "責務": {
    "test_line_best_and_mean_match_manual": "Best は手順の最大、Mean は手順の整数平均と一致し、同点は先頭を選ぶことを確認する"
  },
  "処理": [
    "1: 2つの候補それぞれに手順の集合を与える",
    "2: 手順ごとの点を手で求め、Best と Mean の期待値を作る",
    "3: select_music_line の点と選択が期待値と一致することを確認する"
  ],
  "引数": {},
  "戻り値": [""]
}
*/
void test_line_best_and_mean_match_manual() {
    const SonifierPreset preset = first_sonifier_preset();
    MusicState state(EvaluatorConfig{});
    const MoveEvent first_a = make_move(1, Side::Black, PieceKind::Pawn, {7, 7}, {7, 6});
    const MoveEvent first_b = make_move(1, Side::Black, PieceKind::Silver, {4, 8}, {5, 7});
    const std::vector<MoveEvent> line_a1 = {make_move(2, Side::White, PieceKind::Pawn, {3, 3}, {3, 4})};
    const std::vector<MoveEvent> line_a2 = {
        make_move(2, Side::White, PieceKind::Gold, {4, 2}, {5, 3}),
        make_move(3, Side::Black, PieceKind::Rook, {2, 8}, {2, 4}),
    };
    const std::vector<MoveEvent> line_b1 = {make_move(2, Side::White, PieceKind::Pawn, {7, 3}, {7, 4})};

    const std::vector<CandidateLines> candidates = {
        CandidateLines{first_a, {line_a1, line_a2}},
        CandidateLines{first_b, {line_b1}},
    };
    const int a1 = line_total(state, first_a, line_a1, preset);
    const int a2 = line_total(state, first_a, line_a2, preset);
    const int b1 = line_total(state, first_b, line_b1, preset);

    const auto best = select_music_line(state, candidates, preset, false, LineAggregate::Best);
    check(best.status == SelectionStatus::Selected, "Best は選択される");
    check(best.totals.size() == 2, "候補ごとに点を記録する");
    check(best.totals[0] == std::max(a1, a2), "Best は手順の最大と一致する");
    check(best.totals[1] == b1, "手順が1つの Best は、その手順の点と一致する");

    const auto mean = select_music_line(state, candidates, preset, false, LineAggregate::Mean);
    check(mean.status == SelectionStatus::Selected, "Mean は選択される");
    check(mean.totals[0] == (a1 + a2) / 2, "Mean は手順の整数平均と一致する");
    check(mean.totals[1] == b1, "手順が1つの Mean は、その手順の点と一致する");
    const int expected_index = (mean.totals[1] > mean.totals[0]) ? 1 : 0;
    check(mean.index == static_cast<std::size_t>(expected_index), "Mean の選択は高い点の候補");

    // 同点は先頭を選ぶ
    const std::vector<CandidateLines> tie = {
        CandidateLines{first_a, {line_a1}},
        CandidateLines{first_a, {line_a1}},
    };
    const auto tied = select_music_line(state, tie, preset, false, LineAggregate::Best);
    check(tied.index == 0, "同点は先頭を選ぶ");
    check(state.size() == 0, "多手先の選択も状態を変えない");
}

/*
{
  "責務": {
    "test_line_rejects_bad_continuation": "手順の中に妥当でない着手があれば、選ばず拒否し、状態を変えないことを確認する"
  },
  "処理": [
    "1: ply が連番でない手順を与える",
    "2: Rejected と理由を確認する",
    "3: 点が記録されず、状態が変わらないことを確認する"
  ],
  "引数": {},
  "戻り値": [""]
}
*/
void test_line_rejects_bad_continuation() {
    const SonifierPreset preset = first_sonifier_preset();
    MusicState state(EvaluatorConfig{});
    const MoveEvent first = make_move(1, Side::Black, PieceKind::Pawn, {7, 7}, {7, 6});
    const std::vector<MoveEvent> skipped = {make_move(3, Side::White, PieceKind::Pawn, {3, 3}, {3, 4})};
    const std::vector<CandidateLines> candidates = {CandidateLines{first, {skipped}}};
    const auto result = select_music_line(state, candidates, preset, false, LineAggregate::Best);
    check(result.status == SelectionStatus::Rejected, "連番でない手順は Rejected");
    check(result.error.has_value(), "拒否理由を返す");
    check(result.totals.empty(), "拒否では点を記録しない");
    check(state.size() == 0, "拒否では状態を変えない");
}

int main() {
    const std::vector<std::pair<const char*, void (*)()>> tests = {
        {"selector_empty_and_terminal", test_selector_empty_and_terminal},
        {"selector_rejects_bad_candidate", test_selector_rejects_bad_candidate},
        {"selector_matches_manual_argmax", test_selector_matches_manual_argmax},
        {"selector_tie_takes_first", test_selector_tie_takes_first},
        {"degeneracy_constant_run", test_degeneracy_constant_run},
        {"degeneracy_varied_cycle", test_degeneracy_varied_cycle},
        {"degeneracy_empty_and_config", test_degeneracy_empty_and_config},
        {"line_empty_terminal_and_single_ply", test_line_empty_terminal_and_single_ply},
        {"line_best_and_mean_match_manual", test_line_best_and_mean_match_manual},
        {"line_rejects_bad_continuation", test_line_rejects_bad_continuation},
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
