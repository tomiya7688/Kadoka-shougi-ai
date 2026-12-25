#include "kadoka/credit/multi_agent_credit.hpp"

#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <string>

namespace kadoka::credit {

namespace {

/* {
  "責務": "局所判断の生の重み 1 件が有限な非負の値であることを確かめる",
  "処理": ["NaN と無限大を弾く", "負の値を弾く"],
  "引数": {"value": "検査する重み", "index": "局所判断の番号（エラー文に使う）"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不正な値の場合 std::invalid_argument",
  "補足": ["0 は許す"]
} */
void require_non_negative_finite(double value, std::size_t index) {
    // NaN と無限大は重みにできない
    if (!std::isfinite(value)) {
        throw std::invalid_argument("重みは有限な値である必要があります: 番号 " + std::to_string(index));
    }
    // 負の重みは配分の意味を壊すため拒否する
    if (value < 0.0) {
        throw std::invalid_argument("重みは非負である必要があります: 番号 " + std::to_string(index));
    }
}

} // namespace

/* {
  "責務": "順位の差から各席の寄与を求める",
  "処理": ["順位から (人数 - 順位) を求める", "平均を引いて合計 0 の寄与にする"],
  "引数": {"points": "席ごとの最終点数"},
  "戻り値": "席ごとの寄与。合計は 0",
  "副作用": "なし",
  "エラー": "なし",
  "補足": ["同順位の席は同じ寄与になる"]
} */
PlayerCredits rank_difference_credit(const FinalPoints& points) {
    // 順位から (人数 - 順位) を作り、平均を引いて合計 0 にする
    const auto ranks = ranks_from_points(points);
    std::array<double, kPlayerCount> raw{};
    double total = 0.0;
    for (std::size_t seat = 0; seat < kPlayerCount; ++seat) {
        raw[seat] = static_cast<double>(static_cast<int>(kPlayerCount) - ranks[seat]);
        total += raw[seat];
    }
    const double mean = total / static_cast<double>(kPlayerCount);
    PlayerCredits credits{};
    for (std::size_t seat = 0; seat < kPlayerCount; ++seat) {
        credits[seat] = raw[seat] - mean;
    }
    return credits;
}

/* {
  "責務": "席ごとの最終点数から競技順位（同点は同順位）を求める",
  "処理": ["各席について、自分より高い点数の席の数に 1 を足す"],
  "引数": {"points": "席ごとの最終点数"},
  "戻り値": "席ごとの順位（1 から 4）",
  "副作用": "なし",
  "エラー": "なし",
  "補足": ["同点の席は同じ順位になり、次の順位は飛ぶ"]
} */
std::array<int, kPlayerCount> ranks_from_points(const FinalPoints& points) {
    std::array<int, kPlayerCount> ranks{};
    for (std::size_t seat = 0; seat < kPlayerCount; ++seat) {
        int higher = 0;
        for (std::size_t other = 0; other < kPlayerCount; ++other) {
            if (points[other] > points[seat]) {
                ++higher;
            }
        }
        ranks[seat] = higher + 1;
    }
    return ranks;
}

/* {
  "責務": "点数の差から各席の寄与を求める",
  "処理": ["平均点を求める", "各席の点数から平均点を引く"],
  "引数": {"points": "席ごとの最終点数"},
  "戻り値": "席ごとの寄与。合計は 0",
  "副作用": "なし",
  "エラー": "なし",
  "補足": ["平均は小数で表す"]
} */
PlayerCredits score_difference_credit(const FinalPoints& points) {
    // 点数の合計を整数で求め、平均だけを小数にする
    std::int64_t total = 0;
    for (const auto value : points) {
        total += value;
    }
    const double mean = static_cast<double>(total) / static_cast<double>(kPlayerCount);
    PlayerCredits credits{};
    for (std::size_t seat = 0; seat < kPlayerCount; ++seat) {
        credits[seat] = static_cast<double>(points[seat]) - mean;
    }
    return credits;
}

/* {
  "責務": "局所判断の生の重みを、非負で合計 1 の重みへ正規化する",
  "処理": ["空でないことと各値を検査する", "合計が 0 なら一様な重みにする", "合計で割って合計 1 にする"],
  "引数": {"raw": "局所判断ごとの生の重み（非負）"},
  "戻り値": "非負で合計 1 の重み",
  "副作用": "なし",
  "エラー": "空・負の値・NaN・無限大の場合 std::invalid_argument",
  "補足": ["全部 0 の場合は一様（1 / 件数）にする"]
} */
std::vector<double> normalize_weights(std::span<const double> raw) {
    // 空の入力は配分先が無いため拒否する
    if (raw.empty()) {
        throw std::invalid_argument("局所判断が 0 件の席には配分できません");
    }
    double total = 0.0;
    for (std::size_t index = 0; index < raw.size(); ++index) {
        require_non_negative_finite(raw[index], index);
        total += raw[index];
    }
    std::vector<double> weights(raw.size());
    // 合計が 0 の場合は一様にする（Issue #278 で未定のための既定値）
    if (total == 0.0) {
        const double uniform = 1.0 / static_cast<double>(raw.size());
        for (auto& weight : weights) {
            weight = uniform;
        }
        return weights;
    }
    for (std::size_t index = 0; index < raw.size(); ++index) {
        weights[index] = raw[index] / total;
    }
    return weights;
}

/* {
  "責務": "各席の寄与を、その人の局所判断へ正規化した重みで配分する",
  "処理": ["各席の重みを正規化する", "寄与に重みを掛けて局所判断ごとの値を求める"],
  "引数": {"credits": "席ごとの寄与", "raw_weights": "席ごと・局所判断ごとの生の重み"},
  "戻り値": "席ごと・局所判断ごとの配分",
  "副作用": "なし",
  "エラー": "席の局所判断が 0 件、または重みが不正な場合 std::invalid_argument",
  "補足": ["各席の配分の和は、その席の寄与と一致する"]
} */
PlayerDecisionValues allocate_credit(const PlayerCredits& credits, const PlayerDecisionValues& raw_weights) {
    PlayerDecisionValues allocation{};
    for (std::size_t seat = 0; seat < kPlayerCount; ++seat) {
        // 席ごとに重みを正規化し、寄与を掛ける
        const auto weights = normalize_weights(raw_weights[seat]);
        allocation[seat].reserve(weights.size());
        for (const double weight : weights) {
            allocation[seat].push_back(credits[seat] * weight);
        }
    }
    return allocation;
}

/* {
  "責務": "配分の和が寄与の和と一致することを検査する（全体の和と席ごとの和）",
  "処理": ["寄与の和と配分の全体の和の差を確かめる", "席ごとに配分の和と寄与の差を確かめる"],
  "引数": {"credits": "席ごとの寄与", "allocation": "席ごと・局所判断ごとの配分"},
  "戻り値": "なし（不一致なら例外）",
  "副作用": "なし",
  "エラー": "いずれかの差が kSumTolerance を超えた場合 std::invalid_argument",
  "補足": ["寄与の和が 0 であることは credit_game が別に検査する"]
} */
void check_allocation_sum(const PlayerCredits& credits, const PlayerDecisionValues& allocation) {
    double credit_total = 0.0;
    double allocation_total = 0.0;
    for (std::size_t seat = 0; seat < kPlayerCount; ++seat) {
        // 席ごとの配分の和が、その席の寄与と一致することを確かめる
        double seat_sum = 0.0;
        for (const double value : allocation[seat]) {
            seat_sum += value;
        }
        if (std::fabs(seat_sum - credits[seat]) > kSumTolerance) {
            throw std::invalid_argument("席 " + std::to_string(seat) + " の配分の和が寄与と一致しません");
        }
        credit_total += credits[seat];
        allocation_total += seat_sum;
    }
    // 全体の和も一致することを確かめる
    if (std::fabs(allocation_total - credit_total) > kSumTolerance) {
        throw std::invalid_argument("配分の全体の和が寄与の和と一致しません");
    }
}

/* {
  "責務": "1局の最終点数と局所判断の重みから、寄与の計算・配分・和の検査までをまとめて行う",
  "処理": ["方式に応じて寄与を求める", "寄与の和が 0 であることを検査する", "寄与を局所判断へ配分する", "配分の和を検査する"],
  "引数": {"points": "席ごとの最終点数", "raw_weights": "席ごと・局所判断ごとの生の重み", "method": "寄与の求め方"},
  "戻り値": "寄与と配分をまとめた GameCreditResult",
  "副作用": "なし",
  "エラー": "重みが不正な場合、または検査が失敗した場合 std::invalid_argument",
  "補足": ["どちらの方式も寄与の和は 0 になる"]
} */
GameCreditResult credit_game(const FinalPoints& points, const PlayerDecisionValues& raw_weights, CreditMethod method) {
    GameCreditResult result{};
    result.credits =
        method == CreditMethod::rank_difference ? rank_difference_credit(points) : score_difference_credit(points);
    // 寄与の和が 0 であることを確かめる
    double credit_total = 0.0;
    for (const double credit : result.credits) {
        credit_total += credit;
    }
    if (std::fabs(credit_total) > kSumTolerance) {
        throw std::invalid_argument("寄与の和が 0 になりません");
    }
    result.allocation = allocate_credit(result.credits, raw_weights);
    check_allocation_sum(result.credits, result.allocation);
    return result;
}

} // namespace kadoka::credit
