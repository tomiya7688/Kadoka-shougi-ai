#include "kadoka/movegen.hpp"
#include "kadoka/relabel/relabeler.hpp"
#include "kadoka/runtime/ai_backend.hpp"
#include "kadoka/runtime/player_api.hpp"
#include "kadoka/teacher_consensus/teacher_consensus.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <map>
#include <memory>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace relabel = kadoka::relabel;
namespace shogi = kadoka::shogi;
namespace consensus = kadoka::teacher_consensus;

/*
{
  "責務": { "require": "比較条件が偽なら失敗理由を付けて例外を送出する" },
  "引数": {
    "condition": "期待する条件",
    "message": "失敗理由"
  },
  "戻り値": {},
  "エラー": { "runtime_error": "条件が偽のとき" }
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": { "PlannedOutput": "固定seedで決めた1評価者分の出力を保持する" },
  "フィールド": {
    "participant_id": "評価者ID",
    "move_usi": "提案する着手（違法手を含む）",
    "score_cp": "返す評価値",
    "throws": "backend失敗を起こすか"
  }
}
*/
struct PlannedOutput {
    std::string participant_id;
    std::string move_usi;
    std::int32_t score_cp = 0;
    bool throws = false;
};

/*
{
  "責務": { "ComparedRecord": "RelabelRecordから作った合意入力と候補手の対応を保持する" },
  "フィールド": {
    "moves": "候補添字順のUSI着手（昇順なので評価者の順に依存しない）",
    "input": "合意計算の入力"
  }
}
*/
struct ComparedRecord {
    std::vector<std::string> moves;
    consensus::ConsensusInput input;
};

/*
{
  "責務": { "to_consensus_input": "既存のRelabelRecordを比較用の合意入力へ変換する（Issue #563）" },
  "処理": [
    "1: 成功した評価の着手を集め、USIの昇順で候補手にする",
    "2: 成功した評価は自分の着手だけに score_cp を持ち、他の候補は欠損にする",
    "3: 失敗した評価は失敗教師にする"
  ],
  "引数": { "record": "既存の再評価結果（変更しない）" },
  "戻り値": { "compared": "候補手と合意入力。全評価が失敗なら候補手は空" },
  "副作用": { "なし": "入力を変更しない" },
  "エラー": {}
}
*/
ComparedRecord to_consensus_input(const relabel::RelabelRecord& record) {
    ComparedRecord compared;
    for (const relabel::RelabelEvaluation& evaluation : record.evaluations) {
        if (evaluation.status == relabel::RelabelEvaluationStatus::completed)
            compared.moves.push_back(shogi::runtime::move_to_usi(evaluation.search_result->best_move));
    }
    std::sort(compared.moves.begin(), compared.moves.end());
    compared.moves.erase(std::unique(compared.moves.begin(), compared.moves.end()), compared.moves.end());

    compared.input.candidate_count = compared.moves.size();
    for (const relabel::RelabelEvaluation& evaluation : record.evaluations) {
        consensus::TeacherColumn column;
        column.teacher_id = evaluation.participant.value;
        column.failed = evaluation.status == relabel::RelabelEvaluationStatus::failed;
        column.values.resize(compared.moves.size());
        if (!column.failed) {
            const std::string move = shogi::runtime::move_to_usi(evaluation.search_result->best_move);
            const auto found = std::lower_bound(compared.moves.begin(), compared.moves.end(), move);
            column.values[static_cast<std::size_t>(found - compared.moves.begin())] =
                static_cast<double>(evaluation.search_result->score_cp);
        }
        compared.input.teachers.push_back(std::move(column));
    }
    return compared;
}

/*
{
  "責務": { "run_relabel": "予定した出力を返すbackend群で、既存の再評価APIを実行する" },
  "引数": {
    "source": "元サンプル",
    "plan": "評価者ごとの予定出力"
  },
  "戻り値": { "record": "既存APIが返したRelabelRecord" },
  "副作用": { "なし": "backendは呼び出し内だけで使う" },
  "エラー": { "runtime_error": "backend内の失敗は既存APIが記録する" }
}
*/
relabel::RelabelRecord run_relabel(const relabel::RelabelSource& source, const std::vector<PlannedOutput>& plan) {
    std::vector<std::unique_ptr<shogi::runtime::FunctionAIBackend>> backends;
    std::vector<relabel::RelabelEvaluator> evaluators;
    for (const PlannedOutput& output : plan) {
        backends.push_back(std::make_unique<shogi::runtime::FunctionAIBackend>(
            shogi::runtime::AIBackendKind::Native, output.participant_id,
            [output](const shogi::Position&, const shogi::SearchLimits&) {
                if (output.throws)
                    throw std::runtime_error("planned backend failure");
                shogi::SearchResult result;
                result.best_move = shogi::runtime::move_from_usi(output.move_usi);
                result.score_cp = output.score_cp;
                return result;
            }));
        evaluators.push_back({{output.participant_id}, "model", "config", backends.back().get()});
    }
    return relabel::evaluate_relabel_sample(source, evaluators);
}

/*
{
  "責務": { "test_fixed_seed_comparison": "固定seed 563 で既存の再評価結果と合意計算を比較する（Issue #563）" },
  "処理": [
    "1: 評価者2-5人の出力（着手・cp・backend失敗・違法手）を200件作り、既存APIで評価する",
    "2: 合意候補と合意度が、成功した評価の着手の多数決（同数はUSIの小さい方）と一致することを確かめる",
    "3: 元サンプル・評価行が保持され、評価者順を逆にしても合意着手が同じことを確かめる",
    "4: cpを定数倍しても合意が変わらないことを確かめる",
    "5: 生cp最大の着手と合意着手が異なる件数を記録する"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "標準出力": "比較の集計を1行表示する" },
  "エラー": { "runtime_error": "比較が一致しないとき" }
}
*/
void test_fixed_seed_comparison() {
    const shogi::Position position = shogi::Position::startpos();
    const relabel::RelabelSource source{
        .dataset_id = "dataset",
        .dataset_revision = "revision",
        .sample_id = "sample",
        .position_sfen = position.to_sfen(),
        .observed_move_usi = "2g2f",
        .observed_score_cp = 24,
    };
    std::vector<std::string> legal;
    for (const shogi::Move& move : shogi::generate_legal_moves(position))
        legal.push_back(shogi::runtime::move_to_usi(move));
    require(legal.size() >= 4, "start position must have enough legal moves");

    std::mt19937 rng(563u);
    std::size_t records = 200;
    std::size_t with_consensus = 0;
    std::size_t failed_sum = 0;
    std::size_t raw_cp_differs = 0;
    for (std::size_t trial = 0; trial < records; ++trial) {
        std::vector<PlannedOutput> plan(2 + rng() % 4);
        for (std::size_t index = 0; index < plan.size(); ++index) {
            plan[index].participant_id = "teacher-" + std::to_string(index);
            const std::uint32_t kind = rng() % 10;
            plan[index].throws = kind == 0;
            plan[index].move_usi = kind == 1 ? std::string("5i5a") : legal[rng() % 4];
            plan[index].score_cp = static_cast<std::int32_t>(rng() % 601) - 300;
        }

        const relabel::RelabelRecord record = run_relabel(source, plan);
        require(record.evaluations.size() == plan.size(), "existing API must keep one row per evaluator");
        require(record.source.position_sfen == source.position_sfen &&
                    record.source.observed_move_usi == source.observed_move_usi &&
                    record.source.observed_score_cp == source.observed_score_cp,
                "existing labels must be preserved");

        std::map<std::string, std::size_t> votes;
        std::size_t completed = 0;
        std::string raw_cp_move;
        std::int32_t raw_cp_best = 0;
        for (std::size_t index = 0; index < plan.size(); ++index) {
            const bool expected_failure = plan[index].throws || plan[index].move_usi == "5i5a";
            require(expected_failure == (record.evaluations[index].status == relabel::RelabelEvaluationStatus::failed),
                    "failure status must follow the backend output");
            if (expected_failure)
                continue;
            const PlannedOutput& output = plan[index];
            ++votes[output.move_usi];
            if (completed == 0 || output.score_cp > raw_cp_best ||
                (output.score_cp == raw_cp_best && output.move_usi < raw_cp_move)) {
                raw_cp_best = output.score_cp;
                raw_cp_move = output.move_usi;
            }
            ++completed;
        }
        failed_sum += plan.size() - completed;

        const ComparedRecord compared = to_consensus_input(record);
        if (completed == 0) {
            require(compared.moves.empty(), "no completed evaluation means no candidate");
            continue;
        }
        std::string expected_move;
        std::size_t expected_votes = 0;
        for (const auto& [move, count] : votes) {
            if (count > expected_votes) {
                expected_move = move;
                expected_votes = count;
            }
        }

        const consensus::ConsensusReport report = consensus::build_teacher_consensus(compared.input);
        require(report.consensus_candidate && compared.moves[*report.consensus_candidate] == expected_move,
                "consensus must equal the majority move of the existing rows");
        require(report.evaluated_teachers == completed && report.failed_teachers == plan.size() - completed &&
                    report.agreeing_teachers == expected_votes,
                "teacher counts must follow the existing rows");

        std::vector<PlannedOutput> reversed(plan.rbegin(), plan.rend());
        const ComparedRecord swapped = to_consensus_input(run_relabel(source, reversed));
        const consensus::ConsensusReport swapped_report = consensus::build_teacher_consensus(swapped.input);
        require(swapped_report.consensus_candidate &&
                    swapped.moves[*swapped_report.consensus_candidate] == expected_move,
                "consensus must not depend on evaluator order");

        consensus::ConsensusInput scaled = compared.input;
        for (std::optional<double>& value : scaled.teachers.front().values) {
            if (value)
                *value *= 100.0;
        }
        require(consensus::build_teacher_consensus(scaled).consensus_candidate == report.consensus_candidate,
                "consensus must not depend on one teacher's score scale");

        ++with_consensus;
        if (raw_cp_move != expected_move)
            ++raw_cp_differs;
    }
    std::cout << "teacher_consensus relabel comparison seed 563: records=" << records
              << " with_consensus=" << with_consensus << " failed_evaluations=" << failed_sum
              << " raw_cp_max_differs=" << raw_cp_differs << '\n';
}

} // namespace

/*
{
  "責務": { "main": "既存の再評価との比較を実行し、失敗時は非0で終了する" },
  "引数": {},
  "戻り値": { "exit_code": "一致すれば0" },
  "エラー": { "runtime_error": "比較が一致しないとき（main内で捕捉して終了コードにする）" }
}
*/
int main() {
    try {
        test_fixed_seed_comparison();
    } catch (const std::exception& error) {
        std::cerr << "teacher_consensus_relabel_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "teacher_consensus_relabel_test passed\n";
    return 0;
}
