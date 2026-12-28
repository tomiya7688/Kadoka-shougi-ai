#include "kadoka/relabel/relabeler.hpp"
#include "kadoka/runtime/ai_backend.hpp"
#include "kadoka/runtime/player_api.hpp"
#include "kadoka/teacher_consensus/teacher_consensus.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <optional>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace relabel = kadoka::relabel;
namespace runtime = kadoka::shogi::runtime;
namespace consensus = kadoka::teacher_consensus;

constexpr std::size_t engine_count = 3;
constexpr std::array<const char*, engine_count> candidate_moves{"7g7f", "2g2f", "5g5f"};

/*
{
  "責務": { "EnginePlan": "1つの再評価エンジンが返す予定の着手・評価値・失敗を保持する" },
  "フィールド": {
    "move_usi": "返す合法手",
    "score_cp": "返す評価値（エンジン固有の尺度）",
    "fails": "評価中に例外を送出するか"
  }
}
*/
struct EnginePlan {
    std::string move_usi;
    std::int32_t score_cp = 0;
    bool fails = false;
};

/*
{
  "責務": { "Decision": "既存の再評価recordを合意計算へ写した結果を手の文字列で保持する" },
  "フィールド": {
    "consensus_move": "順位による合意の手（全エンジン失敗ならnullopt）",
    "raw_max_move": "尺度を無視して生の評価値が最大の行の手（比較用の基準。全エンジン失敗ならnullopt）",
    "evaluated": "失敗していないエンジン数",
    "failed": "失敗したエンジン数",
    "agreeing": "合意の手を1位にしたエンジン数"
  }
}
*/
struct Decision {
    std::optional<std::string> consensus_move;
    std::optional<std::string> raw_max_move;
    std::size_t evaluated = 0;
    std::size_t failed = 0;
    std::size_t agreeing = 0;
};

/*
{
  "責務": { "require": "回帰条件が偽なら失敗理由を付けて例外を送出する" },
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
  "責務": { "make_backend": "予定どおりの着手と評価値を返す、または失敗するbackendを作る" },
  "引数": { "plan": "エンジンの予定" },
  "戻り値": { "backend": "決定論的なbackend" },
  "エラー": {}
}
*/
runtime::FunctionAIBackend make_backend(EnginePlan plan) {
    return {runtime::AIBackendKind::Native, "fixture",
            [plan = std::move(plan)](const kadoka::shogi::Position&, const kadoka::shogi::SearchLimits&) {
                if (plan.fails)
                    throw std::runtime_error("fixture failure");
                kadoka::shogi::SearchResult result;
                result.best_move = runtime::move_from_usi(plan.move_usi);
                result.score_cp = plan.score_cp;
                return result;
            }};
}

/*
{
  "責務": { "relabel_with": "既存の再評価APIで予定どおりのエンジン群を評価する" },
  "処理": [
    "1: エンジンごとのbackendと評価個体を作る",
    "2: 必要なら評価順を逆にして evaluate_relabel_sample を呼ぶ"
  ],
  "引数": {
    "plans": "エンジンごとの予定",
    "reversed": "評価順を逆にするか"
  },
  "戻り値": { "record": "既存APIが返す再評価record" },
  "エラー": { "invalid_argument": "既存APIの入力契約に違反した場合" }
}
*/
relabel::RelabelRecord relabel_with(const std::array<EnginePlan, engine_count>& plans, const bool reversed) {
    std::vector<runtime::FunctionAIBackend> backends;
    backends.reserve(engine_count);
    for (const EnginePlan& plan : plans)
        backends.push_back(make_backend(plan));

    std::vector<relabel::RelabelEvaluator> evaluators;
    for (std::size_t offset = 0; offset < engine_count; ++offset) {
        const std::size_t index = reversed ? engine_count - 1 - offset : offset;
        evaluators.push_back({{"sha256:" + std::string(64, static_cast<char>('1' + index))},
                              "model",
                              "config",
                              &backends[index],
                              std::nullopt});
    }
    const relabel::RelabelSource source{.dataset_id = "dataset",
                                        .dataset_revision = "revision",
                                        .sample_id = "sample",
                                        .position_sfen = kadoka::shogi::Position::startpos().to_sfen(),
                                        .observed_move_usi = std::nullopt,
                                        .observed_score_cp = std::nullopt};
    return relabel::evaluate_relabel_sample(source, evaluators);
}

/*
{
  "責務": { "decide": "再評価recordを読み取り、順位による合意と生の評価値最大の手を求める" },
  "処理": [
    "1: 成功した行の最善手を重複なく辞書順に並べて候補にする",
    "2: 各行は自分の最善手だけに値を持つ教師列にし、失敗行は失敗教師にする",
    "3: 候補があれば合意を計算し、比較用に生の評価値が最大の行の手も求める"
  ],
  "引数": { "record": "既存APIの再評価record（変更しない）" },
  "戻り値": { "decision": "合意と比較用の手、教師数" },
  "副作用": { "なし": "recordを変更しない" },
  "エラー": {},
  "補足": [
    "再評価recordは1エンジンにつき1手なので、他の候補は欠損のままにする（0で埋めない）",
    "候補を辞書順にするので、同数の合意はエンジン順に依存しない"
  ]
}
*/
Decision decide(const relabel::RelabelRecord& record) {
    std::set<std::string> moves;
    for (const relabel::RelabelEvaluation& row : record.evaluations) {
        if (row.status == relabel::RelabelEvaluationStatus::completed)
            moves.insert(runtime::move_to_usi(row.search_result->best_move));
    }
    Decision decision;
    if (moves.empty()) {
        decision.failed = record.evaluations.size();
        return decision;
    }

    const std::vector<std::string> candidates(moves.begin(), moves.end());
    consensus::ConsensusInput input{candidates.size(), {}};
    std::optional<std::int32_t> raw_max;
    for (const relabel::RelabelEvaluation& row : record.evaluations) {
        consensus::TeacherColumn column;
        column.teacher_id = row.participant.value;
        column.failed = row.status != relabel::RelabelEvaluationStatus::completed;
        column.values.assign(candidates.size(), std::nullopt);
        if (!column.failed) {
            const std::string move = runtime::move_to_usi(row.search_result->best_move);
            for (std::size_t candidate = 0; candidate < candidates.size(); ++candidate) {
                if (candidates[candidate] == move)
                    column.values[candidate] = row.search_result->score_cp;
            }
            if (!raw_max || row.search_result->score_cp > *raw_max) {
                raw_max = row.search_result->score_cp;
                decision.raw_max_move = move;
            }
        }
        input.teachers.push_back(std::move(column));
    }

    const consensus::ConsensusReport report = consensus::build_teacher_consensus(input);
    decision.consensus_move = candidates.at(report.consensus_candidate.value());
    decision.evaluated = report.evaluated_teachers;
    decision.failed = report.failed_teachers;
    decision.agreeing = report.agreeing_teachers;
    return decision;
}

/*
{
  "責務": { "majority_move": "予定から、最多のエンジンが選んだ手（同数は辞書順で先）を素朴に求める" },
  "引数": { "plans": "エンジンごとの予定" },
  "戻り値": { "move": "最多の手。全エンジン失敗ならnullopt" },
  "エラー": {}
}
*/
std::optional<std::string> majority_move(const std::array<EnginePlan, engine_count>& plans) {
    std::optional<std::string> best;
    std::size_t best_count = 0;
    for (const EnginePlan& plan : plans) {
        if (plan.fails)
            continue;
        std::size_t count = 0;
        for (const EnginePlan& other : plans) {
            if (!other.fails && other.move_usi == plan.move_usi)
                ++count;
        }
        if (count > best_count || (count == best_count && plan.move_usi < *best)) {
            best = plan.move_usi;
            best_count = count;
        }
    }
    return best;
}

/*
{
  "責務": { "test_compare_with_existing_relabeling": "固定seed 563 の再評価を既存の独立行と順位合意で比較する（Issue #563）" },
  "処理": [
    "1: 3エンジンの手・評価値・失敗を固定seedで200件作る",
    "2: 既存APIの行が生の値と失敗をそのまま保持することを確かめる",
    "3: 合意が最善手の多数決と一致し、評価順の入替で変わらないことを確かめる",
    "4: 1エンジンの尺度を100倍にしても合意が変わらないことを確かめ、生の最大値の手が変わる件数を数える",
    "5: 集計を標準出力へ1行で記録する"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "標準出力": "比較の集計を1行表示する" },
  "エラー": { "runtime_error": "互換性または合意の条件が崩れたとき" }
}
*/
void test_compare_with_existing_relabeling() {
    std::mt19937 rng(563u);
    std::size_t disagreement = 0;
    std::size_t differs_from_raw_max = 0;
    std::size_t raw_max_changed_by_scale = 0;
    std::size_t no_candidate = 0;
    for (std::size_t trial = 0; trial < 200; ++trial) {
        std::array<EnginePlan, engine_count> plans;
        for (EnginePlan& plan : plans) {
            plan.move_usi = candidate_moves[rng() % candidate_moves.size()];
            plan.score_cp = static_cast<std::int32_t>(rng() % 201) - 100;
            plan.fails = rng() % 5 == 0;
        }

        const relabel::RelabelRecord record = relabel_with(plans, false);
        require(record.evaluations.size() == engine_count, "relabeling must keep one row per engine");
        std::set<std::string> distinct;
        for (std::size_t index = 0; index < engine_count; ++index) {
            const relabel::RelabelEvaluation& row = record.evaluations[index];
            require((row.status == relabel::RelabelEvaluationStatus::failed) == plans[index].fails,
                    "relabeling must record failures per engine");
            if (plans[index].fails)
                continue;
            require(row.search_result->score_cp == plans[index].score_cp, "relabeling must keep the raw score");
            distinct.insert(plans[index].move_usi);
        }

        const Decision decision = decide(record);
        require(decision.consensus_move == majority_move(plans), "consensus must match the best-move majority");
        require(decision.evaluated + decision.failed == engine_count, "every row must be evaluated or failed");

        const Decision swapped = decide(relabel_with(plans, true));
        require(swapped.consensus_move == decision.consensus_move && swapped.agreeing == decision.agreeing,
                "consensus must not depend on engine order");

        std::array<EnginePlan, engine_count> scaled = plans;
        scaled[1].score_cp *= 100;
        const Decision rescaled = decide(relabel_with(scaled, false));
        require(rescaled.consensus_move == decision.consensus_move && rescaled.agreeing == decision.agreeing,
                "consensus must not depend on an engine's score unit");

        no_candidate += decision.consensus_move ? 0 : 1;
        disagreement += distinct.size() > 1 ? 1 : 0;
        differs_from_raw_max += decision.consensus_move != decision.raw_max_move ? 1 : 0;
        raw_max_changed_by_scale += rescaled.raw_max_move != decision.raw_max_move ? 1 : 0;
    }
    std::cout << "teacher_consensus vs relabeling seed 563: cases=200 no_candidate=" << no_candidate
              << " disagreement=" << disagreement << " differs_from_raw_max=" << differs_from_raw_max
              << " raw_max_changed_by_scale=" << raw_max_changed_by_scale << '\n';
}

} // namespace

/*
{
  "責務": { "main": "既存relabelingとの比較を実行し、失敗時は非0で終了する" },
  "引数": {},
  "戻り値": { "exit_code": "通れば0" },
  "エラー": { "runtime_error": "比較の条件が崩れたとき（main内で捕捉して終了コードにする）" }
}
*/
int main() {
    try {
        test_compare_with_existing_relabeling();
    } catch (const std::exception& error) {
        std::cerr << "teacher_consensus_relabel_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "teacher_consensus_relabel_test passed\n";
    return 0;
}
