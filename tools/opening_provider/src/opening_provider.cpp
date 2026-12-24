#include "kadoka/opening/opening_provider.hpp"

#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::opening {
namespace {

// {
//   責務: [validate_candidates: 定跡候補の信頼度と重みが範囲内かを確かめる],
//   処理: [1: 信頼度が0以上1以下の有限値か確かめる] [2: 重みが0以上の有限値か確かめる],
//   引数: [candidates: 検査する候補の列],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [範囲外または非有限の値があればinvalid_argument]
// }
void validate_candidates(const std::vector<OpeningCandidate>& candidates) {
    for (const auto& candidate : candidates) {
        if (!std::isfinite(candidate.confidence) || candidate.confidence < 0.0 || candidate.confidence > 1.0)
            throw std::invalid_argument("opening confidence must be finite and within [0, 1]");
        if (!std::isfinite(candidate.weight) || candidate.weight < 0.0)
            throw std::invalid_argument("opening weight must be finite and non-negative");
    }
}

// {
//   責務: [to_scored: 定跡候補を選択器が読むスコア付き候補へ変換する],
//   処理: [1: スコアを信頼度と重みの積にする],
//   引数: [candidates: 定跡候補の列],
//   戻り値: [scored: スコア付き候補の列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<move_selector::ScoredMove> to_scored(const std::vector<OpeningCandidate>& candidates) {
    std::vector<move_selector::ScoredMove> scored;
    scored.reserve(candidates.size());
    for (const auto& candidate : candidates)
        scored.push_back({candidate.move, candidate.confidence * candidate.weight});
    return scored;
}

} // namespace

void InMemoryOpeningProvider::add(std::string position_key, std::vector<OpeningCandidate> candidates) {
    if (position_key.empty())
        throw std::invalid_argument("opening position key must not be empty");
    validate_candidates(candidates);
    table_[std::move(position_key)] = std::move(candidates);
}

std::string InMemoryOpeningProvider::name() const {
    return "in_memory";
}

std::vector<OpeningCandidate> InMemoryOpeningProvider::candidates(std::string_view position_key) const {
    const auto found = table_.find(position_key);
    if (found == table_.end())
        return {};
    return found->second;
}

std::optional<OpeningChoice> choose_with_opening(const OpeningProvider& provider, std::string_view position_key,
                                                 move_selector::MoveSelector& selector,
                                                 std::span<const move_selector::ScoredMove> engine_candidates) {
    // 定跡の候補を先に試す。選択器が手を返さなければ探索側へ戻す。
    const auto opening = provider.candidates(position_key);
    if (!opening.empty()) {
        const auto scored = to_scored(opening);
        if (const auto move = selector.select(scored))
            return OpeningChoice{*move, OpeningSource::opening};
    }
    if (const auto move = selector.select(engine_candidates))
        return OpeningChoice{*move, OpeningSource::engine_fallback};
    return std::nullopt;
}

OpeningDecisionRecord decide_with_opening(const OpeningSettings& settings, const OpeningProvider& provider,
                                          std::string_view position_key, move_selector::MoveSelector& selector,
                                          const EngineCandidateGenerator& generate_engine_candidates) {
    if (!generate_engine_candidates)
        throw std::invalid_argument("engine candidate generator must not be empty");
    if (settings.enabled && position_key.empty())
        throw std::invalid_argument("opening position key must not be empty when the opening is enabled");

    OpeningDecisionRecord record;
    record.enabled = settings.enabled;
    record.provider_name = provider.name();
    record.selector_name = selector.name();
    record.seed = settings.seed;

    // 探索側の候補は、有効・無効のどちらでも生成器から得る。
    const auto engine_candidates = generate_engine_candidates(position_key);
    if (settings.enabled) {
        record.choice = choose_with_opening(provider, position_key, selector, engine_candidates);
    } else if (const auto move = selector.select(engine_candidates)) {
        // 無効時は定跡の供給源を参照せず、探索側の候補だけで選ぶ。
        record.choice = OpeningChoice{*move, OpeningSource::engine_fallback};
    }
    return record;
}

} // namespace kadoka::opening
