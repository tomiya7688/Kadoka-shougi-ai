#include "kadoka/formula_search/champion_registry.hpp"

#include <stdexcept>
#include <utility>

namespace kadoka::formula_search {

/* {
  "責務": "候補のIDと manifest の記録が空でないことを確かめる",
  "処理": ["formula_id と manifest_id のどちらかが空なら例外を送出する"],
  "引数": {"entry": "検査する記録"},
  "戻り値": {},
  "副作用": {},
  "エラー": {"std::invalid_argument": "formula_id または manifest_id が空のとき"}
} */
namespace {
void require_complete(const ChampionEntry& entry) {
    if (entry.formula_id.empty() || entry.manifest_id.empty())
        throw std::invalid_argument("Champion の formula_id と manifest_id は空にできません");
}
} // namespace

/* {
  "責務": "初期Championを登録する",
  "処理": ["formula_id と manifest_id が空でないことを確かめて保存する"],
  "引数": {"initial": "初期Champion"},
  "戻り値": {},
  "副作用": {},
  "エラー": {"std::invalid_argument": "formula_id または manifest_id が空のとき"}
} */
ChampionRegistry::ChampionRegistry(ChampionEntry initial) : current_(std::move(initial)) {
    require_complete(current_);
}

/* {
  "責務": "現在のChampionを返す",
  "処理": ["現在値への参照を返す"],
  "引数": {},
  "戻り値": "現在のChampion",
  "副作用": {},
  "エラー": {}
} */
const ChampionEntry& ChampionRegistry::current() const {
    return current_;
}

/* {
  "責務": "rollback 可能な履歴の件数を返す",
  "処理": ["履歴の件数を返す"],
  "引数": {},
  "戻り値": "履歴の件数",
  "副作用": {},
  "エラー": {}
} */
std::size_t ChampionRegistry::history_size() const {
    return history_.size();
}

/* {
  "責務": "根拠が条件を満たす場合にだけ、候補をChampionへ昇格させる",
  "処理": [
    "候補の formula_id と manifest_id が空でないことを確かめる",
    "evidence_from_holdout が false なら昇格しない",
    "組数が min_pairs 未満、または信頼区間の下限が min_ci_low 以下なら昇格しない",
    "条件を満たせば現在のChampionを履歴へ積み、候補を現在値にする"
  ],
  "引数": {
    "candidate": "昇格させる式",
    "evidence": "holdout 上の paired 集計",
    "evidence_from_holdout": "根拠が最終評価用 holdout 上で得られたか",
    "gate": "事前に固定した昇格条件"
  },
  "戻り値": "昇格したら true、しなければ false（現在値は変えない）",
  "副作用": "昇格時に履歴を変更する",
  "エラー": {"std::invalid_argument": "候補の formula_id または manifest_id が空のとき"}
} */
bool ChampionRegistry::promote(ChampionEntry candidate, const PairedSummary& evidence, const bool evidence_from_holdout,
                               const PromotionGate& gate) {
    require_complete(candidate);
    if (!evidence_from_holdout)
        return false;
    if (evidence.pairs < gate.min_pairs)
        return false;
    if (!(evidence.ci_low > gate.min_ci_low))
        return false;

    history_.push_back(std::move(current_));
    current_ = std::move(candidate);
    return true;
}

/* {
  "責務": "直前のChampionへ戻す",
  "処理": ["履歴が空なら何もしない。空でなければ末尾を現在値へ戻し、履歴から外す"],
  "引数": {},
  "戻り値": "戻せたら true、履歴が無ければ false",
  "副作用": "現在値と履歴を変更する",
  "エラー": {}
} */
bool ChampionRegistry::rollback() {
    if (history_.empty())
        return false;
    current_ = std::move(history_.back());
    history_.pop_back();
    return true;
}

} // namespace kadoka::formula_search
