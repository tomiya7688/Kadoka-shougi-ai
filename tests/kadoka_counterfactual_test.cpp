#include "kadoka/relabel/counterfactual.hpp"
#include "kadoka/runtime/ai_backend.hpp"
#include "kadoka/runtime/player_api.hpp"

#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

/*
{
  "責務": { "check": "条件がfalseならテストを失敗させる" },
  "引数": { "condition": "検証条件", "message": "失敗理由" }
}
*/
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": { "make_participant_id": "テスト用の一意なParticipantIdを作る" },
  "引数": { "digit": "suffixの構成文字" },
  "戻り値": { "participant": "再現可能なテストID" }
}
*/
kadoka::best::ParticipantId make_participant_id(const char digit) {
    return {"sha256:" + std::string(64, digit)};
}

/*
{
  "責務": { "make_backend": "指定着手と評価値を返すテストbackendを作る" },
  "引数": { "name": "backend名", "move_usi": "合法な着手", "score": "返す評価値" },
  "戻り値": { "backend": "決定論的なテストbackend" }
}
*/
kadoka::shogi::runtime::FunctionAIBackend make_backend(std::string name, std::string move_usi,
                                                       const std::int32_t score) {
    return {
        kadoka::shogi::runtime::AIBackendKind::Native, std::move(name),
        [move_usi = std::move(move_usi), score](const kadoka::shogi::Position&, const kadoka::shogi::SearchLimits&) {
            kadoka::shogi::SearchResult result;
            result.best_move = kadoka::shogi::runtime::move_from_usi(move_usi);
            result.score_cp = score;
            result.nodes = 250;
            result.depth = 6;
            return result;
        }};
}

/*
{
  "責務": { "make_failing_backend": "常に例外を投げるテストbackendを作る" },
  "戻り値": { "backend": "評価に失敗するテストbackend" }
}
*/
kadoka::shogi::runtime::FunctionAIBackend make_failing_backend() {
    return {kadoka::shogi::runtime::AIBackendKind::Script, "failing",
            [](const kadoka::shogi::Position&, const kadoka::shogi::SearchLimits&) -> kadoka::shogi::SearchResult {
                throw std::runtime_error("evaluation transport failed");
            }};
}

/*
{
  "責務": { "make_source": "反事実の検査に使う元サンプルを作る" },
  "引数": { "observed_move": "棋譜で実際に選ばれた着手。空なら観測着手なし" },
  "戻り値": { "source": "初期局面を持つ元サンプル" }
}
*/
kadoka::relabel::RelabelSource make_source(const std::optional<std::string>& observed_move) {
    const kadoka::shogi::Position initial = kadoka::shogi::Position::startpos();
    return {
        .dataset_id = "dataset-2026-01",
        .dataset_revision = "revision-7",
        .sample_id = "game-42-ply-10",
        .position_sfen = initial.to_sfen(),
        .observed_move_usi = observed_move,
        .observed_score_cp = 24,
    };
}

/*
{
  "責務": { "main": "反事実エントリが観測着手・不確かさ・推定器情報を分離して保存されることを検査する" },
  "処理": [
    "観測着手と異なる候補だけがエントリになることを確認する",
    "推定器が1つの場合に値を保存しないことを確認する",
    "失敗した推定器を不確かさの数に含めないことを確認する",
    "対局結果の列が推定値とは別に未設定のままであることを確認する"
  ],
  "戻り値": { "0": "成功", "1": "検査失敗" }
}
*/
int main() {
    using namespace kadoka;
    try {
        shogi::SearchLimits limits;
        limits.node_limit = 1000;
        limits.depth_limit = 8;

        /* 観測着手2g2f、推定器1が7g7fを選び、推定器2は観測着手を選ぶ。 */
        auto first_backend = make_backend("first", "7g7f", 35);
        auto second_backend = make_backend("second", "2g2f", 10);
        const std::vector<relabel::RelabelEvaluator> evaluators{
            {make_participant_id('1'), "model-v1", "config-a", &first_backend},
            {make_participant_id('2'), "model-v2", "config-b", &second_backend},
        };
        const auto record = relabel::evaluate_relabel_sample(make_source("2g2f"), evaluators, limits);
        const auto entries = relabel::build_counterfactual_entries(record);
        check(entries.size() == 1, "only the non-observed candidate should become an entry");

        const relabel::CounterfactualEntry& entry = entries.front();
        check(entry.candidate_action_usi == "7g7f", "candidate should be the estimator's non-observed move");
        check(entry.observed_action_usi.has_value() && *entry.observed_action_usi == "2g2f",
              "observed action should be stored separately");
        check(entry.estimated_return_cp == 35, "estimated return should be the estimator's own score");
        check(entry.estimator.value == make_participant_id('1').value && entry.model_version == "model-v1" &&
                  entry.config_hash == "config-a",
              "estimator provenance should match the estimator that proposed the candidate");
        check(entry.reported_nodes == 250, "reported nodes should be kept");
        check(entry.search_budget.node_limit == limits.node_limit &&
                  entry.search_budget.depth_limit == limits.depth_limit,
              "search budget should match the limits given to the batch");
        check(entry.confidence.estimator_count == 2, "uncertainty should count completed estimators");
        check(entry.confidence.score_spread_cp == 25, "score spread should be the max minus min");
        check(entry.confidence.agreement == 0.5, "agreement should be the share of estimators choosing the candidate");
        check(!entry.hindsight_result.has_value(), "hindsight result must not be filled from search values");
        check(entry.dataset_id == "dataset-2026-01" && entry.dataset_revision == "revision-7" &&
                  entry.sample_id == "game-42-ply-10",
              "source provenance should be carried over unchanged");

        /* 推定器の1つが失敗すると完了数は1になり、不確かさを定義できず、エントリを保存しない。 */
        auto failing_backend = make_failing_backend();
        const std::vector<relabel::RelabelEvaluator> one_completed{
            {make_participant_id('1'), "model-v1", "config-a", &first_backend},
            {make_participant_id('3'), "model-v3", "config-c", &failing_backend},
        };
        const auto one_completed_record = relabel::evaluate_relabel_sample(make_source("2g2f"), one_completed, limits);
        check(relabel::build_counterfactual_entries(one_completed_record).empty(),
              "a single completed estimator must not produce counterfactual entries");

        /* 同じ候補を複数の推定器が選ぶ場合は、同意率が上がる。観測着手なしでも保存する。 */
        auto third_backend = make_backend("third", "7g7f", 20);
        auto fourth_backend = make_backend("fourth", "5g5f", -12);
        const std::vector<relabel::RelabelEvaluator> three_estimators{
            {make_participant_id('1'), "model-v1", "config-a", &first_backend},
            {make_participant_id('4'), "model-v4", "config-d", &third_backend},
            {make_participant_id('5'), "model-v5", "config-e", &fourth_backend},
        };
        const auto no_observed_record =
            relabel::evaluate_relabel_sample(make_source(std::nullopt), three_estimators, limits);
        const auto no_observed_entries = relabel::build_counterfactual_entries(no_observed_record);
        check(no_observed_entries.size() == 3, "without an observed action every completed move is a candidate");
        check(!no_observed_entries.front().observed_action_usi.has_value(),
              "missing observed action should stay empty");
        check(no_observed_entries[0].confidence.agreement == 2.0 / 3.0 &&
                  no_observed_entries[1].confidence.agreement == 2.0 / 3.0 &&
                  no_observed_entries[2].confidence.agreement == 1.0 / 3.0,
              "agreement should count the estimators choosing each candidate");
        check(no_observed_entries[0].confidence.score_spread_cp == 47,
              "score spread should use all completed estimators");

        /* 生成されたエントリは保存条件を満たし、不確かさを欠く手組みの値は保存条件を満たさない。 */
        for (const relabel::CounterfactualEntry& entry : no_observed_entries)
            check(relabel::is_storable_counterfactual(entry), "generated entries must carry uncertainty");
        relabel::CounterfactualEntry unmeasured = no_observed_entries.front();
        unmeasured.confidence = relabel::CounterfactualConfidence{};
        check(!relabel::is_storable_counterfactual(unmeasured),
              "an entry without enough estimators must not be storable");
        relabel::CounterfactualEntry out_of_range = no_observed_entries.front();
        out_of_range.confidence.agreement = 1.5;
        check(!relabel::is_storable_counterfactual(out_of_range), "agreement above 1 must not be storable");
        relabel::CounterfactualEntry negative_spread = no_observed_entries.front();
        negative_spread.confidence.score_spread_cp = -1;
        check(!relabel::is_storable_counterfactual(negative_spread), "negative spread must not be storable");
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
