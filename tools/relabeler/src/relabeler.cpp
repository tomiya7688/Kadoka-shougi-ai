#include "kadoka/relabel/relabeler.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/runtime/player_api.hpp"

#include <cmath>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::relabel {
namespace {

// {
//   責務: [validate_relabel_inputs: source provenanceとevaluator群の一意性を守る],
//   処理: [
//     1: 元レコード識別情報を検証する,
//     2: evaluator数、backend、version、config、ID重複を検証する
//   ],
//   引数: [source: 評価対象の元サンプル] [evaluators: 評価を依頼する個体一覧],
//   戻り値: [],
//   エラー: [契約違反をstd::invalid_argumentで通知する]
// }
void validate_relabel_inputs(const RelabelSource& source, std::span<const RelabelEvaluator> evaluators) {
    if (source.dataset_id.empty() || source.dataset_revision.empty() || source.sample_id.empty() ||
        source.position_sfen.empty()) {
        throw std::invalid_argument("relabel source identifiers and position are required");
    }
    if (evaluators.size() < 2)
        throw std::invalid_argument("at least two relabel evaluators are required");

    std::set<std::string> participant_ids;
    for (const RelabelEvaluator& evaluator : evaluators) {
        if (evaluator.participant.value.empty() || evaluator.model_version.empty() || evaluator.config_hash.empty() ||
            evaluator.backend == nullptr) {
            throw std::invalid_argument("each evaluator requires an ID, version, config hash, and backend");
        }
        if (!participant_ids.insert(evaluator.participant.value).second)
            throw std::invalid_argument("relabel evaluator participant IDs must be unique");
        if (evaluator.rating &&
            (!std::isfinite(evaluator.rating->rating) || !std::isfinite(evaluator.rating->uncertainty))) {
            throw std::invalid_argument("relabel evaluator rating must be finite");
        }
    }
}

// {
//   責務: [collect_auxiliary_output: 追加情報を取得し、検査を通ったものだけを記録する],
//   処理: [
//     1: providerから追加情報を受け取る,
//     2: 数値と方策着手の合法性を検査する,
//     3: 失敗はauxiliary_errorへ記録する
//   ],
//   引数: [provider: 追加情報の取得口] [position: 評価した局面] [evaluation: 探索結果を持つ記録先],
//   戻り値: []
// }
void collect_auxiliary_output(const RelabelAuxiliaryProvider& provider, const shogi::Position& position,
                              RelabelEvaluation& evaluation) {
    try {
        std::optional<RelabelAuxiliaryOutput> output = provider(position, *evaluation.search_result);
        if (!output)
            return;
        validate_auxiliary_output(*output);
        std::set<std::string> legal_moves;
        for (const shogi::Move& move : shogi::generate_legal_moves(position))
            legal_moves.insert(shogi::runtime::move_to_usi(move));
        for (const RelabelPolicyEntry& entry : output->policy) {
            if (!legal_moves.contains(entry.move_usi))
                throw std::invalid_argument("policy move is not legal in the position");
        }
        evaluation.auxiliary = std::move(output);
    } catch (const std::exception& error) {
        evaluation.auxiliary_error = error.what();
    } catch (...) {
        evaluation.auxiliary_error = "auxiliary provider failed with a non-standard exception";
    }
}

} // namespace

// {
//   責務: [evaluate_relabel_sample: 各AIの再評価を独立して記録する],
//   処理: [1: 入力を検証する] [2: 同じ局面を各AIへ渡す] [3: 成否と取得できた追加情報を記録する],
//   引数: [source: 元サンプル] [evaluators: 評価個体] [limits: 探索制限],
//   戻り値: [元サンプルと各個体の評価結果],
//   エラー: [入力不正時は例外を送出する]
// }
RelabelRecord evaluate_relabel_sample(const RelabelSource& source, std::span<const RelabelEvaluator> evaluators,
                                      const shogi::SearchLimits& limits) {
    validate_relabel_inputs(source, evaluators);
    const shogi::Position position = shogi::Position::from_sfen(source.position_sfen);

    RelabelRecord record{source, {}, limits};
    record.evaluations.reserve(evaluators.size());
    for (const RelabelEvaluator& evaluator : evaluators) {
        RelabelEvaluation evaluation{
            .participant = evaluator.participant,
            .model_version = evaluator.model_version,
            .config_hash = evaluator.config_hash,
            .rating = evaluator.rating,
        };
        try {
            const shogi::runtime::TurnResult result = shogi::runtime::run_ai_turn(*evaluator.backend, position, limits);
            evaluation.turn_status = result.status;
            evaluation.search_result = result.search_result;
            evaluation.decision_time = result.decision_time;
            if (result.status == shogi::runtime::TurnStatus::IllegalMove) {
                evaluation.status = RelabelEvaluationStatus::failed;
                evaluation.error = "backend proposed an illegal move";
            } else if (result.status == shogi::runtime::TurnStatus::NoLegalMoves) {
                evaluation.status = RelabelEvaluationStatus::failed;
                evaluation.error = "position has no legal moves; backend was not called";
            } else {
                evaluation.status = RelabelEvaluationStatus::completed;
            }
        } catch (const std::exception& error) {
            evaluation.status = RelabelEvaluationStatus::failed;
            evaluation.error = error.what();
        } catch (...) {
            evaluation.status = RelabelEvaluationStatus::failed;
            evaluation.error = "backend failed with a non-standard exception";
        }

        if (evaluator.auxiliary_provider && evaluation.status == RelabelEvaluationStatus::completed &&
            evaluation.search_result) {
            collect_auxiliary_output(evaluator.auxiliary_provider, position, evaluation);
        }

        // 1個体ごとの失敗をrecordへ残し、後続evaluatorの結果を失わない。
        record.evaluations.push_back(std::move(evaluation));
    }
    return record;
}

// {
//   責務: [validate_auxiliary_output: 方策・価値・Qの数値を記録前に検査する],
//   処理: [1: 価値とQを検査する] [2: 方策の着手名と確率を検査する] [3: 方策確率の合計を検査する],
//   引数: [output: 検査する追加情報],
//   戻り値: [],
//   エラー: [契約違反はstd::invalid_argumentで通知する]
// }
void validate_auxiliary_output(const RelabelAuxiliaryOutput& output) {
    // 許容誤差は仮の値（#8）。浮動小数点の丸めで合計が1をわずかに超える場合を許すための値。
    constexpr double kProbabilitySumTolerance = 1e-6;

    if (output.value && !std::isfinite(*output.value))
        throw std::invalid_argument("auxiliary value must be finite");
    if (output.q && !std::isfinite(*output.q))
        throw std::invalid_argument("auxiliary q must be finite");

    std::set<std::string> moves;
    double sum = 0.0;
    for (const RelabelPolicyEntry& entry : output.policy) {
        if (entry.move_usi.empty())
            throw std::invalid_argument("policy move must not be empty");
        if (!moves.insert(entry.move_usi).second)
            throw std::invalid_argument("policy moves must be unique");
        if (!std::isfinite(entry.probability) || entry.probability < 0.0 || entry.probability > 1.0)
            throw std::invalid_argument("policy probability must be a finite value in [0, 1]");
        sum += entry.probability;
    }
    if (sum > 1.0 + kProbabilitySumTolerance)
        throw std::invalid_argument("policy probabilities must not sum to more than 1");
}

} // namespace kadoka::relabel
