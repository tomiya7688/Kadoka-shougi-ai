#include "kadoka/evaluation_program/symbolic_expert.hpp"

#include "kadoka/movegen.hpp"

#include <algorithm>
#include <cstddef>

namespace kadoka::evaluation_program {

namespace {

// #319 仮の値: 確信度の基準の差（cp）。CONFIDENCE_SCORER_V1 の基準（100 cp）と同じ値を使う。
constexpr double kConfidenceGapScale = 100.0;

} // namespace

SymbolicExpertResponse answer_symbolic_expert(const ProgramEvaluator& evaluator, const shogi::Position& position) {
    SymbolicExpertResponse response;
    const EvaluationTrace trace = evaluator.explain(position);
    response.score = trace.score;
    response.program_hash = evaluator.hash();
    response.feature_library_version = std::string(kFeatureLibraryVersion);
    response.dsl_version = std::string(kDslVersion);

    // 根の直下の節点（経路 "r.N" は3文字）を寄与の内訳にする
    for (const auto& entry : trace.entries) {
        if (entry.path.size() == 3)
            response.contributions.push_back(entry);
    }

    // 合法手ごとに指した後の局面を評価し、手番側の視点に直す（指した後は相手の手番）
    for (const auto& move : shogi::generate_legal_moves(position)) {
        const shogi::Position after = position.after_move(move);
        response.candidate_ranking.push_back(RankedMove{move, -evaluator.evaluate(after)});
    }
    std::stable_sort(response.candidate_ranking.begin(), response.candidate_ranking.end(),
                     [](const RankedMove& a, const RankedMove& b) { return a.score > b.score; });

    if (response.candidate_ranking.empty()) {
        response.confidence = 0.0;
    } else if (response.candidate_ranking.size() == 1) {
        // 選択肢が1つなら比べる相手がいないので確信度は1
        response.confidence = 1.0;
    } else {
        const double gap = static_cast<double>(response.candidate_ranking[0].score) -
                           static_cast<double>(response.candidate_ranking[1].score);
        const double non_negative_gap = gap < 0.0 ? 0.0 : gap;
        response.confidence = non_negative_gap / (non_negative_gap + kConfidenceGapScale);
    }
    return response;
}

} // namespace kadoka::evaluation_program
