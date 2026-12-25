#include "kadoka/melancholy/hypothesis.hpp"

#include <algorithm>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace kadoka::melancholy {

namespace {

/*
{
  "責務": { "probability_ok": "確率値が (0,1) の開区間にあるかを判定する" },
  "引数": { "value": "判定する値" },
  "戻り値": { "ok": "開区間にあれば true" }
}
*/
bool probability_ok(double value) {
    return value > 0.0 && value < 1.0;
}

/*
{
  "責務": { "same_proposition": "2つの仮説（#418）が同じ命題（種類・主張・範囲の完全一致）かを判定する" },
  "引数": { "lhs": "比較する一方", "rhs": "比較するもう一方" },
  "戻り値": { "same": "種類・主張・範囲がすべて一致すれば true" }
}
*/
bool same_proposition(const Hypothesis& lhs, const Hypothesis& rhs) {
    return lhs.type == rhs.type && lhs.claim == rhs.claim && lhs.scope == rhs.scope;
}

} /* namespace */

/*
{
  "責務": { "validate": "仮説（#418）が予測・反証条件・主張などの必須項目を満たすかを検査する" },
  "引数": { "h": "検査する仮説（#418）" },
  "戻り値": { "error": "最初に見つかった不備。不備が無ければ None" }
}
*/
ValidationError validate(const Hypothesis& h) {
    if (h.claim.empty()) {
        return ValidationError::EmptyClaim;
    }
    if (h.scope.empty()) {
        return ValidationError::EmptyScope;
    }
    if (h.predictions.empty()) {
        return ValidationError::NoPrediction;
    }
    for (const Prediction& prediction : h.predictions) {
        if (prediction.observation.empty()) {
            return ValidationError::EmptyObservation;
        }
    }
    if (h.falsifiers.empty()) {
        return ValidationError::NoFalsifier;
    }
    if (!probability_ok(h.prior) || !probability_ok(h.confidence)) {
        return ValidationError::ProbabilityOutOfRange;
    }
    return ValidationError::None;
}

/*
{
  "責務": { "is_live": "状態が容量に数えられる生存状態かを返す" },
  "引数": { "status": "判定する状態" },
  "戻り値": { "live": "Falsified と Revised 以外なら true" }
}
*/
bool is_live(HypothesisStatus status) {
    return status != HypothesisStatus::Falsified && status != HypothesisStatus::Revised;
}

/*
{
  "責務": { "HypothesisSet::HypothesisSet": "容量を検査して空の仮説（#418）集合を作る" },
  "引数": { "capacity": "生存仮説（#418）の上限 K" },
  "エラー": { "std::invalid_argument": "capacity が 0 または kMaxCapacity を超える" }
}
*/
HypothesisSet::HypothesisSet(std::size_t capacity) : capacity_(capacity) {
    if (capacity == 0 || capacity > kMaxCapacity) {
        throw std::invalid_argument("仮説集合の容量は1以上 kMaxCapacity 以下である必要があります（#418）");
    }
}

/*
{
  "責務": { "HypothesisSet::add": "仮説（#418）を検査して集合へ追加し、採番した識別子を返す" },
  "処理": [
    "validate で必須項目を検査する",
    "状態が生存状態でなければ Invalid",
    "同じ命題で反証済みがあれば RefusedFalsified",
    "同じ命題で生存仮説（#418）があれば DuplicateActive",
    "生存仮説（#418）数が容量に達していれば BudgetFull",
    "通ったら識別子を採番して追加する"
  ],
  "引数": { "h": "追加する仮説（#418）。id・parent は呼び出し側の値を無視する" },
  "戻り値": { "outcome": "結果と識別子" },
  "副作用": ["集合の内容と採番カウンタを変える"]
}
*/
AddOutcome HypothesisSet::add(Hypothesis h) {
    if (validate(h) != ValidationError::None || !is_live(h.status)) {
        return {AddResult::Invalid, 0};
    }
    for (const Hypothesis& existing : entries_) {
        if (!same_proposition(existing, h)) {
            continue;
        }
        if (existing.status == HypothesisStatus::Falsified) {
            return {AddResult::RefusedFalsified, existing.id};
        }
        if (is_live(existing.status)) {
            return {AddResult::DuplicateActive, existing.id};
        }
    }
    if (live_count() >= capacity_) {
        return {AddResult::BudgetFull, 0};
    }
    h.id = next_id_++;
    h.parent.reset();
    h.revision_generation = 0;
    entries_.push_back(std::move(h));
    return {AddResult::Added, entries_.back().id};
}

/*
{
  "責務": { "HypothesisSet::revise": "反証された、または生存する仮説（#418）の条件を狭めた後継仮説を追加する（H から H' へ）" },
  "処理": [
    "親が存在し、Revised でないことを確かめる",
    "narrowed を validate で検査する",
    "親が生存していれば、親が抜けた後の容量を検査する",
    "親を Revised にし、子を親の世代+1・Active で追加する"
  ],
  "引数": {
    "parent_id": "改訂元の識別子",
    "narrowed": "条件を狭めた後継の内容"
  },
  "戻り値": { "outcome": "Added なら子の識別子。失敗時は理由" },
  "副作用": ["親の状態を Revised に変え、子を追加する"]
}
*/
AddOutcome HypothesisSet::revise(std::uint32_t parent_id, Hypothesis narrowed) {
    auto parent_it =
        std::find_if(entries_.begin(), entries_.end(), [parent_id](const Hypothesis& h) { return h.id == parent_id; });
    if (parent_it == entries_.end() || parent_it->status == HypothesisStatus::Revised) {
        return {AddResult::Invalid, 0};
    }
    if (validate(narrowed) != ValidationError::None) {
        return {AddResult::Invalid, 0};
    }
    const bool parent_was_live = is_live(parent_it->status);
    const std::size_t live_after_parent = live_count() - (parent_was_live ? 1 : 0);
    if (live_after_parent >= capacity_) {
        return {AddResult::BudgetFull, 0};
    }
    const std::uint32_t child_id = next_id_++;
    Hypothesis child = std::move(narrowed);
    child.id = child_id;
    child.type = parent_it->type;
    child.parent = parent_id;
    child.revision_generation = parent_it->revision_generation + 1;
    child.created_at_ply = parent_it->created_at_ply;
    child.status = HypothesisStatus::Active;
    parent_it->status = HypothesisStatus::Revised;
    entries_.push_back(std::move(child));
    return {AddResult::Added, child_id};
}

/*
{
  "責務": { "HypothesisSet::mark_prediction_tested": "予測を検査済みにする" },
  "引数": { "id": "仮説（#418）の識別子", "prediction_id": "予測の識別子" },
  "戻り値": { "ok": "仮説（#418）と予測が見つかれば true" },
  "副作用": ["予測の tested を true にする"]
}
*/
bool HypothesisSet::mark_prediction_tested(std::uint32_t id, const std::string& prediction_id) {
    for (Hypothesis& h : entries_) {
        if (h.id != id) {
            continue;
        }
        for (Prediction& prediction : h.predictions) {
            if (prediction.id == prediction_id) {
                prediction.tested = true;
                return true;
            }
        }
        return false;
    }
    return false;
}

/*
{
  "責務": { "HypothesisSet::mark_falsified": "予測が外れた反例として仮説（#418）を反証済みにする。仮説は削除しない" },
  "処理": ["予測を tested かつ failed にし、仮説（#418）の状態を Falsified にする"],
  "引数": { "id": "仮説（#418）の識別子", "prediction_id": "反例になった予測の識別子" },
  "戻り値": { "ok": "仮説（#418）と予測が見つかり、未反証だった時に true" },
  "副作用": ["予測と仮説（#418）の状態を変える"]
}
*/
bool HypothesisSet::mark_falsified(std::uint32_t id, const std::string& prediction_id) {
    for (Hypothesis& h : entries_) {
        if (h.id != id) {
            continue;
        }
        if (h.status == HypothesisStatus::Falsified || h.status == HypothesisStatus::Revised) {
            return false;
        }
        for (Prediction& prediction : h.predictions) {
            if (prediction.id == prediction_id) {
                prediction.tested = true;
                prediction.failed = true;
                h.status = HypothesisStatus::Falsified;
                return true;
            }
        }
        return false;
    }
    return false;
}

/*
{
  "責務": { "HypothesisSet::set_status": "生存状態の間で状態を変える" },
  "引数": { "id": "仮説（#418）の識別子", "status": "新しい状態（Falsified と Revised は不可）" },
  "戻り値": { "ok": "変更できた時に true" },
  "副作用": ["仮説（#418）の状態を変える"]
}
*/
bool HypothesisSet::set_status(std::uint32_t id, HypothesisStatus status) {
    if (!is_live(status)) {
        return false;
    }
    for (Hypothesis& h : entries_) {
        if (h.id == id) {
            if (!is_live(h.status)) {
                return false;
            }
            h.status = status;
            return true;
        }
    }
    return false;
}

/*
{
  "責務": { "HypothesisSet::set_confidence": "仮説（#418）の現在の信念を更新する" },
  "引数": { "id": "仮説（#418）の識別子", "confidence": "(0,1) の開区間の新しい信念" },
  "戻り値": { "ok": "仮説（#418）が見つかった時に true" },
  "エラー": { "std::invalid_argument": "confidence が (0,1) の開区間に無い" },
  "副作用": ["仮説（#418）の confidence を変える"]
}
*/
bool HypothesisSet::set_confidence(std::uint32_t id, double confidence) {
    if (!probability_ok(confidence)) {
        throw std::invalid_argument("信念は (0,1) の開区間である必要があります（#418）");
    }
    for (Hypothesis& h : entries_) {
        if (h.id == id) {
            h.confidence = confidence;
            return true;
        }
    }
    return false;
}

/*
{
  "責務": { "HypothesisSet::find": "識別子で仮説（#418）を探す" },
  "引数": { "id": "探す仮説（#418）の識別子" },
  "戻り値": { "hypothesis": "見つかった仮説（#418）へのポインタ。無ければ nullptr" }
}
*/
const Hypothesis* HypothesisSet::find(std::uint32_t id) const {
    for (const Hypothesis& h : entries_) {
        if (h.id == id) {
            return &h;
        }
    }
    return nullptr;
}

/*
{
  "責務": { "HypothesisSet::entries": "追加された順の全仮説（#418）を読み取り専用で返す" },
  "戻り値": { "entries": "仮説（#418）の列への参照" }
}
*/
const std::vector<Hypothesis>& HypothesisSet::entries() const {
    return entries_;
}

/*
{
  "責務": { "HypothesisSet::live_count": "容量に数えられる生存仮説（#418）の数を返す" },
  "戻り値": { "count": "is_live が true の仮説（#418）の数" }
}
*/
std::size_t HypothesisSet::live_count() const {
    return static_cast<std::size_t>(
        std::count_if(entries_.begin(), entries_.end(), [](const Hypothesis& h) { return is_live(h.status); }));
}

/*
{
  "責務": { "HypothesisSet::capacity": "生存仮説（#418）の上限 K を返す" },
  "戻り値": { "capacity": "容量" }
}
*/
std::size_t HypothesisSet::capacity() const {
    return capacity_;
}

/*
{
  "責務": { "allocate_falsification_budget": "総検査数を生存仮説（#418）へ配分し、最有力仮説に重みを多く与える" },
  "処理": [
    "生存仮説（#418）の中で信念が最大のものを最有力とする。同点は先に追加された方",
    "重みは最有力だけ leader_weight、他は1",
    "最大剰余法で整数の検査数に割り当てる。同じ剰余は先の仮説（#418）を優先する"
  ],
  "引数": {
    "set": "仮説（#418）集合",
    "total_tests": "配分する検査数の総数",
    "config": "配分の設定"
  },
  "戻り値": { "quotas": "生存仮説（#418）の順の割り当て。合計は生存仮説があれば total_tests に一致する" },
  "エラー": { "std::invalid_argument": "leader_weight が 1 未満" }
}
*/
std::vector<FalsificationQuota> allocate_falsification_budget(const HypothesisSet& set, std::size_t total_tests,
                                                              const FalsificationConfig& config) {
    if (config.leader_weight < 1.0) {
        throw std::invalid_argument("leader_weight は1以上である必要があります（#418）");
    }
    std::vector<const Hypothesis*> live;
    for (const Hypothesis& h : set.entries()) {
        if (is_live(h.status)) {
            live.push_back(&h);
        }
    }
    if (live.empty()) {
        return {};
    }
    std::size_t leader = 0;
    for (std::size_t i = 1; i < live.size(); ++i) {
        if (live[i]->confidence > live[leader]->confidence) {
            leader = i;
        }
    }
    std::vector<double> weights(live.size(), 1.0);
    weights[leader] = config.leader_weight;
    const double total_weight = std::accumulate(weights.begin(), weights.end(), 0.0);

    std::vector<std::size_t> tests(live.size(), 0);
    std::vector<double> remainders(live.size(), 0.0);
    std::size_t assigned = 0;
    for (std::size_t i = 0; i < live.size(); ++i) {
        const double ideal = static_cast<double>(total_tests) * weights[i] / total_weight;
        tests[i] = static_cast<std::size_t>(ideal);
        remainders[i] = ideal - static_cast<double>(tests[i]);
        assigned += tests[i];
    }
    std::vector<std::size_t> order(live.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(),
                     [&remainders](std::size_t lhs, std::size_t rhs) { return remainders[lhs] > remainders[rhs]; });
    for (std::size_t k = 0; assigned < total_tests; ++k, ++assigned) {
        ++tests[order[k % order.size()]];
    }

    std::vector<FalsificationQuota> quotas;
    quotas.reserve(live.size());
    for (std::size_t i = 0; i < live.size(); ++i) {
        quotas.push_back({live[i]->id, tests[i]});
    }
    return quotas;
}

/*
{
  "責務": { "hypothesis_debt": "検査されていない予測を持つ生存仮説（#418）の数を返す" },
  "引数": { "set": "仮説（#418）集合" },
  "戻り値": { "debt": "is_live が true で、未検査の予測が1つ以上ある仮説（#418）の数" }
}
*/
std::size_t hypothesis_debt(const HypothesisSet& set) {
    std::size_t debt = 0;
    for (const Hypothesis& h : set.entries()) {
        if (!is_live(h.status)) {
            continue;
        }
        const bool untested =
            std::any_of(h.predictions.begin(), h.predictions.end(), [](const Prediction& p) { return !p.tested; });
        if (untested) {
            ++debt;
        }
    }
    return debt;
}

} /* namespace kadoka::melancholy */
