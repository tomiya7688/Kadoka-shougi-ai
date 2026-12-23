#include "kadoka/nfsp/average_policy.hpp"

#include <cmath>
#include <stdexcept>

namespace kadoka::nfsp {
namespace {

/* {
  "責務": {
    "require_legal_count": "合法手数が1以上であることを確かめる"
  },
  "処理": [
    "0なら例外を送出する"
  ],
  "引数": {
    "legal_count": "検査する合法手数"
  },
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "0の時は std::invalid_argument"
  ]
} */
void require_legal_count(const std::size_t legal_count) {
    if (legal_count == 0)
        throw std::invalid_argument("legal_count must be positive");
}

} // namespace

void AveragePolicy::observe(const std::string& info_state, const std::size_t legal_count, const std::size_t action,
                            const double weight) {
    require_legal_count(legal_count);
    if (action >= legal_count)
        throw std::invalid_argument("action is out of range");
    if (!std::isfinite(weight) || weight <= 0.0)
        throw std::invalid_argument("weight must be a positive finite value");

    auto found = sums_.find(info_state);
    if (found == sums_.end())
        found = sums_.emplace(info_state, std::vector<double>(legal_count, 0.0)).first;
    if (found->second.size() != legal_count)
        throw std::invalid_argument("legal_count differs from the recorded state");
    found->second[action] += weight;
}

std::vector<double> AveragePolicy::probabilities(const std::string& info_state, const std::size_t legal_count) const {
    require_legal_count(legal_count);
    const auto found = sums_.find(info_state);
    if (found != sums_.end() && found->second.size() != legal_count)
        throw std::invalid_argument("legal_count differs from the recorded state");

    std::vector<double> result(legal_count, 1.0 / static_cast<double>(legal_count));
    if (found == sums_.end())
        return result;

    double total = 0.0;
    for (const double sum : found->second)
        total += sum;
    if (total <= 0.0)
        return result;
    for (std::size_t i = 0; i < legal_count; ++i)
        result[i] = found->second[i] / total;
    return result;
}

bool AveragePolicy::contains(const std::string& info_state) const {
    return sums_.find(info_state) != sums_.end();
}

std::size_t AveragePolicy::state_count() const noexcept {
    return sums_.size();
}

} /* namespace kadoka::nfsp */
