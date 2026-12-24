#include "kadoka/adversarial/adversarial_position.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace kadoka::adversarial {
namespace {

/* {
  "責務": {"require_id": "局面の識別子が空でないことを確認する"},
  "処理": ["空文字列なら拒否する"],
  "引数": {"position_id": "検査する識別子"},
  "戻り値": {},
  "エラー": {"invalid_argument": "識別子が空の場合"}
} */
void require_id(const std::string_view position_id) {
    if (position_id.empty())
        throw std::invalid_argument("position_id must not be empty");
}

/* {
  "責務": {"require_finite_loss": "損失が有限値であることを確認する"},
  "処理": ["非有限値（NaN・無限大）なら拒否する"],
  "引数": {"loss": "検査する損失"},
  "戻り値": {},
  "エラー": {"invalid_argument": "損失が非有限の場合"}
} */
void require_finite_loss(const double loss) {
    if (!std::isfinite(loss))
        throw std::invalid_argument("loss must be finite");
}

/* {
  "責務": {"check_candidates": "候補局面の識別子・損失を検査し、識別子が重複しないことを確認する"},
  "処理": ["各候補の識別子が空でないか検査する", "損失が有限か検査する", "識別子の重複を拒否する"],
  "引数": {"candidates": "検査する候補局面の一覧"},
  "戻り値": {},
  "副作用": {},
  "エラー": {"invalid_argument": "識別子が空・重複、または損失が非有限の場合"}
} */
void check_candidates(const std::span<const CandidatePosition> candidates) {
    std::set<std::string_view> seen;
    for (const auto& candidate : candidates) {
        require_id(candidate.position_id);
        require_finite_loss(candidate.loss);
        if (!seen.insert(candidate.position_id).second)
            throw std::invalid_argument("duplicate position_id: " + candidate.position_id);
    }
}

} // namespace

/* {
  "責務": {"aggregate_losses": "同じ識別子の損失観測を平均し、候補局面の一覧にする"},
  "処理": ["各観測を検査し、識別子ごとに合計と件数を集める", "識別子の昇順に平均を求める", "平均が有限か検査する"],
  "引数": {"samples": "損失の観測値の一覧"},
  "戻り値": {"candidates": "識別子の昇順に並んだ平均損失の一覧"},
  "副作用": {},
  "エラー": {"invalid_argument": "識別子が空、損失が非有限、または平均が非有限になる場合"}
} */
std::vector<CandidatePosition> aggregate_losses(const std::span<const LossSample> samples) {
    // 1: 観測を検査し、識別子ごとに損失の合計と件数を集める（std::map は識別子の昇順になる）
    std::map<std::string, std::pair<double, std::size_t>> totals;
    for (const auto& sample : samples) {
        require_id(sample.position_id);
        require_finite_loss(sample.loss);
        auto& [sum, count] = totals[sample.position_id];
        sum += sample.loss;
        count += 1;
    }

    // 2: 識別子の順に算術平均を求める。合計が溢れた場合も平均の有限性で拒否する
    std::vector<CandidatePosition> candidates;
    candidates.reserve(totals.size());
    for (const auto& [position_id, total] : totals) {
        const auto& [sum, count] = total;
        const double mean = sum / static_cast<double>(count);
        if (!std::isfinite(mean))
            throw std::invalid_argument("aggregated loss must be finite");
        candidates.push_back(CandidatePosition{position_id, mean});
    }
    return candidates;
}

/* {
  "責務": {"rank_candidates": "候補局面を損失の大きい順に並べる"},
  "処理": ["識別子・損失・識別子の一意性を検査する", "損失の降順に並べる", "同点は識別子の昇順にする"],
  "引数": {"candidates": "候補局面の一覧"},
  "戻り値": {"ranked": "損失の降順、同点は識別子の昇順に並んだ一覧"},
  "副作用": {},
  "エラー": {"invalid_argument": "識別子が空・重複、または損失が非有限の場合"}
} */
std::vector<CandidatePosition> rank_candidates(const std::span<const CandidatePosition> candidates) {
    // 1: 入力を検査する。同点の順序を識別子で決めるため、識別子の重複は拒否する
    check_candidates(candidates);

    // 2: 損失の大きい順、同点は識別子の昇順に並べる。損失は有限なので比較は全順序になる
    std::vector<CandidatePosition> ranked(candidates.begin(), candidates.end());
    std::sort(ranked.begin(), ranked.end(), [](const CandidatePosition& a, const CandidatePosition& b) {
        if (a.loss != b.loss)
            return a.loss > b.loss;
        return a.position_id < b.position_id;
    });
    return ranked;
}

/* {
  "責務": {"select_top_k": "損失の大きい候補局面を上位k件選ぶ"},
  "処理": ["kが0より大きいか検査する", "rank_candidates で順位付けする", "先頭min(k, 件数)件を残す", "選んだ局面の一意性と有限性を検査する"],
  "引数": {"candidates": "候補局面の一覧", "k": "選ぶ件数（1以上）"},
  "戻り値": {"selected": "損失の降順、同点は識別子の昇順に並んだ上位k件（候補がk未満なら全件）"},
  "副作用": {},
  "エラー": {"invalid_argument": "kが0、候補の識別子が空・重複、または損失が非有限の場合"}
} */
std::vector<CandidatePosition> select_top_k(const std::span<const CandidatePosition> candidates, const std::size_t k) {
    // 1: kは1以上でなければならない
    if (k == 0)
        throw std::invalid_argument("k must be greater than 0");

    // 2: 順位付けして上位k件を残す。候補がk件未満なら全件になる
    auto selected = rank_candidates(candidates);
    if (selected.size() > k)
        selected.resize(k);

    // 3: 選んだ局面の識別子の重複と損失の有限性を、返す前に検査する
    check_candidates(selected);
    return selected;
}

/* {
  "責務": {"decide_hard_dataset_admission": "生成局面を硬いデータセットへ入れてよいかを、検証結果から判定する"},
  "処理": ["識別子が空でないか検査する", "到達可能・合法・妥当の順に真か確かめ、偽なら不採用の理由を返す", "再評価の評価元が none なら不採用の理由を返す", "すべて満たせば採用する"],
  "引数": {"verdict": "生成局面の検証結果"},
  "戻り値": {"decision": "採用可否と理由"},
  "副作用": {},
  "エラー": {"invalid_argument": "識別子が空の場合"}
} */
AdmissionDecision decide_hard_dataset_admission(const GenerationVerdict& verdict) {
    // 1: 識別子が空の局面は採用の判定対象にしない
    require_id(verdict.position_id);

    // 2: 到達可能・合法・妥当の順に確かめ、最初に満たさない条件を理由にする
    if (!verdict.reachable)
        return AdmissionDecision{false, "not reachable"};
    if (!verdict.legal)
        return AdmissionDecision{false, "not legal"};
    if (!verdict.realistic)
        return AdmissionDecision{false, "not realistic"};

    // 3: 探索または強いアンサンブルによる再評価がなければ採用しない
    if (verdict.relabel == RelabelSource::none)
        return AdmissionDecision{false, "not relabeled"};

    return AdmissionDecision{true, "admitted"};
}

/* {
  "責務": {"summarize_admissions": "採用判定の結果の一覧を、採用件数と理由ごとの不採用件数に集計する"},
  "処理": ["各判定を順に見る", "採用なら採用件数を増やす", "不採用なら不採用件数と理由ごとの件数を増やす"],
  "引数": {"decisions": "採用判定の結果の一覧（順不同可）"},
  "戻り値": {"summary": "採用件数・不採用件数・理由ごとの不採用件数"},
  "副作用": {},
  "エラー": {},
  "補足": {"空の一覧": "判定が無い場合は全ての件数を0にした集計を返す。判定の順序は集計結果に影響しない"}
} */
AdmissionSummary summarize_admissions(const std::span<const AdmissionDecision> decisions) {
    // 1: 採用と不採用を分けて数える。不採用の理由は文字列の昇順に並ぶ map で数える
    AdmissionSummary summary;
    for (const auto& decision : decisions) {
        if (decision.admitted) {
            ++summary.admitted;
            continue;
        }
        ++summary.rejected;
        ++summary.rejected_by_reason[decision.reason];
    }

    // 2: 集計結果を返す
    return summary;
}

} // namespace kadoka::adversarial
