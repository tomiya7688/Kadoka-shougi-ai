#include "kadoka/information_gain/information_gain.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace kadoka::information_gain {
namespace {

/* {
  "責務": "[require_finite: 値が有限であることを確かめる]",
  "処理": "[1: 有限でなければ invalid_argument を投げる]",
  "引数": "[value: 確かめる値] [message: 失敗時の理由]",
  "戻り値": "[なし]"
} */
void require_finite(const double value, const char* message) {
    if (!std::isfinite(value))
        throw std::invalid_argument(message);
}

/* {
  "責務": "[require_nonnegative_finite: 値が0以上の有限値であることを確かめる]",
  "処理": "[1: 有限かつ0以上でなければ invalid_argument を投げる]",
  "引数": "[value: 確かめる値] [message: 失敗時の理由]",
  "戻り値": "[なし]"
} */
void require_nonnegative_finite(const double value, const char* message) {
    if (!std::isfinite(value) || value < 0.0)
        throw std::invalid_argument(message);
}

/* {
  "責務": "[require_policy: 想定訪問数と重みが使える値かを確かめる]",
  "処理": [
    "1: prior_visits が有限かつ0より大きいことを確かめる",
    "2: 評価値と情報価値の重みが0以上の有限値であることを確かめる"
  ],
  "引数": "[policy: 確かめる設定]",
  "戻り値": "[なし]",
  "エラー": "[範囲外なら invalid_argument]"
} */
void require_policy(const InformationGainPolicy& policy) {
    if (!std::isfinite(policy.prior_visits) || policy.prior_visits <= 0.0)
        throw std::invalid_argument("prior_visits must be finite and greater than 0");
    require_nonnegative_finite(policy.evaluation_weight, "evaluation_weight must be finite and non-negative");
    require_nonnegative_finite(policy.information_weight, "information_weight must be finite and non-negative");
}

/* {
  "責務": "[require_branch: 1つの枝の値が使える範囲かを確かめる]",
  "処理": [
    "1: 評価値が有限であることを確かめる",
    "2: ばらつきが0以上の有限値であることを確かめる"
  ],
  "引数": "[branch: 確かめる枝]",
  "戻り値": "[なし]",
  "エラー": "[範囲外なら invalid_argument]"
} */
void require_branch(const BranchEstimate& branch) {
    require_finite(branch.evaluation, "evaluation must be finite");
    require_nonnegative_finite(branch.stddev, "stddev must be finite and non-negative");
}

} // namespace

/* {
  "責務": "[information_value: 枝を1回調べたときに減る不確かさ（標準誤差）の量を返す]",
  "処理": [
    "1: 設定と枝の値を検証する",
    "2: 現在の標準誤差 stddev / sqrt(visits + prior_visits) と、1回後の値を求める",
    "3: 差を求め、浮動小数点の誤差で負になった場合は0にする"
  ],
  "引数": "[branch: 評価値・ばらつき・訪問回数] [prior_visits: 事前の想定訪問数（有限かつ0より大きい）]",
  "戻り値": "[information: 不確かさの減少量（0以上の有限値）]",
  "エラー": "[prior_visits が0以下または非有限、stddev が負または非有限なら invalid_argument]",
  "副作用": "[引数を変更しない]",
  "補足": "[訪問回数が増えるほど減少量は小さくなる。評価値には依存しない]"
} */
double information_value(const BranchEstimate& branch, const double prior_visits) {
    if (!std::isfinite(prior_visits) || prior_visits <= 0.0)
        throw std::invalid_argument("prior_visits must be finite and greater than 0");
    require_nonnegative_finite(branch.stddev, "stddev must be finite and non-negative");

    const double visits = static_cast<double>(branch.visits);
    // 現在の標準誤差と、もう1回調べた後の標準誤差を求める。
    const double now = branch.stddev / std::sqrt(visits + prior_visits);
    const double next = branch.stddev / std::sqrt(visits + 1.0 + prior_visits);
    return std::max(0.0, now - next);
}

/* {
  "責務": "[score_branches: 各枝の情報価値と重み付き和の得点を、入力順に求める]",
  "処理": [
    "1: 設定と全枝の値を検証する",
    "2: 各枝の情報価値を information_value で求める",
    "3: evaluation_weight * 評価値 + information_weight * 情報価値 を得点として求め、有限でなければ overflow_error にする"
  ],
  "引数": "[branches: 探索枝の一覧] [policy: 事前想定と重み]",
  "戻り値": "[scores: 入力と同じ順の得点一覧。空入力なら空]",
  "エラー": "[設定や枝の値が不正なら invalid_argument] [得点が非有限になる場合は overflow_error]",
  "副作用": "[入力を変更しない]",
  "補足": "[評価値と情報価値は同じ評価値の単位で比べるため、正規化はしない]"
} */
std::vector<BranchScore> score_branches(std::span<const BranchEstimate> branches, const InformationGainPolicy& policy) {
    require_policy(policy);
    for (const BranchEstimate& branch : branches)
        require_branch(branch);

    std::vector<BranchScore> scores;
    scores.reserve(branches.size());
    for (const BranchEstimate& branch : branches) {
        BranchScore item;
        item.information = information_value(branch, policy.prior_visits);
        item.score = policy.evaluation_weight * branch.evaluation + policy.information_weight * item.information;
        if (!std::isfinite(item.score))
            throw std::overflow_error("score must be finite");
        scores.push_back(item);
    }
    return scores;
}

/* {
  "責務": "[select_branch: 評価値と情報価値の重み付き和が最大の枝の添字を返す]",
  "処理": [
    "1: 枝が空なら invalid_argument にする",
    "2: score_branches で全枝の得点を求める",
    "3: 添字の小さい順に走査し、厳密に大きい得点だけで置き換える",
    "4: 同点は先に出た（枝番号の小さい）添字のまま残す"
  ],
  "引数": "[branches: 探索枝の一覧（1つ以上）] [policy: 事前想定と重み]",
  "戻り値": "[index: 選ばれた枝の添字]",
  "エラー": "[枝が空なら invalid_argument] [その他の不正値は score_branches と同じ]",
  "副作用": "[入力を変更しない]",
  "補足": "[探索木への接続（子選択戦略としての利用）は未実装（依存: Core / 探索）。#285 の後続作業で行う]"
} */
std::size_t select_branch(std::span<const BranchEstimate> branches, const InformationGainPolicy& policy) {
    if (branches.empty())
        throw std::invalid_argument("branches must not be empty");

    const std::vector<BranchScore> scores = score_branches(branches, policy);
    std::size_t best = 0;
    for (std::size_t i = 1; i < scores.size(); ++i) {
        if (scores[i].score > scores[best].score)
            best = i;
    }
    return best;
}

} // namespace kadoka::information_gain
