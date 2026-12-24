#include "kadoka/proof_number/proof_number.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>

namespace {

using kadoka::proof_number::kInfinity;
using kadoka::proof_number::NodeType;
using kadoka::proof_number::ProofNumbers;
using kadoka::proof_number::ProofStatus;
using kadoka::proof_number::saturating_add;
using kadoka::proof_number::status_of;
using kadoka::proof_number::update;
using kadoka::proof_number::update_and;
using kadoka::proof_number::update_or;

/* {"責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する", "処理": ["1: 条件が偽なら例外を送出する"], "引数": {"condition": "期待条件", "message": "失敗理由"}, "戻り値": {}, "副作用": "なし", "エラー": "期待条件が偽ならruntime_error"} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {"責務": "same: 2つの証明数・反証数が一致するかを判定する", "処理": ["1: pn と dn の両方を比べる"], "引数": {"a": "比較する値", "b": "比較する値"}, "戻り値": {"same": "一致すればtrue"}, "副作用": "なし", "エラー": "なし"} */
bool same(const ProofNumbers& a, const ProofNumbers& b) {
    return a.pn == b.pn && a.dn == b.dn;
}

/* {"責務": "swapped: 証明数と反証数を入れ替える（視点反転）", "処理": ["1: pn と dn を入れ替えた値を返す"], "引数": {"numbers": "入れ替える値"}, "戻り値": {"swapped": "pn と dn を入れ替えた値"}, "副作用": "なし", "エラー": "なし"} */
ProofNumbers swapped(const ProofNumbers& numbers) {
    return ProofNumbers{numbers.dn, numbers.pn};
}

/* {"責務": "test_saturation: 加算が kInfinity で飽和し、オーバーフローしないことを確認する", "処理": ["1: 上限付近の加算を確認する", "2: 上限同士の加算を確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_saturation() {
    require(saturating_add(kInfinity, 5) == kInfinity, "無限大への加算は飽和すること");
    require(saturating_add(kInfinity, kInfinity) == kInfinity, "無限大同士の加算は飽和すること");
    require(saturating_add(3, 4) == 7, "通常の加算は変わらないこと");
}

/* {"責務": "test_status: 証明数・反証数から確定状態が正しく決まることを確認する", "処理": ["1: pn=0 を Proven とする", "2: dn=0 を Disproven とする", "3: 両方が正の値を Unknown とする", "4: 両方が0の不正値で例外になることを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_status() {
    require(status_of(ProofNumbers{0, kInfinity}) == ProofStatus::Proven, "pn=0 は証明済みであること");
    require(status_of(ProofNumbers{kInfinity, 0}) == ProofStatus::Disproven, "dn=0 は反証済みであること");
    require(status_of(ProofNumbers{1, 1}) == ProofStatus::Unknown, "未確定は Unknown であること");
    bool thrown = false;
    try {
        status_of(ProofNumbers{0, 0});
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "pn と dn が共に 0 なら例外になること");
}

/* {"責務": "test_or_one_win: OR節点は子の1つが証明済みなら証明済みになることを確認する（OR一勝）", "処理": ["1: 証明済みの子と未確定の子を与える", "2: pn=0 かつ証明済みになることを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_or_one_win() {
    const std::array<ProofNumbers, 2> children{ProofNumbers{0, kInfinity}, ProofNumbers{1, 1}};
    const ProofNumbers result = update_or(children, 0);
    require(result.pn == 0, "OR は子の1つが証明済みなら pn=0 であること");
    require(status_of(result) == ProofStatus::Proven, "OR は証明済みと判定されること");
}

/* {"責務": "test_and_all_win: AND節点は全ての子が証明済みの時だけ証明済みになることを確認する（AND全勝）", "処理": ["1: 全ての子が証明済みの場合に pn=0 を確認する", "2: 1つでも未確定の子があれば pn が0にならないことを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_and_all_win() {
    const std::array<ProofNumbers, 2> all_proven{ProofNumbers{0, kInfinity}, ProofNumbers{0, kInfinity}};
    require(status_of(update_and(all_proven, 0)) == ProofStatus::Proven, "AND は全子が証明済みなら証明済みであること");
    const std::array<ProofNumbers, 2> one_open{ProofNumbers{0, kInfinity}, ProofNumbers{1, 1}};
    require(status_of(update_and(one_open, 0)) == ProofStatus::Unknown, "AND は未確定の子が残れば未確定であること");
}

/* {"責務": "test_unexpanded_blocks_and: 未展開の合法手が残るAND節点は、全応答を確認せずに証明済みにならないことを確認する（未展開子）", "処理": ["1: 証明済みの展開子だけで未展開手が1つ残る場合を与える", "2: pn が0にならないことを確認する", "3: 展開子も未展開も無い場合は証明済みになることを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_unexpanded_blocks_and() {
    const std::array<ProofNumbers, 1> proven{ProofNumbers{0, kInfinity}};
    const ProofNumbers blocked = update_and(proven, 1);
    require(blocked.pn != 0, "未展開手が残るAND は証明済みにならないこと");
    require(blocked.pn == 1 && blocked.dn == 1, "未展開1手は pn=1, dn=1 として加わること");
    require(status_of(update_and(std::span<const ProofNumbers>{}, 0)) == ProofStatus::Proven,
            "合法手が無いAND は証明済みであること");
}

/* {"責務": "test_empty_or: 合法手が無いOR節点は反証済みになることを確認する", "処理": ["1: 子も未展開も無い場合を与える", "2: 反証済みになることを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_empty_or() {
    require(status_of(update_or(std::span<const ProofNumbers>{}, 0)) == ProofStatus::Disproven,
            "合法手が無いOR は反証済みであること");
}

/* {"責務": "test_exact_values: OR は pn の最小と dn の和、AND は pn の和と dn の最小になることを数値で確認する", "処理": ["1: OR の pn 最小と dn 和を確認する", "2: AND の pn 和と dn 最小を確認する", "3: 未展開手が pn=1, dn=1 として加わることを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_exact_values() {
    const std::array<ProofNumbers, 2> children{ProofNumbers{3, 5}, ProofNumbers{2, 7}};
    const ProofNumbers or_result = update_or(children, 0);
    require(same(or_result, ProofNumbers{2, 12}), "OR は pn=min(3,2)=2, dn=sum(5,7)=12 であること");
    const ProofNumbers and_result = update_and(children, 0);
    require(same(and_result, ProofNumbers{5, 5}), "AND は pn=sum(3,2)=5, dn=min(5,7)=5 であること");
    const ProofNumbers or_with_unexpanded = update_or(children, 2);
    require(same(or_with_unexpanded, ProofNumbers{1, 14}), "OR の未展開2手は pn=1, dn=2 として加わること");
    const ProofNumbers and_with_unexpanded = update_and(children, 2);
    require(same(and_with_unexpanded, ProofNumbers{7, 1}), "AND の未展開2手は pn=2, dn=1 として加わること");
}

/* {"責務": "test_disproof_rules: 反証の伝播を確認する。OR は全子の反証で反証、AND は1子の反証で反証になることを確認する", "処理": ["1: OR で全子が反証済みなら反証済みになることを確認する", "2: AND で1子が反証済みなら反証済みになることを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_disproof_rules() {
    const std::array<ProofNumbers, 2> disproven{ProofNumbers{kInfinity, 0}, ProofNumbers{kInfinity, 0}};
    require(status_of(update_or(disproven, 0)) == ProofStatus::Disproven, "OR は全子が反証済みなら反証済みであること");
    const std::array<ProofNumbers, 2> one_refuted{ProofNumbers{kInfinity, 0}, ProofNumbers{1, 1}};
    require(status_of(update_and(one_refuted, 0)) == ProofStatus::Disproven,
            "AND は1子が反証済みなら反証済みであること");
    const std::array<ProofNumbers, 2> one_win{ProofNumbers{kInfinity, 0}, ProofNumbers{1, 1}};
    require(status_of(update_or(one_win, 0)) == ProofStatus::Unknown,
            "OR は一部の子だけが反証済みなら未確定であること");
}

/* {"責務": "test_perspective_symmetry: 視点反転の対称性を確認する。OR と AND を入れ替え、pn と dn を入れ替えた結果が一致することを確認する", "処理": ["1: 子の pn/dn を入れ替えて OR と AND の結果を比べる", "2: 未展開手がある場合も同じ対称性が成り立つことを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_perspective_symmetry() {
    const std::array<ProofNumbers, 3> children{ProofNumbers{2, 9}, ProofNumbers{4, 1}, ProofNumbers{7, 3}};
    const std::array<ProofNumbers, 3> flipped{swapped(children[0]), swapped(children[1]), swapped(children[2])};
    for (std::size_t unexpanded : {std::size_t{0}, std::size_t{2}}) {
        const ProofNumbers or_value = update(NodeType::Or, children, unexpanded);
        const ProofNumbers and_flipped = update(NodeType::And, flipped, unexpanded);
        require(same(swapped(or_value), and_flipped), "OR の結果は AND の視点反転と一致すること");
    }
}

/* {"責務": "test_overflow_safety: 大量の未展開手や無限大の子があっても、結果が飽和しオーバーフローしないことを確認する", "処理": ["1: 無限大の子を含むOR/AND の結果が kInfinity を超えないことを確認する", "2: 大きな未展開数を与えても飽和することを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_overflow_safety() {
    const std::array<ProofNumbers, 2> big{ProofNumbers{kInfinity, 1}, ProofNumbers{kInfinity, kInfinity}};
    const ProofNumbers and_result = update_and(big, 0);
    require(and_result.pn == kInfinity, "AND の pn は無限大で飽和すること");
    const ProofNumbers or_result = update_or(big, static_cast<std::size_t>(kInfinity) + 10);
    require(or_result.dn == kInfinity, "OR の dn は未展開数が大きくても飽和すること");
}

/* {"責務": "test_invalid_child: pn と dn が共に0の子を拒否することを確認する", "処理": ["1: 不正な子を与えて例外になることを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "例外にならない場合 runtime_error"} */
void test_invalid_child() {
    const std::array<ProofNumbers, 1> invalid{ProofNumbers{0, 0}};
    bool thrown = false;
    try {
        update_or(invalid, 0);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "pn と dn が共に 0 の子は例外になること");
}

} // namespace

/* {"責務": "main: 証明数の飽和・確定状態・OR/AND更新則・未展開手・視点反転・不正入力を検証する", "処理": ["1: 各試験を順に実行する", "2: 失敗があれば理由を表示して非0で終了する"], "引数": {}, "戻り値": {"exit_code": "全て成功なら0、失敗なら1"}, "副作用": "失敗理由を標準エラーへ出力する", "エラー": "失敗は標準エラーへ報告する"} */
int main() {
    try {
        test_saturation();
        test_status();
        test_or_one_win();
        test_and_all_win();
        test_unexpanded_blocks_and();
        test_empty_or();
        test_exact_values();
        test_disproof_rules();
        test_perspective_symmetry();
        test_overflow_safety();
        test_invalid_child();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "proof_number_test: OK\n";
    return 0;
}
