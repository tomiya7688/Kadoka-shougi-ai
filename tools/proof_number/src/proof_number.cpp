#include "kadoka/proof_number/proof_number.hpp"

#include <algorithm>
#include <stdexcept>

namespace kadoka::proof_number {

/* {"責務": "saturating_add: 2つの値を加算し、kInfinity で飽和させる", "処理": ["1: 64bit で加算する", "2: kInfinity を超えた場合は kInfinity に丸める"], "引数": {"a": "加算する値", "b": "加算する値"}, "戻り値": {"sum": "飽和加算の結果（kInfinity 以下）"}, "副作用": "なし", "エラー": "なし"} */
std::uint32_t saturating_add(std::uint32_t a, std::uint32_t b) {
    // 32bit の和が溢れないよう 64bit で計算する
    const std::uint64_t sum = static_cast<std::uint64_t>(a) + static_cast<std::uint64_t>(b);
    return sum >= kInfinity ? kInfinity : static_cast<std::uint32_t>(sum);
}

/* {"責務": "status_of: 証明数と反証数から節点の確定状態を求める", "処理": ["1: pn と dn が共に 0 なら不正として例外を送出する", "2: pn が 0 なら Proven とする", "3: dn が 0 なら Disproven とする", "4: それ以外は Unknown とする"], "引数": {"numbers": "判定する証明数と反証数"}, "戻り値": {"status": "節点の確定状態"}, "副作用": "なし", "エラー": {"std::invalid_argument": "pn と dn が共に 0 の場合"}} */
ProofStatus status_of(ProofNumbers numbers) {
    // 証明と反証が同時に成立する状態は更新則の誤りなので受け付けない
    if (numbers.pn == 0 && numbers.dn == 0)
        throw std::invalid_argument("pn と dn が共に 0 の証明数は不正です");
    if (numbers.pn == 0)
        return ProofStatus::Proven;
    if (numbers.dn == 0)
        return ProofStatus::Disproven;
    return ProofStatus::Unknown;
}

namespace {

/* {"責務": "validate_children: 子の証明数・反証数が更新則に使える値か検査する", "処理": ["1: 各子について pn と dn が共に 0 でないことを確認する"], "引数": {"children": "検査する子の証明数・反証数"}, "戻り値": {}, "副作用": "なし", "エラー": {"std::invalid_argument": "pn と dn が共に 0 の子がある場合"}} */
void validate_children(std::span<const ProofNumbers> children) {
    for (const ProofNumbers& child : children) {
        // 子の状態が不正なまま親を更新すると、誤った証明が伝播するため止める
        if (child.pn == 0 && child.dn == 0)
            throw std::invalid_argument("子の pn と dn が共に 0 です");
    }
}

} // namespace

/* {"責務": "update_or: OR節点の証明数・反証数を子から求める。pn は子の最小、dn は子の和とする", "処理": ["1: 子を検査する", "2: pn の最小を kInfinity から始めて子の pn で更新する", "3: 未展開手が1つでもあれば pn の最小を 1 で更新する", "4: dn を 0 から子の dn と未展開数の分だけ飽和加算する"], "引数": {"children": "展開済みの子の証明数・反証数", "unexpanded_count": "未展開の合法手の数"}, "戻り値": {"numbers": "更新後の証明数と反証数"}, "副作用": "なし", "エラー": {"std::invalid_argument": "子に pn と dn が共に 0 のものがある場合"}} */
ProofNumbers update_or(std::span<const ProofNumbers> children, std::size_t unexpanded_count) {
    validate_children(children);
    // 子が無い場合の最小は kInfinity とし、合法手が無い根側を反証済みにする
    std::uint32_t pn = kInfinity;
    std::uint32_t dn = 0;
    for (const ProofNumbers& child : children) {
        pn = std::min(pn, child.pn);
        dn = saturating_add(dn, child.dn);
    }
    // 未展開の合法手は既定値 pn=1, dn=1 として扱う
    if (unexpanded_count > 0) {
        pn = std::min(pn, 1u);
        const std::uint32_t count =
            unexpanded_count >= kInfinity ? kInfinity : static_cast<std::uint32_t>(unexpanded_count);
        dn = saturating_add(dn, count);
    }
    return ProofNumbers{pn, dn};
}

/* {"責務": "update_and: AND節点の証明数・反証数を子から求める。pn は子の和、dn は子の最小とする", "処理": ["1: 子を検査する", "2: pn を 0 から子の pn と未展開数の分だけ飽和加算する", "3: dn の最小を kInfinity から始めて子の dn で更新する", "4: 未展開手が1つでもあれば dn の最小を 1 で更新する"], "引数": {"children": "展開済みの子の証明数・反証数", "unexpanded_count": "未展開の合法手の数"}, "戻り値": {"numbers": "更新後の証明数と反証数"}, "副作用": "なし", "エラー": {"std::invalid_argument": "子に pn と dn が共に 0 のものがある場合"}} */
ProofNumbers update_and(std::span<const ProofNumbers> children, std::size_t unexpanded_count) {
    validate_children(children);
    // 子が無い場合の最小は kInfinity とし、合法手が無い相手側を証明済みにする
    std::uint32_t pn = 0;
    std::uint32_t dn = kInfinity;
    for (const ProofNumbers& child : children) {
        pn = saturating_add(pn, child.pn);
        dn = std::min(dn, child.dn);
    }
    // 未展開の合法手は既定値 pn=1, dn=1 として扱う
    if (unexpanded_count > 0) {
        const std::uint32_t count =
            unexpanded_count >= kInfinity ? kInfinity : static_cast<std::uint32_t>(unexpanded_count);
        pn = saturating_add(pn, count);
        dn = std::min(dn, 1u);
    }
    return ProofNumbers{pn, dn};
}

/* {"責務": "update: 節点の手番に応じて OR または AND の更新則を選ぶ", "処理": ["1: 節点の手番を判定する", "2: OR なら update_or、AND なら update_and を呼ぶ"], "引数": {"type": "節点の手番", "children": "展開済みの子の証明数・反証数", "unexpanded_count": "未展開の合法手の数"}, "戻り値": {"numbers": "更新後の証明数と反証数"}, "副作用": "なし", "エラー": {"std::invalid_argument": "子に pn と dn が共に 0 のものがある場合"}} */
ProofNumbers update(NodeType type, std::span<const ProofNumbers> children, std::size_t unexpanded_count) {
    // 手番ごとの更新則へ渡す
    if (type == NodeType::Or)
        return update_or(children, unexpanded_count);
    return update_and(children, unexpanded_count);
}

} // namespace kadoka::proof_number
