#include "kadoka/relabel/relabeler.hpp"
#include "kadoka/relabel/teacher_aggregation.hpp"
#include "kadoka/runtime/ai_backend.hpp"
#include "kadoka/runtime/player_api.hpp"
#include "kadoka/usi.hpp"

#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace relabel = kadoka::relabel;
using relabel::CandidateState;
using relabel::TeacherAggregation;
using relabel::TeacherCandidate;
using relabel::TeacherJudgement;
using relabel::TeacherScale;

// {
//   責務: [check: 条件がfalseならテストを失敗させる],
//   処理: [1: 失敗理由を例外で通知する],
//   引数: [condition: 検証条件] [message: 失敗理由],
//   戻り値: []
// }
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [expect_invalid: 教師入力の契約違反が拒否されることを確かめる],
//   処理: [1: 集約を呼ぶ] [2: invalid_argument が出ればtrueを返す],
//   引数: [teachers: 検査する教師判定一覧],
//   戻り値: [拒否された時true]
// }
bool is_rejected(const std::vector<TeacherJudgement>& teachers) {
    try {
        (void)relabel::aggregate_teacher_candidates(teachers);
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

// {
//   責務: [cp: 完了した cp 候補を作る],
//   処理: [1: 候補手と評価値を持つ TeacherCandidate を返す],
//   引数: [move: USI候補手] [score: 手番側から見た cp],
//   戻り値: [候補],
//   副作用: [なし],
//   エラー: [なし]
// }
TeacherCandidate cp(std::string move, const std::int32_t score) {
    return {std::move(move), CandidateState::completed, relabel::CentipawnValue{score}};
}

// {
//   責務: [teacher: 尺度付きの教師判定を作る],
//   処理: [1: 教師ID・尺度・候補一覧を詰める],
//   引数: [id: 教師ID] [scale: 尺度] [candidates: 候補一覧],
//   戻り値: [教師判定],
//   副作用: [なし],
//   エラー: [なし]
// }
TeacherJudgement teacher(std::string id, const TeacherScale scale, std::vector<TeacherCandidate> candidates) {
    TeacherJudgement judgement;
    judgement.teacher_id = std::move(id);
    judgement.scale = scale;
    judgement.candidates = std::move(candidates);
    return judgement;
}

// {
//   責務: [signature: 集約結果を比較用の文字列にする],
//   処理: [1: 候補の報告・尺度別集約・合意度を固定の書式で並べる],
//   引数: [aggregation: 集約結果],
//   戻り値: [比較用の文字列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string signature(const TeacherAggregation& aggregation) {
    std::ostringstream out;
    out << std::setprecision(12);
    for (const auto& c : aggregation.candidates) {
        out << c.teacher_id << '|' << c.move_usi << '|' << static_cast<int>(c.scale) << '|' << static_cast<int>(c.state)
            << '|' << (c.rank ? std::to_string(*c.rank) : "-") << '|' << (c.regret ? std::to_string(*c.regret) : "-")
            << '\n';
    }
    for (const auto& s : aggregation.scale_summaries) {
        out << static_cast<int>(s.scale) << '|' << s.move_usi << '|' << s.completed_teachers << '|'
            << s.missing_teachers << '|' << s.failed_teachers << '|'
            << (s.mean_regret ? std::to_string(*s.mean_regret) : "-") << '|'
            << (s.max_regret ? std::to_string(*s.max_regret) : "-") << '\n';
    }
    const auto& a = aggregation.agreement;
    out << a.total_pairs << '|' << a.comparable_pairs << '|' << a.agreeing_pairs << '|' << a.excluded_pairs << '|'
        << (a.rate ? std::to_string(*a.rate) : "-") << '\n';
    return out.str();
}

// {
//   責務: [find_report: 教師と候補手の報告を探す],
//   処理: [1: 候補報告を線形に探索する],
//   引数: [aggregation: 集約結果] [teacher_id: 教師ID] [move: 候補手],
//   戻り値: [見つかった報告]
//   エラー: [見つからない場合は std::runtime_error]
// }
const relabel::TeacherCandidateReport& find_report(const TeacherAggregation& aggregation, const std::string& teacher_id,
                                                   const std::string& move) {
    for (const auto& report : aggregation.candidates) {
        if (report.teacher_id == teacher_id && report.move_usi == move)
            return report;
    }
    throw std::runtime_error("expected candidate report is missing");
}

// {
//   責務: [find_summary: 尺度と候補手の集約を探す],
//   処理: [1: 尺度と候補手が一致する集約を探索する],
//   引数: [aggregation: 集約結果] [scale: 尺度] [move: 候補手],
//   戻り値: [見つかった集約]
//   エラー: [見つからない場合は std::runtime_error]
// }
const relabel::ScaleRegretSummary& find_summary(const TeacherAggregation& aggregation, const TeacherScale scale,
                                                const std::string& move) {
    for (const auto& summary : aggregation.scale_summaries) {
        if (summary.scale == scale && summary.move_usi == move)
            return summary;
    }
    throw std::runtime_error("expected scale summary is missing");
}

// {
//   責務: [make_backend: 指定着手と評価値を返すテストbackendを作る],
//   処理: [1: 1つの決定関数を持つFunctionAIBackendを構成する],
//   引数: [name: backend名] [move_usi: 合法な着手] [score: 返す評価値],
//   戻り値: [backend: 決定論的なテストbackend]
// }
kadoka::shogi::runtime::FunctionAIBackend make_backend(std::string name, std::string move_usi,
                                                       const std::int32_t score) {
    return {
        kadoka::shogi::runtime::AIBackendKind::Native, std::move(name),
        [move_usi = std::move(move_usi), score](const kadoka::shogi::Position&, const kadoka::shogi::SearchLimits&) {
            kadoka::shogi::SearchResult result;
            result.best_move = kadoka::shogi::runtime::move_from_usi(move_usi);
            result.score_cp = score;
            result.nodes = 100;
            result.depth = 4;
            return result;
        }};
}

// {
//   責務: [main: 教師内順位・尺度別regret・欠損と失敗・合意度・既存relabelingとの比較を検査する],
//   処理: [
//     1: cpの同点と順位を確かめる,
//     2: mateの順位キー（勝つ詰みは短い順、負ける詰みは長い順）を確かめる,
//     3: wdlの勝敗差による順位を確かめる,
//     4: 欠損と失敗を分けて数え、失敗は合意度の分母から外すことを確かめる,
//     5: 教師の入力順を入れ替えても結果が同じことを確かめる,
//     6: 不正な入力を拒否することを確かめる,
//     7: 既存のRelabelRecordから作ったcp判定が既存のdisagreementと一致することを確かめる
//   ],
//   引数: [],
//   戻り値: [0: 成功] [1: 検査失敗]
// }
int main() {
    try {
        // 1: cpの同点と競争順位（同点は同順位、次の順位は飛ばす）。
        {
            const std::vector<TeacherJudgement> teachers{
                teacher("t-a", TeacherScale::centipawn, {cp("7g7f", 40), cp("2g2f", 40), cp("5g5f", 10)}),
            };
            const auto result = relabel::aggregate_teacher_candidates(teachers);
            check(find_report(result, "t-a", "7g7f").rank == 1u && find_report(result, "t-a", "2g2f").rank == 1u,
                  "tied cp candidates should share rank 1");
            check(find_report(result, "t-a", "5g5f").rank == 3u, "competition ranking should skip after a tie");
            check(find_report(result, "t-a", "5g5f").regret == 30.0, "cp regret should be best minus candidate");
            check(find_report(result, "t-a", "7g7f").regret == 0.0, "best candidate should have zero regret");
        }

        // 2: mate。勝つ詰みは短い順、負ける詰みは長い順が良い。
        {
            const std::vector<TeacherJudgement> teachers{
                teacher("m-a", TeacherScale::mate,
                        {{"3c3d", CandidateState::completed, relabel::MateValue{3}},
                         {"5g5f", CandidateState::completed, relabel::MateValue{5}},
                         {"1a1b", CandidateState::completed, relabel::MateValue{-10}},
                         {"9i9h", CandidateState::completed, relabel::MateValue{-2}}}),
            };
            const auto result = relabel::aggregate_teacher_candidates(teachers);
            check(find_report(result, "m-a", "3c3d").rank == 1u, "shorter winning mate should rank first");
            check(find_report(result, "m-a", "5g5f").rank == 2u, "longer winning mate should rank second");
            check(find_report(result, "m-a", "1a1b").rank == 3u, "longer losing mate should rank above shorter one");
            check(find_report(result, "m-a", "9i9h").rank == 4u, "shorter losing mate should rank last");
            check(find_report(result, "m-a", "5g5f").regret.has_value(), "mate regret should be recorded");

            // 0手の詰みは契約違反。
            const std::vector<TeacherJudgement> zero{
                teacher("m-b", TeacherScale::mate, {{"3c3d", CandidateState::completed, relabel::MateValue{0}}})};
            check(is_rejected(zero), "zero mate plies must be rejected");
        }

        // 3: wdl。勝ち確率から負け確率を引いた順位。尺度ごとに混ぜない。
        {
            const std::vector<TeacherJudgement> teachers{
                teacher("w-a", TeacherScale::wdl,
                        {{"7g7f", CandidateState::completed, relabel::WdlValue{0.5, 0.3, 0.2}},
                         {"2g2f", CandidateState::completed, relabel::WdlValue{0.4, 0.2, 0.4}}}),
            };
            const auto result = relabel::aggregate_teacher_candidates(teachers);
            check(find_report(result, "w-a", "7g7f").rank == 1u, "higher wdl win-loss should rank first");
            check(find_report(result, "w-a", "2g2f").rank == 2u, "wdl lower win-loss should rank second");
            const std::vector<TeacherJudgement> bad_sum{teacher(
                "w-b", TeacherScale::wdl, {{"7g7f", CandidateState::completed, relabel::WdlValue{0.5, 0.5, 0.5}}})};
            check(is_rejected(bad_sum), "wdl probabilities must sum to one");
        }

        // 4: 欠損（候補に無い）と失敗（評価が落ちた）を分け、失敗は合意度の分母から外す。
        {
            const std::vector<TeacherJudgement> teachers{
                teacher("e-a", TeacherScale::centipawn, {cp("7g7f", 20), cp("2g2f", 5)}),
                teacher("e-b", TeacherScale::centipawn, {cp("7g7f", 15), cp("2g2f", 20)}),
                teacher("e-c", TeacherScale::centipawn, {{"2g2f", CandidateState::failed, std::nullopt}}),
                []() {
                    TeacherJudgement failed = teacher("e-d", TeacherScale::centipawn, {});
                    failed.teacher_failed = true;
                    return failed;
                }(),
            };
            const auto result = relabel::aggregate_teacher_candidates(teachers);
            const auto& seven = find_summary(result, TeacherScale::centipawn, "7g7f");
            check(seven.completed_teachers == 2 && seven.missing_teachers == 1 && seven.failed_teachers == 1,
                  "7g7f should count completed, missing, and failed teachers separately");
            check(seven.mean_regret.has_value() && *seven.mean_regret == 2.5 && seven.max_regret == 5.0,
                  "regret should aggregate only over completed teachers");
            const auto& two = find_summary(result, TeacherScale::centipawn, "2g2f");
            check(two.completed_teachers == 2 && two.failed_teachers == 2 && two.missing_teachers == 0,
                  "2g2f should count failed candidate and failed teacher separately from missing");
            check(result.agreement.total_pairs == 6, "four teachers should give six pairs");
            check(result.agreement.comparable_pairs == 1 && result.agreement.excluded_pairs == 5,
                  "only the pair of usable teachers should be compared");
            check(result.agreement.agreeing_pairs == 0 && result.agreement.rate.has_value() &&
                      *result.agreement.rate == 0.0,
                  "agreement should be computed over comparable pairs only");
        }

        // 5: 教師の入力順を入れ替えても結果が同じ。
        {
            std::vector<TeacherJudgement> forward{
                teacher("t-1", TeacherScale::centipawn, {cp("7g7f", 30), cp("2g2f", 30)}),
                teacher("t-2", TeacherScale::centipawn, {cp("2g2f", 12), cp("7g7f", 10)}),
                teacher("t-3", TeacherScale::mate, {{"7g7f", CandidateState::completed, relabel::MateValue{4}}}),
                teacher("t-4", TeacherScale::wdl, {{"5g5f", CandidateState::missing, std::nullopt}}),
            };
            std::vector<TeacherJudgement> reversed(forward.rbegin(), forward.rend());
            check(signature(relabel::aggregate_teacher_candidates(forward)) ==
                      signature(relabel::aggregate_teacher_candidates(reversed)),
                  "teacher order swap must not change the aggregation");
        }

        // 6: 不正入力の拒否（重複ID、完了なのに値なし、尺度の不一致、失敗教師の完了候補）。
        {
            check(
                is_rejected({teacher("dup", TeacherScale::centipawn, {}), teacher("dup", TeacherScale::centipawn, {})}),
                "duplicate teacher IDs must be rejected");
            check(is_rejected(
                      {teacher("t", TeacherScale::centipawn, {{"7g7f", CandidateState::completed, std::nullopt}})}),
                  "completed candidate without a value must be rejected");
            check(is_rejected({teacher("t", TeacherScale::centipawn,
                                       {{"7g7f", CandidateState::completed, relabel::WdlValue{0.4, 0.3, 0.3}}})}),
                  "value scale mismatch must be rejected");
            TeacherJudgement failed = teacher("t", TeacherScale::centipawn, {cp("7g7f", 1)});
            failed.teacher_failed = true;
            check(is_rejected({failed}), "failed teacher must not carry completed candidates");
        }

        // 7: 既存RelabelRecordとの比較。2つのAIが別の手を返した時、既存の disagreement と一致する。
        {
            const kadoka::shogi::Position initial = kadoka::shogi::Position::startpos();
            const relabel::RelabelSource source{
                .dataset_id = "dataset-563",
                .dataset_revision = "revision-1",
                .sample_id = "sample-563",
                .position_sfen = initial.to_sfen(),
            };
            auto first = make_backend("first", "7g7f", 35);
            auto second = make_backend("second", "5g5f", -12);
            kadoka::shogi::runtime::FunctionAIBackend failing(
                kadoka::shogi::runtime::AIBackendKind::Script, "failing",
                [](const kadoka::shogi::Position&, const kadoka::shogi::SearchLimits&) -> kadoka::shogi::SearchResult {
                    throw std::runtime_error("evaluation transport failed");
                });
            const std::vector<relabel::RelabelEvaluator> evaluators{
                {{"sha256:" + std::string(64, '1')}, "model-v1", "config-a", &first, std::nullopt},
                {{"sha256:" + std::string(64, '2')}, "model-v2", "config-b", &second, std::nullopt},
                {{"sha256:" + std::string(64, '3')}, "model-v3", "config-c", &failing, std::nullopt},
            };
            const auto record = relabel::evaluate_relabel_sample(source, evaluators);
            std::vector<TeacherJudgement> teachers;
            for (const auto& evaluation : record.evaluations)
                teachers.push_back(relabel::make_judgement_from_relabel(evaluation));
            const auto result = relabel::aggregate_teacher_candidates(teachers);

            // 既存の disagreement: 完了した2 AI の手が異なる。
            check(result.agreement.comparable_pairs == 1 && result.agreement.agreeing_pairs == 0,
                  "two completed AIs with different moves should disagree");
            check(result.agreement.excluded_pairs == 2, "the failed AI should be excluded from both pairs");
            check(result.agreement.rate.has_value() && *result.agreement.rate == 0.0,
                  "disagreement rate should be zero");
            const auto& summary = find_summary(result, TeacherScale::centipawn, "7g7f");
            check(summary.completed_teachers == 1 && summary.failed_teachers == 1 && summary.missing_teachers == 1,
                  "failed AI should appear as failed and the other AI's move as missing");
        }
    } catch (const std::exception& error) {
        std::cerr << "kadoka_teacher_aggregation_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_teacher_aggregation_test passed\n";
    return 0;
}
