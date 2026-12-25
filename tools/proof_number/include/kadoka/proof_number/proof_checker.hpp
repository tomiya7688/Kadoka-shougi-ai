#pragma once

/* {"責務": "証明証跡（CertificateNode）と、探索器に依存しない独立 checker（check_certificate）を提供する。証明の正しさは探索木の pn/dn ではなく、この checker が局面からルール通りに再検証した結果で決める", "依存": ["kadoka/proof_number/proposition.hpp"], "契約": {"Game": ["State", "Move", "legal_moves(State) -> vector<Move>", "apply(State, Move) -> State", "terminal(State) -> optional<Outcome>（根側視点）", "root_to_move(State) -> bool", "Move は operator== を持つ"]}} */

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "kadoka/proof_number/proposition.hpp"

namespace kadoka::proof_number {

/* {"責務": "CertificateNode: 証明証跡の1節点。根側の手番では選んだ1手、相手側の手番では全応答を子として持つ", "フィールド": {"move": "親から見た着手。根の節点では空", "children": "根側なら選んだ1手の子、相手側なら全合法手の子。終局の葉では空"}, "補足": ["葉は終局（根側勝利）の根拠を主張する"]} */
template <typename Move>
struct CertificateNode {
    std::optional<Move> move;
    std::vector<CertificateNode> children;
};

/* {"責務": "CheckResult: 独立 checker の判定結果と、失敗した理由を保持する", "フィールド": {"ok": "証明が再検証できた場合 true", "reason": "失敗理由。成功時は空"}} */
struct CheckResult {
    bool ok = false;
    std::string reason;
};

namespace detail {

/* {"責務": "fail: 失敗結果を作る", "処理": ["1: ok を false にし、理由を入れる"], "引数": {"reason": "失敗理由"}, "戻り値": {"result": "失敗の判定結果"}, "副作用": "なし", "エラー": "なし"} */
inline CheckResult fail(std::string reason) {
    return CheckResult{false, std::move(reason)};
}

/* {"責務": "check_node: 1節点の証跡を局面から再検証する。終局・手数上限・根側の選択手・相手側の全応答を確認する", "処理": ["1: 手数上限を超えていないか調べる", "2: 終局なら根側勝利で、子を持たないことを確認する", "3: 根側の手番なら子は1つで、その手が合法手であることを確認する", "4: 相手側の手番なら子が合法手と1対1で対応することを確認し、各子を再帰で検査する"], "引数": {"game": "審判", "state": "検査する局面", "node": "検査する証跡", "depth": "根からの手数", "horizon": "手数上限。無ければ空"}, "戻り値": {"result": "判定結果"}, "副作用": "なし", "エラー": "なし"} */
template <typename Game>
CheckResult check_node(const Game& game, const typename Game::State& state,
                       const CertificateNode<typename Game::Move>& node, std::uint32_t depth,
                       std::optional<std::uint32_t> horizon) {
    // 手数上限を超えた証明は、期限付き命題の根拠にならない
    if (horizon.has_value() && depth > *horizon)
        return fail("手数上限を超えています");

    const auto outcome = game.terminal(state);
    if (outcome.has_value()) {
        // 千日手などの引き分けや敗北を勝ちの根拠として使わせない
        if (*outcome != Outcome::RootWin)
            return fail("根側勝利でない終局を証明の根拠にしています");
        if (!node.children.empty())
            return fail("終局の節点が子を持っています");
        return CheckResult{true, ""};
    }

    const auto moves = game.legal_moves(state);
    if (game.root_to_move(state)) {
        // 根側は、証明に使う1手だけを選ぶ
        if (node.children.size() != 1)
            return fail("根側の節点で選んだ手が1つではありません");
        const auto& child = node.children.front();
        if (!child.move.has_value())
            return fail("子の着手がありません");
        if (std::find(moves.begin(), moves.end(), *child.move) == moves.end())
            return fail("根側が選んだ手が合法手ではありません");
        return check_node(game, game.apply(state, *child.move), child, depth + 1, horizon);
    }

    // 相手側は全ての合法手に対応する応答を確認しなければ証明にならない
    if (node.children.size() != moves.size())
        return fail("相手側の応答が合法手と一致しません");
    std::vector<bool> seen(moves.size(), false);
    for (const auto& child : node.children) {
        if (!child.move.has_value())
            return fail("応答の着手がありません");
        const auto found = std::find(moves.begin(), moves.end(), *child.move);
        if (found == moves.end())
            return fail("相手側の応答が合法手ではありません");
        const auto index = static_cast<std::size_t>(found - moves.begin());
        if (seen[index])
            return fail("相手側の同じ応答が重複しています");
        seen[index] = true;
        const CheckResult sub = check_node(game, game.apply(state, *child.move), child, depth + 1, horizon);
        if (!sub.ok)
            return sub;
    }
    return CheckResult{true, ""};
}

} // namespace detail

/* {"責務": "check_certificate: 証明証跡を、根の局面から審判ルールに従って再検証する。探索木の値は使わない", "処理": ["1: 根の節点から detail::check_node で再帰的に検査する", "2: 全節点が通った時だけ ok とする"], "引数": {"game": "審判", "root": "証明の根の局面", "certificate": "証明証跡", "horizon": "手数上限。無ければ空"}, "戻り値": {"result": "判定結果"}, "副作用": "なし", "エラー": "検査失敗は CheckResult.ok=false で返し、例外は送出しない"} */
template <typename Game>
CheckResult check_certificate(const Game& game, const typename Game::State& root,
                              const CertificateNode<typename Game::Move>& certificate,
                              std::optional<std::uint32_t> horizon) {
    return detail::check_node(game, root, certificate, 0, horizon);
}

} // namespace kadoka::proof_number
