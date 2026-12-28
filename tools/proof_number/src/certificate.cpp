#include "kadoka/proof_number/certificate.hpp"

#include <algorithm>
#include <set>
#include <stdexcept>

namespace kadoka::proof_number {

/* {"責務": "prover_side: 証明を進める側を返す", "引数": {"spec": "命題"}, "戻り値": {"side": "証明側"}} */
Side prover_side(const PropositionSpec& spec) {
    if (spec.predicate != Predicate::ForcedLoss)
        return spec.target_side;
    return spec.target_side == Side::First ? Side::Second : Side::First;
}

/* {"責務": "node_type_of: 状態の節点種別を返す", "引数": {"game": "ゲーム", "spec": "命題", "state": "状態"}, "戻り値": {"type": "ORまたはAND"}} */
NodeType node_type_of(const ProofGame& game, const PropositionSpec& spec, const std::string& state) {
    return game.side_to_move(state) == prover_side(spec) ? NodeType::Or : NodeType::And;
}

/* {"責務": "leaf_truth: 終局か期限切れの真偽を返す", "引数": {"game": "ゲーム", "spec": "命題", "state": "状態", "depth": "根からの手数"}, "戻り値": {"truth": "真偽または未確定"}} */
std::optional<bool> leaf_truth(const ProofGame& game, const PropositionSpec& spec, const std::string& state,
                               const std::uint32_t depth) {
    if (const auto outcome = game.terminal(state)) {
        const Outcome win = spec.target_side == Side::First ? Outcome::FirstWins : Outcome::SecondWins;
        // 引分は強制勝利と強制敗北の反証、非敗北の証明になる
        if (spec.predicate == Predicate::ForcedWin)
            return *outcome == win;
        if (spec.predicate == Predicate::ForcedNonLoss)
            return *outcome == win || *outcome == Outcome::Draw;
        return *outcome != win && *outcome != Outcome::Draw;
    }
    if (spec.horizon && depth >= *spec.horizon)
        return false;
    return std::nullopt;
}

namespace {

/* {"責務": "Checker: 1回の検証で共有する入力と残り節点数を持つ", "フィールド": {"game": "ゲーム", "spec": "命題", "truth": "主張する真偽", "budget": "残り節点数", "error": "失敗理由"}} */
struct Checker {
    const ProofGame& game;
    const PropositionSpec& spec;
    bool truth;
    std::size_t budget;
    std::string error{};

    /* {"責務": "fail: 失敗理由を記録してfalseを返す", "引数": {"reason": "理由"}, "戻り値": {"ok": "常にfalse"}} */
    bool fail(const char* reason) {
        error = reason;
        return false;
    }

    /* {"責務": "check: 部分証跡を再帰的に検証する", "処理": ["1: 予算を確認する", "2: 末端の真偽を確認する", "3: 量化に応じて子を検証する"], "引数": {"node": "証跡", "state": "状態", "depth": "根からの手数"}, "戻り値": {"ok": "検証できればtrue"}} */
    bool check(const CertificateNode& node, const std::string& state, const std::uint32_t depth) {
        if (budget == 0)
            return fail("検証の節点上限を超えました");
        --budget;
        if (const auto leaf = leaf_truth(game, spec, state, depth)) {
            if (*leaf != truth || !node.children.empty())
                return fail("末端の真偽が主張と一致しません");
            return true;
        }
        const std::vector<std::string> legal = game.legal_moves(state);
        if (legal.empty())
            return fail("終局でないのに合法手がありません");
        const bool universal = (node_type_of(game, spec, state) == NodeType::And) == truth;
        std::set<std::string> seen;
        for (const CertificateNode& child : node.children) {
            if (std::find(legal.begin(), legal.end(), child.move) == legal.end() || !seen.insert(child.move).second)
                return fail("不正または重複した着手があります");
        }
        if (universal ? seen.size() != legal.size() : seen.size() != 1)
            return fail("全応答または証拠手が揃っていません");
        for (const CertificateNode& child : node.children) {
            if (!check(child, game.apply(state, child.move), depth + 1))
                return false;
        }
        return true;
    }
};

/* {"責務": "collect: 証跡を辿り教師データを追加する", "引数": {"game": "ゲーム", "spec": "命題", "truth": "真偽", "node": "証跡", "state": "状態", "excluded": "holdout", "out": "追加先"}, "戻り値": {}, "副作用": "outへ追加する"} */
void collect(const ProofGame& game, const PropositionSpec& spec, const bool truth, const CertificateNode& node,
             const std::string& state, const std::set<std::string>& excluded, std::vector<ProofExample>& out) {
    if (!excluded.contains(state)) {
        const bool existential = !node.children.empty() && (node_type_of(game, spec, state) == NodeType::Or) == truth;
        out.push_back({state, truth, existential ? node.children.front().move : std::string{},
                       std::string("proof:") + std::string(kCheckerVersion) + ":" + spec.ruleset});
    }
    for (const CertificateNode& child : node.children)
        collect(game, spec, truth, child, game.apply(state, child.move), excluded, out);
}

} // namespace

/* {"責務": "verify_certificate: 証跡を独立に再検証する", "引数": {"game": "ゲーム", "certificate": "証跡", "max_nodes": "節点上限", "error": "失敗理由の出力先"}, "戻り値": {"proof": "検証済み証跡またはnullopt"}} */
std::optional<VerifiedProof> verify_certificate(const ProofGame& game, const Certificate& certificate,
                                                const std::size_t max_nodes, std::string* error) {
    Checker checker{game, certificate.spec, certificate.truth, max_nodes};
    const bool ok = certificate.spec.ruleset == game.rule_version()
                        ? checker.check(certificate.root, certificate.spec.root_state, 0)
                        : checker.fail("ルールの版が一致しません");
    if (error != nullptr)
        *error = checker.error;
    if (!ok)
        return std::nullopt;
    return VerifiedProof(certificate);
}

/* {"責務": "collect_examples: 検証済み証跡から教師データを作る", "引数": {"game": "ゲーム", "proof": "検証済み証跡", "holdout": "除外する状態"}, "戻り値": {"examples": "教師データ"}} */
std::vector<ProofExample> collect_examples(const ProofGame& game, const VerifiedProof& proof,
                                           const std::vector<std::string>& holdout) {
    const Certificate& certificate = proof.certificate();
    const std::set<std::string> excluded(holdout.begin(), holdout.end());
    std::vector<ProofExample> out;
    // holdoutの問題を解いた証明は、部分局面も教師にしない
    if (!excluded.contains(certificate.spec.root_state))
        collect(game, certificate.spec, certificate.truth, certificate.root, certificate.spec.root_state, excluded,
                out);
    return out;
}

/* {"責務": "serialize_examples: 教師データを版付きTSVにする", "引数": {"examples": "教師データ"}, "戻り値": {"text": "TSV"}, "エラー": {"std::invalid_argument": "区切り文字を含む項目"}} */
std::string serialize_examples(const std::vector<ProofExample>& examples) {
    std::string text = "kadoka.proof_examples.v1\n";
    for (const ProofExample& example : examples) {
        for (const std::string* field : {&example.state, &example.witness, &example.provenance}) {
            if (field->find_first_of("\t\r\n") != std::string::npos)
                throw std::invalid_argument("教師データの項目にタブか改行があります");
        }
        text += example.state + '\t' + (example.proven ? "proven" : "disproven") + '\t' + example.witness + '\t' +
                example.provenance + '\n';
    }
    return text;
}

} // namespace kadoka::proof_number
