#include "kadoka/league/rating_store.hpp"
#include "kadoka/relabel/relabeler.hpp"
#include "kadoka/runtime/ai_backend.hpp"
#include "kadoka/runtime/player_api.hpp"

#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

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
//   責務: [make_participant_id: テスト用の一意なParticipantIdを作る],
//   処理: [1: 64桁hex suffixとsha256 prefixを組み立てる],
//   引数: [digit: suffixの構成文字],
//   戻り値: [participant: 再現可能なテストID]
// }
kadoka::best::ParticipantId make_participant_id(const char digit) {
    return {"sha256:" + std::string(64, digit)};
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
//   責務: [expect_invalid: 評価入力の契約違反を検出する],
//   処理: [1: APIを呼び、invalid_argumentを確認する],
//   引数: [source: 元サンプル] [evaluators: 評価個体一覧],
//   戻り値: []
// }
void expect_invalid(const kadoka::relabel::RelabelSource& source,
                    const std::vector<kadoka::relabel::RelabelEvaluator>& evaluators) {
    try {
        (void)kadoka::relabel::evaluate_relabel_sample(source, evaluators);
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("invalid relabel input should be rejected");
}

// {
//   責務: [main: 複数AIの追記、元ラベル保持、個別失敗後の継続を検査する],
//   処理: [
//     1: 2つのAI結果が別々に追加されることを確認する,
//     2: 失敗したAIの後も他AIの結果が残ることを確認する,
//     3: 元ラベル、重複ID、評価個体数の契約を確認する
//   ],
//   引数: [],
//   戻り値: [0: 成功] [1: 検査失敗]
// }
int main() {
    using namespace kadoka;
    try {
        const shogi::Position initial = shogi::Position::startpos();
        const relabel::RelabelSource source{
            .dataset_id = "dataset-2026-01",
            .dataset_revision = "revision-7",
            .sample_id = "game-42-ply-10",
            .position_sfen = initial.to_sfen(),
            .observed_move_usi = "2g2f",
            .observed_score_cp = 24,
        };

        auto first_backend = make_backend("first", "7g7f", 35);
        auto second_backend = make_backend("second", "5g5f", -12);
        shogi::runtime::FunctionAIBackend failing_backend(
            shogi::runtime::AIBackendKind::Script, "failing",
            [](const shogi::Position&, const shogi::SearchLimits&) -> shogi::SearchResult {
                throw std::runtime_error("evaluation transport failed");
            });

        const league::RatingSnapshot first_rating{make_participant_id('1'), 1620.0, 80.0, 12};
        const std::vector<relabel::RelabelEvaluator> evaluators{
            {make_participant_id('1'), "model-v1", "config-a", &first_backend, first_rating},
            {make_participant_id('2'), "model-v2", "config-b", &second_backend},
        };
        shogi::SearchLimits limits;
        limits.time_limit = std::chrono::milliseconds{500};
        limits.depth_limit = 8;
        limits.node_limit = 1000;
        const auto record = relabel::evaluate_relabel_sample(source, evaluators, limits);
        check(record.limits.time_limit == limits.time_limit && record.limits.depth_limit == limits.depth_limit &&
                  record.limits.node_limit == limits.node_limit,
              "relabel output should retain search limits");
        check(record.evaluations.size() == 2, "both evaluator results should be appended");
        check(record.evaluations[0].rating.has_value() && record.evaluations[0].rating->rating == 1620.0 &&
                  record.evaluations[0].rating->games == 12,
              "evaluator rating snapshot should be recorded with its result");
        check(!record.evaluations[1].rating.has_value(), "unrated evaluator should keep an empty rating");

        const bool evaluations_completed =
            record.evaluations[0].status == relabel::RelabelEvaluationStatus::completed &&
            record.evaluations[1].status == relabel::RelabelEvaluationStatus::completed;
        check(evaluations_completed, "successful backends should complete");

        const bool scores_remain_distinct =
            record.evaluations[0].search_result->score_cp == 35 && record.evaluations[1].search_result->score_cp == -12;
        check(scores_remain_distinct, "per-engine scores should remain distinct");

        const auto first_move_usi = shogi::runtime::move_to_usi(record.evaluations[0].search_result->best_move);
        const auto second_move_usi = shogi::runtime::move_to_usi(record.evaluations[1].search_result->best_move);
        const bool moves_remain_distinct = first_move_usi != second_move_usi;
        check(moves_remain_distinct, "engine disagreement should remain observable in the appended results");

        const bool source_is_preserved = record.source.dataset_id == source.dataset_id &&
                                         record.source.sample_id == source.sample_id &&
                                         record.source.dataset_revision == source.dataset_revision &&
                                         record.source.observed_move_usi == source.observed_move_usi &&
                                         record.source.observed_score_cp == source.observed_score_cp &&
                                         record.source.position_sfen == source.position_sfen;
        check(source_is_preserved, "relabel output should preserve the original sample and provenance");

        const std::vector<relabel::RelabelEvaluator> with_failure{
            evaluators[0],
            {make_participant_id('3'), "model-v3", "config-c", &failing_backend},
            evaluators[1],
        };
        const auto partial = relabel::evaluate_relabel_sample(source, with_failure);
        check(partial.evaluations.size() == 3, "one backend failure should not discard other results");

        const bool failure_is_stored = partial.evaluations[1].status == relabel::RelabelEvaluationStatus::failed &&
                                       partial.evaluations[1].error == "evaluation transport failed";
        check(failure_is_stored && partial.evaluations[1].participant.value == make_participant_id('3').value &&
                  partial.evaluations[1].model_version == "model-v3" &&
                  partial.evaluations[1].config_hash == "config-c",
              "backend failure should be retained with evaluator provenance");
        check(partial.evaluations[2].status == relabel::RelabelEvaluationStatus::completed,
              "evaluation should continue after a backend failure");

        unsigned calls = 0;
        shogi::runtime::FunctionAIBackend spy(
            shogi::runtime::AIBackendKind::Native, "spy",
            [&](const shogi::Position& observed, const shogi::SearchLimits& received) {
                ++calls;
                check(observed.to_sfen() == source.position_sfen && received.time_limit == limits.time_limit &&
                          received.depth_limit == limits.depth_limit && received.node_limit == limits.node_limit,
                      "each backend should receive the original position and requested limits");
                shogi::SearchResult result;
                result.best_move = shogi::runtime::move_from_usi("7g7f");
                return result;
            });
        const std::vector<relabel::RelabelEvaluator> spy_evaluators{
            {make_participant_id('4'), "model-v4", "config-d", &spy},
            {make_participant_id('5'), "model-v5", "config-e", &spy},
        };
        const auto spied = relabel::evaluate_relabel_sample(source, spy_evaluators, limits);
        check(calls == 2 && spied.evaluations[0].status == relabel::RelabelEvaluationStatus::completed &&
                  spied.evaluations[1].status == relabel::RelabelEvaluationStatus::completed,
              "both evaluators should receive the requested inputs");

        auto terminal_source = source;
        terminal_source.position_sfen = "9/9/9/9/9/9/9/9/9 b - 1";
        calls = 0;
        const auto terminal = relabel::evaluate_relabel_sample(terminal_source, spy_evaluators, limits);
        check(calls == 0 && terminal.evaluations.size() == spy_evaluators.size(),
              "all evaluations should be recorded without calling backends for a terminal position");
        for (const auto& item : terminal.evaluations) {
            check(item.status == relabel::RelabelEvaluationStatus::failed &&
                      item.turn_status == shogi::runtime::TurnStatus::NoLegalMoves && !item.search_result &&
                      item.error == "position has no legal moves; backend was not called",
                  "no-legal-move positions should not be marked as evaluated");
        }

        // 全個体が失敗しても例外にせず、元サンプルと各失敗理由を残したrecordを返す（#8）。
        const std::vector<relabel::RelabelEvaluator> all_failing{
            {make_participant_id('6'), "model-v6", "config-f", &failing_backend},
            {make_participant_id('7'), "model-v7", "config-g", &failing_backend},
        };
        const auto all_failed = relabel::evaluate_relabel_sample(source, all_failing);
        check(all_failed.evaluations.size() == 2 && all_failed.source.observed_move_usi == source.observed_move_usi &&
                  all_failed.source.observed_score_cp == source.observed_score_cp &&
                  all_failed.source.sample_id == source.sample_id,
              "all-failed relabel should still return the untouched source with provenance");
        for (const auto& item : all_failed.evaluations) {
            check(item.status == relabel::RelabelEvaluationStatus::failed && !item.search_result &&
                      item.error == "evaluation transport failed",
                  "every failed evaluator should keep its failure reason");
        }

        const std::vector<relabel::RelabelEvaluator> one_evaluator{evaluators[0]};
        const std::vector<relabel::RelabelEvaluator> duplicate_evaluators{evaluators[0], evaluators[0]};
        expect_invalid(source, one_evaluator);
        expect_invalid(source, duplicate_evaluators);

        auto missing_backend = evaluators;
        missing_backend[1].backend = nullptr;
        expect_invalid(source, missing_backend);

        // 方策・価値・Qは未記録が既定で、記録時は数値の契約を満たす必要がある（#8）。
        check(!all_failed.evaluations[0].auxiliary && !all_failed.evaluations[1].auxiliary,
              "auxiliary output should default to unrecorded");

        const auto expect_invalid_output = [](const relabel::RelabelAuxiliaryOutput& output, const char* message) {
            try {
                relabel::validate_auxiliary_output(output);
            } catch (const std::invalid_argument&) {
                return;
            }
            throw std::runtime_error(message);
        };
        relabel::RelabelAuxiliaryOutput valid;
        valid.policy = {{"7g7f", 0.6}, {"2g2f", 0.4}};
        valid.value = 0.52;
        valid.q = -0.1;
        relabel::validate_auxiliary_output(valid);
        relabel::validate_auxiliary_output(relabel::RelabelAuxiliaryOutput{});

        auto nan_value = valid;
        nan_value.value = std::numeric_limits<double>::quiet_NaN();
        expect_invalid_output(nan_value, "non-finite value should be rejected");
        auto inf_q = valid;
        inf_q.q = std::numeric_limits<double>::infinity();
        expect_invalid_output(inf_q, "non-finite q should be rejected");
        auto empty_move = valid;
        empty_move.policy[0].move_usi.clear();
        expect_invalid_output(empty_move, "empty policy move should be rejected");
        auto duplicate_move = valid;
        duplicate_move.policy[1].move_usi = "7g7f";
        expect_invalid_output(duplicate_move, "duplicate policy move should be rejected");
        auto negative_probability = valid;
        negative_probability.policy[0].probability = -0.1;
        expect_invalid_output(negative_probability, "negative probability should be rejected");
        auto over_one_probability = valid;
        over_one_probability.policy[0].probability = 1.5;
        expect_invalid_output(over_one_probability, "probability above one should be rejected");
        // providerで取得した追加情報を記録し、不正な値や例外でも着手と評価値を保持する（#8）。
        auto provided = evaluators;
        provided[0].auxiliary_provider = [](const shogi::Position&, const shogi::SearchResult&) {
            relabel::RelabelAuxiliaryOutput output;
            output.policy = {{"7g7f", 0.75}, {"2g2f", 0.25}};
            output.value = 0.5;
            return std::optional{output};
        };
        provided[1].auxiliary_provider = [](const shogi::Position&, const shogi::SearchResult&) {
            relabel::RelabelAuxiliaryOutput output;
            output.policy = {{"1a1b", 1.0}};
            return std::optional{output};
        };
        const auto with_auxiliary = relabel::evaluate_relabel_sample(source, provided);
        const auto& recorded = with_auxiliary.evaluations[0];
        check(recorded.auxiliary && recorded.auxiliary->policy.size() == 2 && recorded.auxiliary->value == 0.5 &&
                  !recorded.auxiliary->q && !recorded.auxiliary_error,
              "provided policy and value should be recorded");
        const auto& illegal = with_auxiliary.evaluations[1];
        check(!illegal.auxiliary && illegal.auxiliary_error &&
                  illegal.status == relabel::RelabelEvaluationStatus::completed && illegal.search_result,
              "illegal policy move should be rejected without discarding the search result");
        provided[0].auxiliary_provider =
            [](const shogi::Position&, const shogi::SearchResult&) -> std::optional<relabel::RelabelAuxiliaryOutput> {
            throw std::runtime_error("policy unavailable");
        };
        const auto provider_failed = relabel::evaluate_relabel_sample(source, provided);
        check(provider_failed.evaluations[0].auxiliary_error == "policy unavailable" &&
                  provider_failed.evaluations[0].status == relabel::RelabelEvaluationStatus::completed,
              "provider failure should be retained per evaluator");
        auto non_finite_rating = evaluators;
        non_finite_rating[0].rating->rating = std::numeric_limits<double>::infinity();
        expect_invalid(source, non_finite_rating);
        auto over_sum = valid;
        over_sum.policy[1].probability = 0.5;
        expect_invalid_output(over_sum, "probability sum above one should be rejected");
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
