#include "kadoka/relabel/maru_belief_gap.hpp"
#include "kadoka/runtime/player_api.hpp"
#include "kadoka/usi.hpp"

#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::obake_maru::MaruConfig;
using kadoka::obake_maru::MaruEngine;
using kadoka::relabel::analyze_maru_belief_gap;
using kadoka::relabel::evaluate_relabel_sample;
using kadoka::relabel::make_maru_relabel_source;
using kadoka::relabel::RelabelEvaluator;
using kadoka::shogi::Position;
using kadoka::shogi::SearchLimits;
using kadoka::shogi::SearchResult;

// 平手の初期局面（先手番）。
const char kStartSfen[] = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";

/* {"責務": "require: Releaseでも検査を評価し、失敗理由を報告する", "処理": ["1: 条件が偽なら例外を送出する"], "引数": {"condition": "期待条件", "message": "失敗理由"}, "戻り値": {}, "副作用": "なし", "エラー": "期待条件が偽ならruntime_error"} */
void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {"責務": "make_participant: テスト用の一意な評価個体IDを作る", "処理": ["1: 64桁の sha256 形式の文字列にする"], "引数": {"digit": "識別用の1文字"}, "戻り値": {"id": "個体ID"}, "副作用": "なし", "エラー": "なし"} */
kadoka::best::ParticipantId make_participant(const char digit) {
    return {"sha256:" + std::string(64, digit)};
}

/* {"責務": "fixed_backend: 常に同じ手と評価値を返すテスト用のAIを作る", "処理": ["1: 指定の手を best_move にした結果を返す"], "引数": {"move_usi": "合法な手", "score": "評価値"}, "戻り値": {"backend": "テスト用AI"}, "副作用": "なし", "エラー": "なし"} */
kadoka::shogi::runtime::FunctionAIBackend fixed_backend(std::string move_usi, std::int32_t score) {
    return {kadoka::shogi::runtime::AIBackendKind::Native, "fixed",
            [move_usi = std::move(move_usi), score](const Position&, const SearchLimits&) {
                SearchResult result{};
                result.best_move = kadoka::shogi::runtime::move_from_usi(move_usi);
                result.score_cp = score;
                result.depth = 1;
                return result;
            }};
}

/* {"責務": "test_agreement_and_failure_are_recorded: まるの手と強いAIの最善手の一致と、失敗した個体の扱いを確かめる", "処理": ["1: まるの決定から元サンプルを作り、観測着手が一致することを確かめる", "2: 一致する強いAIと一致しない強いAIと失敗するAIで再評価する", "3: 完了数・一致数・個体ごとの結果を確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_agreement_and_failure_are_recorded() {
    const Position position = Position::from_sfen(kStartSfen);
    MaruConfig config;
    config.seed = 3;
    config.distraction_enabled = false;
    MaruEngine engine(config);
    const auto trace = engine.decide(position, SearchLimits{});
    require(trace.selected_move.has_value(), "the maru decision must select a move");
    const std::string maru_usi = kadoka::shogi::move_to_usi(*trace.selected_move);

    const auto source =
        make_maru_relabel_source("dataset-2026-01", "revision-7", "maru-game-1-ply-1", kStartSfen, trace);
    require(source.observed_move_usi == maru_usi, "the observed move must be maru's choice");
    require(!source.observed_score_cp.has_value(), "maru's total must not be used as a cp label");

    const std::string other_usi = maru_usi == "2g2f" ? "7g7f" : "2g2f";
    auto agreeing = fixed_backend(maru_usi, 30);
    auto disagreeing = fixed_backend(other_usi, 20);
    auto failing = kadoka::shogi::runtime::FunctionAIBackend(
        kadoka::shogi::runtime::AIBackendKind::Native, "failing",
        [](const Position&, const SearchLimits&) -> SearchResult { throw std::runtime_error("backend down"); });
    const std::vector<RelabelEvaluator> evaluators{
        {make_participant('a'), "strong-v1", "cfg-a", &agreeing},
        {make_participant('b'), "strong-v2", "cfg-b", &disagreeing},
        {make_participant('c'), "strong-v3", "cfg-c", &failing},
    };
    const auto record = evaluate_relabel_sample(source, evaluators);
    require(record.source.observed_move_usi == maru_usi, "the relabel must keep the observed label");

    const auto gap = analyze_maru_belief_gap(trace, record);
    require(gap.sample_id == "maru-game-1-ply-1", "the sample id must be kept");
    require(gap.maru_move_usi == maru_usi, "the maru move must be kept");
    require(gap.completed_evaluators == 2, "the failing backend must not count as completed");
    require(gap.agreeing_evaluators == 1, "exactly one strong engine must agree with maru");
    require(gap.evaluators.size() == 3, "every evaluation must be listed");
    require(gap.evaluators[0].agrees_with_maru && gap.evaluators[0].strong_score_cp == 30,
            "the agreeing evaluator must keep its score");
    require(!gap.evaluators[1].agrees_with_maru && gap.evaluators[1].strong_best_usi == other_usi,
            "the disagreeing evaluator must keep its best move");
    require(!gap.evaluators[2].completed && !gap.evaluators[2].strong_best_usi.has_value(),
            "the failing evaluator must be recorded as not completed");
}

/* {"責務": "test_empty_trace_has_no_agreement: 候補が無い決定では一致が無いことを確かめる", "処理": ["1: 空の決定記録と空の観測着手を作る", "2: 一致の件数が0であることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_empty_trace_has_no_agreement() {
    const kadoka::obake_maru::MaruTrace empty{};
    const auto source = make_maru_relabel_source("d", "r", "s", kStartSfen, empty);
    require(!source.observed_move_usi.has_value(), "an empty trace must not create an observed move");
    const kadoka::relabel::RelabelRecord record{source, {}, {}};
    const auto gap = analyze_maru_belief_gap(empty, record);
    require(!gap.maru_move_usi.has_value() && gap.agreeing_evaluators == 0, "an empty trace must not agree");
}

/* {"責務": "test_loss_and_rank_are_measured: 強いAIの最善手のまる内順位と、着手後の再評価からの損失を確かめる", "処理": ["1: まるの手を指した後の元サンプルを作り、着手前後を固定評価値のAIで再評価する", "2: 順位1・採点差0と損失を確かめる", "3: 違法手では着手後サンプルを作らないことを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_loss_and_rank_are_measured() {
    const Position position = Position::from_sfen(kStartSfen);
    MaruConfig config;
    config.distraction_enabled = false;
    MaruEngine engine(config);
    const auto trace = engine.decide(position, SearchLimits{});
    const std::string maru_usi = kadoka::shogi::move_to_usi(*trace.selected_move);
    const auto source = make_maru_relabel_source("d", "r", "s", kStartSfen, trace);
    const auto after_source = kadoka::relabel::make_maru_followup_source(source);
    require(after_source.has_value() && after_source->sample_id == "s#after", "a legal move needs a follow-up");

    auto before_a = fixed_backend(maru_usi, 50);
    auto before_b = fixed_backend(maru_usi, 40);
    auto after_a = fixed_backend("3c3d", 200);
    auto after_b = fixed_backend("3c3d", 100);
    const std::vector<RelabelEvaluator> before{{make_participant('a'), "v", "c", &before_a},
                                               {make_participant('b'), "v", "c", &before_b}};
    const std::vector<RelabelEvaluator> after{{make_participant('a'), "v", "c", &after_a},
                                              {make_participant('b'), "v", "c", &after_b}};
    const auto record = evaluate_relabel_sample(source, before);
    const auto after_record = evaluate_relabel_sample(*after_source, after);
    const auto gap = analyze_maru_belief_gap(trace, record, &after_record);
    require(!gap.maru_move_illegal, "the move is legal");
    require(gap.evaluators[0].strong_best_maru_rank == 1u && gap.evaluators[0].maru_preference_margin == 0,
            "maru's own choice must rank first");
    require(gap.evaluators[0].maru_loss_cp == 250 && gap.evaluators[1].maru_loss_cp == 140, "loss in cp");

    auto illegal = source;
    illegal.observed_move_usi = "5e5d";
    require(!kadoka::relabel::make_maru_followup_source(illegal).has_value(), "an illegal move has no follow-up");
}

} // namespace

int main() {
    try {
        test_agreement_and_failure_are_recorded();
        test_empty_trace_has_no_agreement();
        test_loss_and_rank_are_measured();
    } catch (const std::exception& error) {
        std::cerr << "maru belief gap test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "maru belief gap tests passed\n";
    return 0;
}
