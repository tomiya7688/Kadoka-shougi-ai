#include "kadoka/ai_contracts/search_evidence.hpp"

namespace kadoka::ai_contracts {

// {"責務": "evidence_from: αβ の結果を写す", "引数": {"result": "結果", "requested_depth": "要求した深さ"}, "戻り値": "根拠"}
SearchEvidence evidence_from(const alpha_beta::SearchResult& result, unsigned requested_depth) {
    SearchEvidence evidence;
    evidence.score = result.score;
    evidence.depth = result.depth_reached > 0 ? static_cast<unsigned>(result.depth_reached) : 0U;
    evidence.nodes = result.nodes;
    if (result.best_move)
        evidence.pv.push_back(*result.best_move);
    evidence.complete = evidence.depth >= requested_depth;
    return evidence;
}

// {"責務": "evidence_from: Engine の結果を写す", "引数": {"result": "結果", "requested_depth": "要求した深さ"}, "戻り値": "根拠"}
SearchEvidence evidence_from(const shogi::SearchResult& result, std::optional<unsigned> requested_depth) {
    SearchEvidence evidence;
    evidence.score = result.score_cp;
    evidence.depth = result.depth;
    evidence.nodes = result.nodes;
    if (result.action == shogi::EngineAction::Move)
        evidence.pv.push_back(result.best_move);
    evidence.complete = requested_depth.has_value() && result.depth >= *requested_depth;
    return evidence;
}

} // namespace kadoka::ai_contracts
