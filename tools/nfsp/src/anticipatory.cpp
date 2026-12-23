#include "kadoka/nfsp/anticipatory.hpp"

#include <cmath>
#include <stdexcept>
#include <string>

namespace kadoka::nfsp {
namespace {

/* 分布の合計が1からどれだけ離れてよいか（丸め誤差の許容）。 */
constexpr double kSumTolerance = 1e-9;

/* {
  "責務": {
    "require_probability_vector": "行動分布として妥当か（有限な非負値で、合計が1）を確かめる"
  },
  "処理": [
    "空でないことを検査する",
    "各要素が有限かつ非負かを検査する",
    "合計が1の許容誤差内かを検査する"
  ],
  "引数": {
    "probs": "検査する分布",
    "name": "失敗理由に載せる名前"
  },
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "不正な分布の時は std::invalid_argument"
  ]
} */
void require_probability_vector(const std::vector<double>& probs, const char* name) {
    if (probs.empty())
        throw std::invalid_argument(std::string(name) + " must not be empty");
    double total = 0.0;
    for (const double p : probs) {
        if (!std::isfinite(p) || p < 0.0)
            throw std::invalid_argument(std::string(name) + " must hold finite non-negative values");
        total += p;
    }
    if (std::fabs(total - 1.0) > kSumTolerance)
        throw std::invalid_argument(std::string(name) + " must sum to 1");
}

} // namespace

std::vector<double> mix_policies(const std::vector<double>& best_response, const std::vector<double>& average_policy,
                                 const double eta) {
    if (!std::isfinite(eta) || eta < 0.0 || eta > 1.0)
        throw std::invalid_argument("eta must be in [0, 1]");
    require_probability_vector(best_response, "best_response");
    require_probability_vector(average_policy, "average_policy");
    if (best_response.size() != average_policy.size())
        throw std::invalid_argument("policy sizes differ");

    std::vector<double> mixed(best_response.size());
    for (std::size_t i = 0; i < mixed.size(); ++i)
        mixed[i] = eta * best_response[i] + (1.0 - eta) * average_policy[i];
    return mixed;
}

BehaviorSource choose_behavior_source(const double eta, const double uniform_draw) {
    if (!std::isfinite(eta) || eta < 0.0 || eta > 1.0)
        throw std::invalid_argument("eta must be in [0, 1]");
    if (!std::isfinite(uniform_draw) || uniform_draw < 0.0 || uniform_draw >= 1.0)
        throw std::invalid_argument("uniform_draw must be in [0, 1)");
    return uniform_draw < eta ? BehaviorSource::kBestResponse : BehaviorSource::kAverage;
}

} /* namespace kadoka::nfsp */
