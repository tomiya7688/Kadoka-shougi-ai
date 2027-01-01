#pragma once

/* {"責務": "証明数（pn）・反証数（dn）の共通型と、OR/AND節点の飽和付き更新則を提供する。Issue #436 の PN-MCTS の最小部品で、局面・千日手・Core への依存を持たない", "依存": []} */

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

namespace kadoka::proof_number {

/* {"責務": "kInfinity: 証明数・反証数の無限大を表す上限値。加算はこの値で飽和する", "補足": ["未知の値と区別するための値ではない。未知は pn と dn が共に 0 でない状態で表す", "0 は証明済み（pn）または反証済み（dn）を表す"]} */
inline constexpr std::uint32_t kInfinity = std::numeric_limits<std::uint32_t>::max();

/* {"責務": "NodeType: 固定した証明対象における節点の手番。根側の手番は OR、相手側の手番は AND", "値": {"Or": "根側の手番。子の1つでも証明できれば証明できる", "And": "相手側の手番。全ての子を証明しなければ証明できない"}} */
enum class NodeType {
    Or,
    And,
};

/* {"責務": "ProofStatus: 節点の確定状態を表す。pn=0 なら Proven、dn=0 なら Disproven、それ以外は Unknown", "値": {"Unknown": "まだ確定していない", "Proven": "固定した命題が真と証明済み", "Disproven": "固定した命題が偽と反証済み"}, "補足": ["Disproven は命題の反証であり、引分や手数切れを敗北の証明にしない"]} */
enum class ProofStatus {
    Unknown,
    Proven,
    Disproven,
};

/* {"責務": "ProofNumbers: 1節点の証明数（pn）と反証数（dn）を保持する", "フィールド": {"pn": "証明に必要と見込まれる作業量。0 は証明済み", "dn": "反証に必要と見込まれる作業量。0 は反証済み"}, "補足": ["未展開の節点は pn=1, dn=1 とする（既定値）", "pn や dn は確率でも正確な必要ノード数でもない"]} */
struct ProofNumbers {
    std::uint32_t pn = 1;
    std::uint32_t dn = 1;
};

/* {"責務": "saturating_add: 2つの値を加算し、kInfinity で飽和させる", "処理": ["1: 64bit で加算する", "2: kInfinity を超えた場合は kInfinity に丸める"], "引数": {"a": "加算する値", "b": "加算する値"}, "戻り値": {"sum": "飽和加算の結果（kInfinity 以下）"}, "副作用": "なし", "エラー": "なし"} */
std::uint32_t saturating_add(std::uint32_t a, std::uint32_t b);

/* {"責務": "status_of: 証明数と反証数から節点の確定状態を求める", "処理": ["1: pn が 0 なら Proven とする", "2: dn が 0 なら Disproven とする", "3: それ以外は Unknown とする"], "引数": {"numbers": "判定する証明数と反証数"}, "戻り値": {"status": "節点の確定状態"}, "副作用": "なし", "エラー": {"std::invalid_argument": "pn と dn が共に 0 の場合（証明と反証が同時に成立する不正な状態）"}} */
ProofStatus status_of(ProofNumbers numbers);

/* {"責務": "update_or: OR節点の証明数・反証数を子から求める。pn は子の最小、dn は子の和とする", "処理": ["1: 展開済みの子の pn の最小を求める", "2: 未展開の合法手があれば、その既定値 pn=1 を最小の候補に加える", "3: 子の dn と未展開数を飽和加算して dn とする", "4: 子が無く未展開も無ければ pn=kInfinity, dn=0（合法手が無い根側は負け）とする"], "引数": {"children": "展開済みの子の証明数・反証数", "unexpanded_count": "未展開の合法手の数（各 pn=1, dn=1 として扱う）"}, "戻り値": {"numbers": "更新後の証明数と反証数"}, "副作用": "なし", "エラー": {"std::invalid_argument": "子に pn と dn が共に 0 のものがある場合"}, "補足": ["未展開手が1つでも残っていても、展開済みの子が証明済みなら pn=0 になる"]} */
ProofNumbers update_or(std::span<const ProofNumbers> children, std::size_t unexpanded_count);

/* {"責務": "update_and: AND節点の証明数・反証数を子から求める。pn は子の和、dn は子の最小とする", "処理": ["1: 展開済みの子の pn を飽和加算し、未展開数を加える", "2: 展開済みの子の dn の最小を求める", "3: 未展開の合法手があれば、その既定値 dn=1 を最小の候補に加える", "4: 子が無く未展開も無ければ pn=0, dn=kInfinity（合法手が無い相手側は証明済み）とする"], "引数": {"children": "展開済みの子の証明数・反証数", "unexpanded_count": "未展開の合法手の数（各 pn=1, dn=1 として扱う）"}, "戻り値": {"numbers": "更新後の証明数と反証数"}, "副作用": "なし", "エラー": {"std::invalid_argument": "子に pn と dn が共に 0 のものがある場合"}, "補足": ["未展開手が残っている間は pn が 0 にならず、全応答を確認せずに AND を証明しない"]} */
ProofNumbers update_and(std::span<const ProofNumbers> children, std::size_t unexpanded_count);

/* {"責務": "update: 節点の手番に応じて OR または AND の更新則を選ぶ", "処理": ["1: 節点の手番を判定する", "2: OR なら update_or、AND なら update_and を呼ぶ"], "引数": {"type": "節点の手番", "children": "展開済みの子の証明数・反証数", "unexpanded_count": "未展開の合法手の数"}, "戻り値": {"numbers": "更新後の証明数と反証数"}, "副作用": "なし", "エラー": {"std::invalid_argument": "子に pn と dn が共に 0 のものがある場合"}} */
ProofNumbers update(NodeType type, std::span<const ProofNumbers> children, std::size_t unexpanded_count);

} // namespace kadoka::proof_number
