#include "kadoka/datagen/game_record.hpp"
#include "kadoka/datagen/league_config.hpp"

#include <cmath>
#include <cstddef>
#include <optional>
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
  "責務": "expect_throws_invalid: 例外 std::invalid_argument が送出されることを確かめる",
  "引数": "action: 実行する処理 / message: 失敗理由",
  "処理": "処理を実行し、invalid_argument が出なければ失敗にする",
  "戻り値": "なし"
} */
template <typename Action> void expect_throws_invalid(Action action, const char* message) {
    try {
        static_cast<void>(action());
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": "valid_record: 全項目が正しい通常の生成局の見本を作る（テスト用）",
  "引数": "なし",
  "戻り値": "validate_game_record が通る記録",
  "処理": "初期局面・生成リーグ・正常終局の記録を1手付きで組み立てる",
  "補足": "各試験は見本の1項目だけを壊して拒否を確かめる（#500）"
} */
kadoka::datagen::GameRecord valid_record() {
    using namespace kadoka::datagen;
    GameRecord record;
    record.game_id = "game-00000001";
    record.job_key = "v1|dg_material_r0|dg_attack_r2|initial|42";
    record.root_seed = 42;
    record.black_id = "dg_material_r0";
    record.white_id = "dg_attack_r2";
    record.participant_config_hash = "cfg-a|cfg-b";
    record.start_kind = StartKind::initial_position;
    record.source = SourceKind::generation_league;
    record.termination = Termination::normal_end;
    record.result = GameResult::black_win;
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
  "責務": "candidate: 安全状態と選択用scoreを指定した候補の見本を作る（テスト用）",
  "引数": "move: 手 / risk: 安全状態 / selector: 選択用score / worst: 最悪応手score（未確認は std::nullopt）",
  "戻り値": "CandidateRecord",
  "処理": "指定値を入れ、静的scoreは selector と同じ値にする"
} */
kadoka::datagen::CandidateRecord candidate(const std::string& move, kadoka::datagen::RiskStatus risk, double selector,
                                           std::optional<double> worst) {
    kadoka::datagen::CandidateRecord record;
    record.move = move;
    record.static_score = selector;
    record.selector_score = selector;
    record.risk = risk;
    record.worst_observed_reply = worst;
    return record;
}

} // namespace

int main() {
    using namespace kadoka::datagen;

    // 1. 正しい記録は通り、各項目の違反は拒否される（#500）
    expect_throws_invalid([] { validate_game_record(GameRecord{}); }, "empty record must be rejected");
    validate_game_record(valid_record());

    {
        auto record = valid_record();
        record.job_key.clear();
        expect_throws_invalid([&] { validate_game_record(record); }, "empty job_key must be rejected");
    }
    {
        auto record = valid_record();
        record.participant_config_hash.clear();
        expect_throws_invalid([&] { validate_game_record(record); }, "empty config hash must be rejected");
    }

    // 2. 開始由来と親IDの対応: 初期局面は親を持たず、分岐は親を必須にする（#500）
    {
        auto record = valid_record();
        record.parent_game_id = "game-00000000";
        expect_throws_invalid([&] { validate_game_record(record); }, "initial position with parent must be rejected");
    }
    for (const auto kind : {StartKind::opening_prefix, StartKind::archive_branch}) {
        auto record = valid_record();
        record.start_kind = kind;
        expect_throws_invalid([&] { validate_game_record(record); }, "branch without parent must be rejected");
        record.parent_game_id = record.game_id;
        expect_throws_invalid([&] { validate_game_record(record); }, "self parent must be rejected");
        record.parent_game_id = "game-00000000";
        validate_game_record(record);
    }

    // 3. 外部棋譜は利用範囲が必須、他の出所には付けない（#428 の確認まで）
    {
        auto record = valid_record();
        record.source = SourceKind::external_kifu;
        expect_throws_invalid([&] { validate_game_record(record); },
                              "external kifu without usage_scope must be rejected");
        record.usage_scope = "pilot-only";
        validate_game_record(record);
        record.source = SourceKind::self_play;
        expect_throws_invalid([&] { validate_game_record(record); },
                              "usage_scope on non-external source must be rejected");
    }

    // 4. 停止理由と結果の整合: 打切りを引分や敗北にしない（#500）
    {
        auto record = valid_record();
        record.result = GameResult::unobserved;
        expect_throws_invalid([&] { validate_game_record(record); }, "normal end must have an observed result");
    }
    {
        auto record = valid_record();
        record.termination = Termination::budget_cutoff;
        expect_throws_invalid([&] { validate_game_record(record); }, "cutoff with observed result must be rejected");
        record.result = GameResult::unobserved;
        validate_game_record(record);
        record.termination = Termination::abnormal;
        validate_game_record(record);
        record.result = GameResult::draw;
        expect_throws_invalid([&] { validate_game_record(record); }, "abnormal stop must not become a draw");
    }
    {
        auto record = valid_record();
        record.moves.clear();
        expect_throws_invalid([&] { validate_game_record(record); }, "normal end without moves must be rejected");
    }

    // 5. 手ごとの件数・確率・品質判定の対（#500）
    {
        auto record = valid_record();
        record.moves[0].checked_candidate_count = 31;
        expect_throws_invalid([&] { validate_game_record(record); }, "checked count above candidate count");
    }
    {
        auto record = valid_record();
        record.moves[0].selection_probability = std::nan("");
        expect_throws_invalid([&] { validate_game_record(record); }, "NaN probability must be rejected");
    }
    {
        auto record = valid_record();
        record.moves[0].quality_judge = "tactical-check";
        expect_throws_invalid([&] { validate_game_record(record); }, "judge without confidence must be rejected");
        record.moves[0].quality_confidence = 0.5;
        validate_game_record(record);
        record.moves[0].quality_judge.clear();
        expect_throws_invalid([&] { validate_game_record(record); }, "confidence without judge must be rejected");
        record.moves[0].quality_confidence.reset();
        validate_game_record(record);
        record.moves[0].quality_judge = "x";
        record.moves[0].quality_confidence = 1.5;
        expect_throws_invalid([&] { validate_game_record(record); }, "confidence above 1 must be rejected");
    }

    // 6. 安全状態の優先順: 証明勝ち > 安全確認 > 未検査 > 危険 > 証明負け（#500）
    {
        const std::vector<CandidateRecord> candidates{
            candidate("a", RiskStatus::proven_loss, 9.0, std::nullopt),
            candidate("b", RiskStatus::unchecked, 8.0, std::nullopt),
            candidate("c", RiskStatus::safe_checked, 1.0, -1.0),
            candidate("d", RiskStatus::safe_checked, 2.0, 0.0),
        };
        const auto eligible = eligible_candidate_indices(candidates);
        expect(eligible == std::vector<std::size_t>({2, 3}), "safe_checked must be preferred over unchecked and loss");
        // 未検査の高 score は安全確認済みの候補より優先されない
        const std::vector<CandidateRecord> with_win{
            candidate("w", RiskStatus::proven_win, 0.0, std::nullopt),
            candidate("s", RiskStatus::safe_checked, 5.0, 0.0),
        };
        expect(eligible_candidate_indices(with_win) == std::vector<std::size_t>({0}), "proven win must be preferred");
    }
    {
        // 未検査だけの局面では未検査を候補に残すが、危険候補より先に使う（安全と断定しない）
        const std::vector<CandidateRecord> candidates{
            candidate("u1", RiskStatus::unchecked, 1.0, std::nullopt),
            candidate("u2", RiskStatus::unchecked, 2.0, std::nullopt),
            candidate("d", RiskStatus::dangerous, 9.0, 5.0),
        };
        expect(eligible_candidate_indices(candidates) == std::vector<std::size_t>({0, 1}),
               "unchecked candidates must be used before dangerous ones");
    }
    {
        // 全候補が危険: 最悪応手が最も良いもの（least-bad）だけを残し、未確認は最小扱い
        const std::vector<CandidateRecord> candidates{
            candidate("d1", RiskStatus::dangerous, 3.0, -4.0),
            candidate("d2", RiskStatus::dangerous, 1.0, -1.0),
            candidate("d3", RiskStatus::dangerous, 2.0, -1.0),
            candidate("d4", RiskStatus::dangerous, 0.0, std::nullopt),
        };
        expect(eligible_candidate_indices(candidates) == std::vector<std::size_t>({1, 2}),
               "least-bad dangerous candidates must be kept");
    }
    {
        // 証明負けは他に候補があれば除外し、全てが証明負けなら合法手を返す
        const std::vector<CandidateRecord> mixed{
            candidate("l", RiskStatus::proven_loss, 9.0, std::nullopt),
            candidate("d", RiskStatus::dangerous, 1.0, -2.0),
        };
        expect(eligible_candidate_indices(mixed) == std::vector<std::size_t>({1}), "proven loss must be excluded");
        const std::vector<CandidateRecord> all_loss{
            candidate("l1", RiskStatus::proven_loss, 1.0, std::nullopt),
            candidate("l2", RiskStatus::proven_loss, 2.0, std::nullopt),
        };
        expect(eligible_candidate_indices(all_loss).size() == 2, "all proven loss must keep legal moves");
    }
    expect_throws_invalid([] { return eligible_candidate_indices({}); }, "empty candidates must be rejected");
    expect_throws_invalid(
        [] {
            return eligible_candidate_indices({candidate("n", RiskStatus::safe_checked, std::nan(""), std::nullopt)});
        },
        "NaN selector_score must be rejected");

    // 7. 選択確率: 最終集合の上で総和1、R0 は1点、R3 は帯内で一様（#500）
    {
        const auto r0 = selection_probabilities({1.0, 3.0, 3.0}, SelectorParams{SelectorLevel::r0, 0.0, 1.0}, false);
        expect(r0.size() == 3 && r0[1] == 1.0 && r0[2] == 0.0, "R0 must put all mass on the first argmax");
        const auto r3 = selection_probabilities({0.0, 4.0, 5.0}, SelectorParams{SelectorLevel::r3, 1.5, 1.0}, true);
        expect(std::abs(r3[1] - 0.5) < 1e-12 && std::abs(r3[2] - 0.5) < 1e-12 && r3[0] == 0.0,
               "R3 must be uniform inside the band only");
        const auto r1 = selection_probabilities({0.0, 0.2, 9.0}, SelectorParams{SelectorLevel::r1, 0.5, 0.2}, true);
        double total = 0.0;
        for (const double probability : r1)
            total += probability;
        expect(std::abs(total - 1.0) < 1e-12, "probabilities must sum to 1");
        expect(r1[2] > 0.0 && r1[0] == 0.0, "candidates outside the band must have zero probability");
        expect_throws_invalid(
            [] { return selection_probabilities({1.0}, SelectorParams{SelectorLevel::r1, 0.5, 0.2}, false); },
            "uncalibrated R1 must be rejected");
    }

    return 0;
}
