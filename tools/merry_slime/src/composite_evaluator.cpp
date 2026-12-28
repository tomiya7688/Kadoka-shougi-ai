#include "kadoka/merry_slime/composite_evaluator.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::merry_slime {

CompositeEvaluator::CompositeEvaluator(std::vector<EvaluatorComponent> components) {
    double total = 0.0;
    for (const auto& component : components) {
        if (!component.evaluator)
            throw std::invalid_argument("component evaluator must not be null");
        if (!std::isfinite(component.scale) || component.scale <= 0.0)
            throw std::invalid_argument("component scale must be finite and positive");
        if (!std::isfinite(component.weight) || component.weight < 0.0)
            throw std::invalid_argument("component weight must be finite and non-negative");
        if (!std::isfinite(component.confidence) || component.confidence < 0.0 || component.confidence > 1.0)
            throw std::invalid_argument("component confidence must be within [0, 1]");
        total += component.weight * component.confidence;
    }
    if (!std::isfinite(total) || total <= 0.0)
        throw std::invalid_argument("total effective weight must be positive");
    for (auto& component : components) {
        const double effective = component.weight * component.confidence;
        if (effective > 0.0)
            terms_.push_back({std::move(component.evaluator), effective / (component.scale * total)});
    }
}

int CompositeEvaluator::evaluate(const shogi::Position& position) const {
    double fused = 0.0;
    for (const auto& term : terms_)
        fused += term.coefficient * term.evaluator->evaluate(position);
    constexpr double kLimit = alpha_beta::kMateScore / 2;
    return static_cast<int>(std::llround(std::clamp(fused * 100.0, -kLimit, kLimit)));
}

} // namespace kadoka::merry_slime
