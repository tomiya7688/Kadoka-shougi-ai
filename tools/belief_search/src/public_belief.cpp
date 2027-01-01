#include "kadoka/belief_search/public_belief.hpp"

#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <unordered_set>
#include <utility>

namespace kadoka::belief_search {

namespace {

/* {
  "責務": "require_finite_non_negative: 重みが有限かつ0以上かを確かめる",
  "処理": ["1: 有限かを確かめる", "2: 0以上かを確かめる"],
  "引数": {"weight": "検査する重み"},
  "戻り値": {},
  "エラー": "非有限または負なら invalid_argument"
} */
void require_finite_non_negative(const double weight) {
    if (!std::isfinite(weight) || weight < 0.0)
        throw std::invalid_argument("重みは0以上の有限値でなければなりません");
}

} // namespace

/* {
  "責務": "PublicBelief: 公開情報と候補の一覧から信念を作る",
  "処理": ["1: 公開情報が空でないかを確かめる", "2: 候補の形と重みを検証する", "3: 重みの合計で割って正規化する"],
  "引数": {"public_observation": "公開情報のキー", "hypotheses": "秘匿状態と重みの一覧"},
  "副作用": "なし",
  "エラー": "公開情報が空、候補が空、秘匿状態が空や重複、重みが非有限や負、重みの合計が0なら invalid_argument"
} */
PublicBelief::PublicBelief(std::string public_observation, std::vector<Hypothesis> hypotheses)
    : public_observation_(std::move(public_observation)), hypotheses_(std::move(hypotheses)) {
    if (public_observation_.empty())
        throw std::invalid_argument("公開情報は空であってはなりません");
    if (hypotheses_.empty())
        throw std::invalid_argument("候補は1件以上必要です");

    std::unordered_set<std::string> seen;
    double total = 0.0;
    for (const Hypothesis& hypothesis : hypotheses_) {
        if (hypothesis.hidden_state.empty())
            throw std::invalid_argument("秘匿状態のキーは空であってはなりません");
        if (!seen.insert(hypothesis.hidden_state).second)
            throw std::invalid_argument("秘匿状態のキーが重複しています");
        require_finite_non_negative(hypothesis.weight);
        total += hypothesis.weight;
    }
    if (!std::isfinite(total) || total <= 0.0)
        throw std::invalid_argument("重みの合計は正の有限値でなければなりません");

    // 合計で割り、確率の和が1になるようにする。
    for (Hypothesis& hypothesis : hypotheses_)
        hypothesis.weight /= total;
}

/* {
  "責務": "public_observation: この信念が条件とする公開情報を返す",
  "処理": ["1: 保持している公開情報を返す"],
  "引数": {},
  "戻り値": {"public_observation": "公開情報のキー"},
  "副作用": "なし",
  "エラー": "なし"
} */
const std::string& PublicBelief::public_observation() const noexcept {
    return public_observation_;
}

/* {
  "責務": "hypotheses: 正規化済みの候補の一覧を返す",
  "処理": ["1: 保持している候補を読み取り専用の範囲で返す"],
  "引数": {},
  "戻り値": {"hypotheses": "入力順の候補。weight は確率（合計1）"},
  "副作用": "なし",
  "エラー": "なし"
} */
std::span<const Hypothesis> PublicBelief::hypotheses() const noexcept {
    return hypotheses_;
}

/* {
  "責務": "probability_of: 秘匿状態の確率を返す",
  "処理": ["1: 候補を先頭から走査する", "2: 一致するキーの確率を返す", "3: 一致が無ければ0を返す"],
  "引数": {"hidden_state": "秘匿状態のキー"},
  "戻り値": {"probability": "確率（0以上1以下）。信念に無い状態は0"},
  "副作用": "なし",
  "エラー": "なし"
} */
double PublicBelief::probability_of(const std::string_view hidden_state) const {
    for (const Hypothesis& hypothesis : hypotheses_) {
        if (hypothesis.hidden_state == hidden_state)
            return hypothesis.weight;
    }
    return 0.0;
}

/* {
  "責務": "expectation: 候補ごとの値の確率重み付き平均を返す",
  "処理": ["1: 値の数が候補の数と一致するかを確かめる", "2: 値が有限かを確かめる", "3: 確率で重み付けして和を求める"],
  "引数": {"values": "候補の順に並んだ値（有限）"},
  "戻り値": {"expectation": "確率重み付き平均"},
  "副作用": "なし",
  "エラー": "値の数の不一致、または非有限の値は invalid_argument"
} */
double PublicBelief::expectation(const std::span<const double> values) const {
    if (values.size() != hypotheses_.size())
        throw std::invalid_argument("値の数が候補の数と一致しません");

    double sum = 0.0;
    for (std::size_t index = 0; index < values.size(); ++index) {
        if (!std::isfinite(values[index]))
            throw std::invalid_argument("値は有限でなければなりません");
        sum += hypotheses_[index].weight * values[index];
    }
    return sum;
}

/* {
  "責務": "most_likely: 確率が最も大きい候補を返す",
  "処理": ["1: 先頭の候補を初期の最尤として採る", "2: 後続の候補を順に比べ、厳密に大きい時だけ差し替える"],
  "引数": {},
  "戻り値": {"hypothesis": "最尤の候補。同点は先に現れた候補"},
  "副作用": "なし",
  "エラー": "なし（候補は構築時に1件以上と検査済み）"
} */
Hypothesis PublicBelief::most_likely() const {
    Hypothesis best = hypotheses_.front();
    for (std::size_t index = 1; index < hypotheses_.size(); ++index) {
        if (hypotheses_[index].weight > best.weight)
            best = hypotheses_[index];
    }
    return best;
}

/* {
  "責務": "accepts: 手番側の見た情報がこの信念の条件と一致するかを判定する",
  "処理": ["1: 公開情報が一致するかを比べる", "2: 秘匿情報は判定に使わない"],
  "引数": {"view": "手番側の見た情報"},
  "戻り値": {"accepts": "公開情報が一致すれば true"},
  "副作用": "なし",
  "エラー": "なし"
} */
bool PublicBelief::accepts(const PlayerView& view) const noexcept {
    return view.public_observation == public_observation_;
}

} // namespace kadoka::belief_search
