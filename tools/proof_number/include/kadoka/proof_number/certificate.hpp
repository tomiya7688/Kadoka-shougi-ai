#pragma once

/* {"責務": "命題、ゲーム接続口、証明証跡、探索から独立した検証器を定義する（Issue #436）", "依存": ["proof_number.hpp"]} */

#include "kadoka/proof_number/proof_number.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::proof_number {

/* {"責務": "kCheckerVersion: 検証器の版。検証規則を変えたら上げる", "補足": ["教師データの由来に記録する"]} */
inline constexpr std::string_view kCheckerVersion = "proof_checker.v1";

/* {"責務": "Side: 2人ゲームの手番を表す", "値": {"First": "先手", "Second": "後手"}} */
enum class Side : std::uint8_t { First, Second };

/* {"責務": "Outcome: 終局の結果を表す", "値": {"FirstWins": "先手勝ち", "SecondWins": "後手勝ち", "Draw": "引分"}} */
enum class Outcome : std::uint8_t { FirstWins, SecondWins, Draw };

/* {"責務": "ProofGame: 合法手と終局判定を提供するゲーム接続口。状態文字列は履歴依存の裁定に必要な情報をすべて含む", "補足": ["状態が完全に一致する局面だけを同一とする。hashは使わないため衝突しない", "終局でない状態は合法手を1つ以上持つ"]} */
class ProofGame {
  public:
    /* {"責務": "~ProofGame: 派生クラスを安全に破棄する", "引数": {}, "戻り値": {}} */
    virtual ~ProofGame() = default;
    /* {"責務": "rule_version: ルールの版を返す", "引数": {}, "戻り値": {"version": "版の識別子"}} */
    [[nodiscard]] virtual std::string rule_version() const = 0;
    /* {"責務": "side_to_move: 手番を返す", "引数": {"state": "状態"}, "戻り値": {"side": "手番"}} */
    [[nodiscard]] virtual Side side_to_move(const std::string& state) const = 0;
    /* {"責務": "legal_moves: 全合法手を返す", "引数": {"state": "状態"}, "戻り値": {"moves": "重複のない合法手。終局では空"}} */
    [[nodiscard]] virtual std::vector<std::string> legal_moves(const std::string& state) const = 0;
    /* {"責務": "apply: 合法手を適用した状態を返す", "引数": {"state": "状態", "move": "合法手"}, "戻り値": {"next": "次の状態"}} */
    [[nodiscard]] virtual std::string apply(const std::string& state, const std::string& move) const = 0;
    /* {"責務": "terminal: 終局を裁定する", "引数": {"state": "状態"}, "戻り値": {"outcome": "終局結果。対局中はnullopt"}} */
    [[nodiscard]] virtual std::optional<Outcome> terminal(const std::string& state) const = 0;
};

/* {"責務": "Predicate: 証明する述語を区別する", "値": {"ForcedWin": "対象側の強制勝利", "ForcedNonLoss": "対象側の非敗北", "ForcedLoss": "対象側の強制敗北"}} */
enum class Predicate : std::uint8_t { ForcedWin, ForcedNonLoss, ForcedLoss };

/* {"責務": "PropositionSpec: 固定した証明対象を表す", "フィールド": {"predicate": "述語", "target_side": "対象側", "horizon": "根からの残り手数。無期限はnullopt", "ruleset": "ルールの版", "root_state": "履歴文脈を含む根の状態"}, "補足": ["量化は証明側の手番が存在、相手の手番が全称", "期限付き命題の期限切れは、その期限付き命題だけの反証とする"]} */
struct PropositionSpec {
    Predicate predicate = Predicate::ForcedWin;
    Side target_side = Side::First;
    std::optional<std::uint32_t> horizon{};
    std::string ruleset{};
    std::string root_state{};
};

/* {"責務": "prover_side: 証明を進める側を返す", "処理": ["1: 強制敗北は相手側、他は対象側とする"], "引数": {"spec": "命題"}, "戻り値": {"side": "証明側"}} */
[[nodiscard]] Side prover_side(const PropositionSpec& spec);

/* {"責務": "node_type_of: 状態の節点種別を返す", "引数": {"game": "ゲーム", "spec": "命題", "state": "状態"}, "戻り値": {"type": "証明側の手番はOR、他はAND"}} */
[[nodiscard]] NodeType node_type_of(const ProofGame& game, const PropositionSpec& spec, const std::string& state);

/* {"責務": "leaf_truth: 終局か期限切れで命題の真偽が決まるかを返す", "処理": ["1: 終局なら述語を評価する", "2: 期限に達していれば偽とする"], "引数": {"game": "ゲーム", "spec": "命題", "state": "状態", "depth": "根からの手数"}, "戻り値": {"truth": "確定した真偽。未確定はnullopt"}} */
[[nodiscard]] std::optional<bool> leaf_truth(const ProofGame& game, const PropositionSpec& spec,
                                             const std::string& state, std::uint32_t depth);

/* {"責務": "CertificateNode: 証明証跡の1節点を表す", "フィールド": {"move": "親からの着手。根は空", "children": "存在節点は証拠の1手、全称節点は全合法手"}} */
struct CertificateNode {
    std::string move{};
    std::vector<CertificateNode> children{};
};

/* {"責務": "Certificate: 命題とその真偽の証跡を保持する", "フィールド": {"spec": "命題", "truth": "真ならtrue、反証ならfalse", "root": "根の証跡"}} */
struct Certificate {
    PropositionSpec spec{};
    bool truth = true;
    CertificateNode root{};
};

/* {"責務": "VerifiedProof: 検証器を通った証跡だけを表す型。推定値から直接作れない", "フィールド": {"certificate_": "検証済み証跡"}} */
class VerifiedProof {
  public:
    /* {"責務": "certificate: 検証済み証跡を参照する", "引数": {}, "戻り値": {"certificate": "証跡"}} */
    [[nodiscard]] const Certificate& certificate() const noexcept {
        return certificate_;
    }

  private:
    friend std::optional<VerifiedProof> verify_certificate(const ProofGame&, const Certificate&, std::size_t,
                                                           std::string*);
    /* {"責務": "VerifiedProof: 検証器だけが生成する", "引数": {"certificate": "検証済み証跡"}, "戻り値": {}} */
    explicit VerifiedProof(Certificate certificate) : certificate_(std::move(certificate)) {}
    Certificate certificate_;
};

/* {"責務": "verify_certificate: 探索の結果を信用せず、ゲームの裁定だけで証跡を再検証する", "処理": ["1: ルールの版を照合する", "2: 末端は終局か期限で真偽を確認する", "3: 全称節点は全合法手の一致、存在節点は合法な証拠1手を確認して再帰する"], "引数": {"game": "ゲーム", "certificate": "検証する証跡", "max_nodes": "検証する節点数の上限", "error": "失敗理由の出力先。不要ならnullptr"}, "戻り値": {"proof": "成功時は検証済み証跡、失敗時はnullopt"}, "副作用": "errorへの書き込み"} */
[[nodiscard]] std::optional<VerifiedProof> verify_certificate(const ProofGame& game, const Certificate& certificate,
                                                              std::size_t max_nodes = 1'000'000,
                                                              std::string* error = nullptr);

/* {"責務": "ProofExample: 証明済み局面の教師1件を表す", "フィールド": {"state": "状態", "proven": "命題の真偽", "witness": "存在節点の証拠手。全称節点と末端は空", "provenance": "検証器とルールの版"}, "補足": ["全称節点の手に方策ラベルは付けず、未検証の他の手を悪手にしない"]} */
struct ProofExample {
    std::string state{};
    bool proven = false;
    std::string witness{};
    std::string provenance{};
};

/* {"責務": "collect_examples: 検証済み証跡から教師データを作る。未証明局面は含めない", "処理": ["1: 根がholdoutなら何も返さない", "2: 証跡を辿りholdout以外の状態を集める"], "引数": {"game": "ゲーム", "proof": "検証済み証跡", "holdout": "流入を禁止する状態の一覧"}, "戻り値": {"examples": "教師データ"}} */
[[nodiscard]] std::vector<ProofExample> collect_examples(const ProofGame& game, const VerifiedProof& proof,
                                                         const std::vector<std::string>& holdout = {});

/* {"責務": "serialize_examples: 教師データを版付きTSVにする", "引数": {"examples": "教師データ"}, "戻り値": {"text": "kadoka.proof_examples.v1の文書"}, "エラー": {"std::invalid_argument": "項目にタブか改行がある場合"}} */
[[nodiscard]] std::string serialize_examples(const std::vector<ProofExample>& examples);

} // namespace kadoka::proof_number
