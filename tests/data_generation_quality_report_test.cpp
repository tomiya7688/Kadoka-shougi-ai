#include "kadoka/datagen/game_record.hpp"
#include "kadoka/datagen/league_quality_report.hpp"

#include <cmath>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

/* {
  "責務": "expect: 失敗した契約検証を位置と共にテスト失敗へ変換する",
  "引数": "condition: 成立を期待する条件 / message: 失敗理由",
  "処理": "条件が偽なら例外を送出する",
  "戻り値": "なし"
} */
void expect(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "near: 2つの実数が許容誤差内で一致するかを確かめる（テスト用）",
  "引数": "a: 値 / b: 期待値 / tolerance: 許容誤差",
  "戻り値": "一致すれば true",
  "処理": "差の絶対値を許容誤差と比べる"
} */
bool near(double a, double b, double tolerance = 1e-9) {
    return std::fabs(a - b) <= tolerance;
}

/* {
  "責務": "make_game: 正常終局・結果ありの生成局の見本を、job_key と停止理由を指定して作る（テスト用）",
  "引数": "job_key: 生成ジョブのキー / termination: 停止理由 / result: 結果",
  "戻り値": "validate_game_record が通る記録（結果は停止理由と整合させる）",
  "処理": "初期局面・生成リーグの記録を1手付きで組み立てる。打切り・異常は結果を未観測にする"
} */
kadoka::datagen::GameRecord make_game(const std::string& job_key, kadoka::datagen::Termination termination,
                                      kadoka::datagen::GameResult result) {
    using namespace kadoka::datagen;
    GameRecord record;
    record.game_id = "game-" + job_key;
    record.job_key = job_key;
    record.root_seed = 7;
    record.black_id = "dg_material_r0";
    record.white_id = "dg_attack_r2";
    record.participant_config_hash = "cfg-a|cfg-b";
    record.start_kind = StartKind::initial_position;
    record.source = SourceKind::generation_league;
    record.termination = termination;
    record.result = result;
    MoveRecord move;
    move.chosen_move = "7g7f";
    move.candidate_count = 30;
    move.checked_candidate_count = 8;
    move.chosen_risk = RiskStatus::safe_checked;
    move.selection_probability = 0.25;
    record.moves.push_back(move);
    return record;
}

/* {
  "責務": "expect_rejected: 不正な生成局の記録が summarize_league_quality で拒否されることを確かめる（テスト用）",
  "引数": "record: 不正な記録 / message: 拒否されなかった時の失敗理由",
  "戻り値": "なし。拒否されなければ例外で失敗させる",
  "処理": "1件だけの入力で集計を呼び、std::invalid_argument が送出されることを確かめる"
} */
void expect_rejected(const kadoka::datagen::GameRecord& record, const char* message) {
    bool rejected = false;
    try {
        static_cast<void>(kadoka::datagen::summarize_league_quality({record}));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, message);
}

} // namespace

/* {
  "責務": "main: 生成局の品質レポートと cell エントロピーの試験を実行する（Issue #500）",
  "引数": "なし",
  "戻り値": "0（全試験が成功）。失敗時は例外で終了する",
  "処理": "空入力、停止理由・結果の分類、重複、安全状態の数え、開始由来、不正記録の拒否（欠損・開始由来と親ID・外部棋譜の利用範囲・停止理由と結果・手の形式と対の規則）、境界値の受理、部分集計の禁止、エントロピーの既知値を順に確かめる"
} */
int main() {
    using kadoka::datagen::GameRecord;
    using kadoka::datagen::GameResult;
    using kadoka::datagen::LeagueQualityReport;
    using kadoka::datagen::MoveRecord;
    using kadoka::datagen::RiskStatus;
    using kadoka::datagen::StartKind;
    using kadoka::datagen::Termination;

    // 1. 空入力: 件数と率が0
    const LeagueQualityReport empty = kadoka::datagen::summarize_league_quality({});
    expect(empty.game_count == 0 && empty.move_count == 0, "empty input must give zero counts");
    expect(near(empty.normal_end_rate, 0.0) && near(empty.duplicate_rate, 0.0) && near(empty.unsafe_move_rate, 0.0),
           "empty input must give zero rates without dividing by zero");

    // 2. 停止理由・結果の分類: 打切りと異常は引分に数えず未観測のまま
    std::vector<GameRecord> games;
    games.push_back(make_game("job-1", Termination::normal_end, GameResult::black_win));
    games.push_back(make_game("job-2", Termination::normal_end, GameResult::draw));
    games.push_back(make_game("job-3", Termination::budget_cutoff, GameResult::unobserved));
    games.push_back(make_game("job-4", Termination::abnormal, GameResult::unobserved));
    const LeagueQualityReport classified = kadoka::datagen::summarize_league_quality(games);
    expect(classified.game_count == 4, "game count must match the input");
    expect(classified.normal_end_count == 2, "normal ends must be counted");
    expect(classified.budget_cutoff_count == 1 && classified.abnormal_count == 1,
           "cutoff and abnormal stops must be counted separately");
    expect(classified.draw_count == 1, "only normal-end draws must count as draws");
    expect(classified.unobserved_count == 2, "cutoff and abnormal games must stay unobserved");
    expect(near(classified.normal_end_rate, 0.5), "normal end rate must be 2/4");

    // 3. 重複: job_key が既出の局を重複として数える
    games.push_back(make_game("job-1", Termination::normal_end, GameResult::white_win));
    const LeagueQualityReport duplicated = kadoka::datagen::summarize_league_quality(games);
    expect(duplicated.duplicate_job_count == 1, "a repeated job_key must be counted as one duplicate");
    expect(near(duplicated.duplicate_rate, 1.0 / 5.0), "duplicate rate must be 1/5");

    // 4. 安全状態の数え: dangerous と proven_loss は危険手、unchecked は未検査手
    GameRecord risky = make_game("job-5", Termination::normal_end, GameResult::black_win);
    MoveRecord dangerous;
    dangerous.chosen_move = "2b2a";
    dangerous.candidate_count = 10;
    dangerous.chosen_risk = RiskStatus::dangerous;
    dangerous.selection_probability = 0.5;
    MoveRecord lost;
    lost.chosen_move = "3c3d";
    lost.candidate_count = 10;
    lost.chosen_risk = RiskStatus::proven_loss;
    lost.selection_probability = 0.5;
    MoveRecord unknown;
    unknown.chosen_move = "5e5d";
    unknown.candidate_count = 10;
    unknown.chosen_risk = RiskStatus::unchecked;
    unknown.selection_probability = 1.0;
    risky.moves = {dangerous, lost, unknown};
    const LeagueQualityReport risk_report = kadoka::datagen::summarize_league_quality({risky});
    expect(risk_report.move_count == 3, "move count must include every move of every game");
    expect(risk_report.unsafe_move_count == 2, "dangerous and proven_loss moves must be unsafe");
    expect(risk_report.unchecked_move_count == 1, "unchecked moves must be counted separately");
    expect(near(risk_report.unsafe_move_rate, 2.0 / 3.0), "unsafe move rate must be 2/3");

    // 5. 開始由来の数え: 初期・prefix・archive 分岐を別々に数える
    GameRecord opening = make_game("job-6", Termination::normal_end, GameResult::draw);
    opening.start_kind = StartKind::opening_prefix;
    opening.source = kadoka::datagen::SourceKind::external_kifu;
    opening.usage_scope = "学習のみ（検証は除外）";
    opening.parent_game_id = "external-kifu-0001";
    GameRecord branch = make_game("job-7", Termination::normal_end, GameResult::black_win);
    branch.start_kind = StartKind::archive_branch;
    branch.parent_game_id = "game-job-1";
    const LeagueQualityReport starts = kadoka::datagen::summarize_league_quality({opening, branch});
    expect(starts.initial_start_count == 0 && starts.opening_start_count == 1 && starts.archive_start_count == 1,
           "start kinds must be counted separately");

    // 6. 不正記録は集計せず拒否する（結果と停止理由の不整合）
    GameRecord inconsistent = make_game("job-8", Termination::budget_cutoff, GameResult::draw);
    bool rejected = false;
    try {
        static_cast<void>(kadoka::datagen::summarize_league_quality({inconsistent}));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "a cutoff game with a result must be rejected before counting");

    // 7. cell エントロピー: 空と単一cellは0、一様な2cellは1bit、偏りは一様より小さい
    expect(near(kadoka::datagen::cell_entropy_bits({}), 0.0), "empty cells must give zero entropy");
    expect(near(kadoka::datagen::cell_entropy_bits({"a", "a", "a"}), 0.0), "a single cell must give zero entropy");
    expect(near(kadoka::datagen::cell_entropy_bits({"a", "b", "a", "b"}), 1.0),
           "two equally frequent cells must give 1 bit");
    expect(near(kadoka::datagen::cell_entropy_bits({"a", "b", "c", "d"}), 2.0),
           "four equally frequent cells must give 2 bits");
    expect(kadoka::datagen::cell_entropy_bits({"a", "a", "a", "b"}) < 1.0,
           "a skewed distribution must have lower entropy than the uniform one");

    // 8. 欠損: 必須の識別子・設定hashが空の記録は拒否する（集計しない）
    const auto base = [] { return make_game("job-base", Termination::normal_end, GameResult::black_win); };
    GameRecord fixture = base();
    fixture.game_id.clear();
    expect_rejected(fixture, "an empty game_id must be rejected");
    fixture = base();
    fixture.job_key.clear();
    expect_rejected(fixture, "an empty job_key must be rejected");
    fixture = base();
    fixture.black_id.clear();
    expect_rejected(fixture, "an empty black_id must be rejected");
    fixture = base();
    fixture.white_id.clear();
    expect_rejected(fixture, "an empty white_id must be rejected");
    fixture = base();
    fixture.participant_config_hash.clear();
    expect_rejected(fixture, "an empty participant_config_hash must be rejected");

    // 9. 開始由来と親ID: 初期局面は親を持たず、分岐は親を必ず持つ
    fixture = base();
    fixture.parent_game_id = "game-parent";
    expect_rejected(fixture, "an initial position with a parent must be rejected");
    fixture = base();
    fixture.start_kind = StartKind::opening_prefix;
    expect_rejected(fixture, "an opening prefix without a parent must be rejected");
    fixture = base();
    fixture.start_kind = StartKind::archive_branch;
    expect_rejected(fixture, "an archive branch without a parent must be rejected");
    fixture = base();
    fixture.start_kind = StartKind::archive_branch;
    fixture.parent_game_id = fixture.game_id;
    expect_rejected(fixture, "a parent equal to the game itself must be rejected");

    // 10. 外部棋譜の利用範囲: 外部棋譜は必須、それ以外の出所には付けない
    fixture = base();
    fixture.source = kadoka::datagen::SourceKind::external_kifu;
    expect_rejected(fixture, "an external kifu without usage_scope must be rejected");
    fixture = base();
    fixture.usage_scope = "学習のみ";
    expect_rejected(fixture, "usage_scope on a generation league game must be rejected");

    // 11. 停止理由と結果: 正常終局は結果が必要で手が1手以上、異常は結果を持てない
    fixture = base();
    fixture.result = GameResult::unobserved;
    expect_rejected(fixture, "a normal end without an observed result must be rejected");
    fixture = base();
    fixture.moves.clear();
    expect_rejected(fixture, "a normal end without moves must be rejected");
    fixture = make_game("job-abnormal", Termination::abnormal, GameResult::unobserved);
    fixture.result = GameResult::white_win;
    expect_rejected(fixture, "an abnormal stop with a result must be rejected");
    // 境界: 予算打切りは手が無くても未観測として受け付け、未観測に数える
    GameRecord cutoff_without_moves = make_game("job-cutoff", Termination::budget_cutoff, GameResult::unobserved);
    cutoff_without_moves.moves.clear();
    const LeagueQualityReport cutoff_report = kadoka::datagen::summarize_league_quality({cutoff_without_moves});
    expect(cutoff_report.game_count == 1 && cutoff_report.budget_cutoff_count == 1 &&
               cutoff_report.unobserved_count == 1 && cutoff_report.move_count == 0,
           "a budget cutoff without moves must be accepted and counted as unobserved");

    // 12. 手の形式: 手・候補数・検査数・確率・判定元と信頼度の対を確かめる
    fixture = base();
    fixture.moves[0].chosen_move.clear();
    expect_rejected(fixture, "an empty chosen_move must be rejected");
    fixture = base();
    fixture.moves[0].candidate_count = 0;
    expect_rejected(fixture, "a zero candidate_count must be rejected");
    fixture = base();
    fixture.moves[0].checked_candidate_count = fixture.moves[0].candidate_count + 1;
    expect_rejected(fixture, "checked candidates above the candidate count must be rejected");
    fixture = base();
    fixture.moves[0].selection_probability = std::numeric_limits<double>::quiet_NaN();
    expect_rejected(fixture, "a NaN selection_probability must be rejected");
    fixture = base();
    fixture.moves[0].selection_probability = 1.5;
    expect_rejected(fixture, "a selection_probability above 1 must be rejected");
    fixture = base();
    fixture.moves[0].selection_probability = -0.1;
    expect_rejected(fixture, "a negative selection_probability must be rejected");
    fixture = base();
    fixture.moves[0].quality_judge = "judge-a";
    expect_rejected(fixture, "a quality judge without confidence must be rejected");
    fixture = base();
    fixture.moves[0].quality_confidence = 0.5;
    expect_rejected(fixture, "a confidence without a quality judge must be rejected");
    fixture = base();
    fixture.moves[0].quality_judge = "judge-a";
    fixture.moves[0].quality_confidence = 1.5;
    expect_rejected(fixture, "a quality confidence above 1 must be rejected");

    // 境界: 確率0と1、検査数＝候補数、信頼度0は受け付ける
    GameRecord boundary = base();
    boundary.moves[0].selection_probability = 0.0;
    boundary.moves[0].checked_candidate_count = boundary.moves[0].candidate_count;
    boundary.moves[0].quality_judge = "judge-a";
    boundary.moves[0].quality_confidence = 0.0;
    GameRecord boundary_one = base();
    boundary_one.moves[0].selection_probability = 1.0;
    const LeagueQualityReport boundary_report = kadoka::datagen::summarize_league_quality({boundary, boundary_one});
    expect(boundary_report.game_count == 2 && boundary_report.move_count == 2,
           "boundary probabilities and confidence 0 must be accepted and counted");

    // 13. 拒否は部分集計をしない: 1件でも不正なら入力全体を拒否する（fixture は直前の不正記録）
    bool batch_rejected = false;
    try {
        static_cast<void>(kadoka::datagen::summarize_league_quality({base(), fixture}));
    } catch (const std::invalid_argument&) {
        batch_rejected = true;
    }
    expect(batch_rejected, "one invalid record must reject the whole batch");

    // 14. 速度: 計測済みの局だけを分母・分子に入れる。未計測の局を0秒として混ぜない（#500）
    using namespace kadoka::datagen;
    GameRecord timed_short = make_game("job-timed-short", Termination::normal_end, GameResult::black_win);
    timed_short.cpu_seconds = 2.0;
    GameRecord timed_long = make_game("job-timed-long", Termination::normal_end, GameResult::draw);
    timed_long.moves.push_back(timed_long.moves[0]);
    timed_long.moves.push_back(timed_long.moves[0]);
    timed_long.cpu_seconds = 4.0;
    const GameRecord untimed = make_game("job-untimed", Termination::normal_end, GameResult::white_win);
    const LeagueQualityReport speed = kadoka::datagen::summarize_league_quality({timed_short, timed_long, untimed});
    expect(speed.cpu_measured_game_count == 2 && speed.cpu_measured_move_count == 4,
           "only measured games and their moves must be counted for speed");
    expect(near(speed.total_cpu_seconds, 6.0) && near(speed.cpu_seconds_per_move, 1.5),
           "cpu seconds per move must be total measured seconds over measured moves");
    const LeagueQualityReport no_timing = kadoka::datagen::summarize_league_quality({untimed});
    expect(no_timing.cpu_measured_game_count == 0 && near(no_timing.cpu_seconds_per_move, 0.0),
           "no measured game must give zero speed without division");

    bool negative_cpu_rejected = false;
    GameRecord negative_cpu = make_game("job-negative-cpu", Termination::normal_end, GameResult::black_win);
    negative_cpu.cpu_seconds = -0.1;
    try {
        static_cast<void>(kadoka::datagen::summarize_league_quality({negative_cpu}));
    } catch (const std::invalid_argument&) {
        negative_cpu_rejected = true;
    }
    expect(negative_cpu_rejected, "negative cpu seconds must be rejected");

    bool nan_cpu_rejected = false;
    GameRecord nan_cpu = make_game("job-nan-cpu", Termination::normal_end, GameResult::black_win);
    nan_cpu.cpu_seconds = std::numeric_limits<double>::quiet_NaN();
    try {
        static_cast<void>(kadoka::datagen::summarize_league_quality({nan_cpu}));
    } catch (const std::invalid_argument&) {
        nan_cpu_rejected = true;
    }
    expect(nan_cpu_rejected, "NaN cpu seconds must be rejected");

    return 0;
}
