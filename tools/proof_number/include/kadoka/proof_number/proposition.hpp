#pragma once

/* {"責務": "証明対象の命題（PropositionSpec）、命題の同一性キー、局面の完全照合付きキャッシュ、再開可能な作業記録を提供する。Issue #436 の命題型・証明キャッシュ・中断再開の部品で、Core や局面表現に依存しない", "依存": []} */

#include "kadoka/proof_number/proof_number.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace kadoka::proof_number {

/* {"責務": "Outcome: 終局の結果を根側（証明を求める側）の視点で表す", "値": {"RootWin": "根側の勝ち", "Draw": "引き分け（千日手など）。強制勝利の反証であり敗北の証明ではない", "RootLoss": "根側の負け"}} */
enum class Outcome {
    RootWin,
    Draw,
    RootLoss,
};

/* {"責務": "Side: 命題が対象とする手番。根側か相手側かを区別する", "値": {"Root": "根側（証明を開始した手番）", "Opponent": "相手側"}} */
enum class Side {
    Root,
    Opponent,
};

/* {"責務": "Quantifier: 命題の量化。勝敗の区別を型で表す", "値": {"ForcedWin": "対象側が強制的に勝つ", "NonLoss": "対象側が負けない（後続の実装で対応）", "ForcedLoss": "対象側が強制的に負ける（後続の実装で対応）"}, "補足": ["探索部品は現時点で ForcedWin のみ対応し、他は受け付けない"]} */
enum class Quantifier {
    ForcedWin,
    NonLoss,
    ForcedLoss,
};

/* {"責務": "PropositionSpec: 証明対象の命題を、同じ命題かどうか判定できる項目として保持する", "フィールド": {"predicate_id": "述語の識別子（例: 強制勝利）", "target_side": "対象側", "quantifier": "量化", "horizon_plies": "手数上限。無い場合は無期限", "ruleset_id": "審判ルールの版", "history_context": "履歴依存の扱いの識別子（例: 千日手の扱い）", "terminal_semantics": "終局の意味づけの識別子"}, "補足": ["horizon_plies があれば残り手数をキーに含める", "手数切れは期限付き命題の反証であり、無期限命題の反証にしない"]} */
struct PropositionSpec {
    std::string predicate_id;
    Side target_side = Side::Root;
    Quantifier quantifier = Quantifier::ForcedWin;
    std::optional<std::uint32_t> horizon_plies;
    std::string ruleset_id;
    std::string history_context;
    std::string terminal_semantics;
};

/* {"責務": "proposition_key: 命題を一意に表すキー文字列を作る。期限付き命題は残り手数を含める", "処理": ["1: 必須項目（述語・ルール版・終局の意味づけ）が空でないか検査する", "2: 各項目を長さ付きで連結し、区切りの曖昧さを避ける", "3: 手数上限がある場合は残り手数を加える。無い場合は残り手数を無視する"], "引数": {"spec": "命題", "remaining_plies": "残り手数。手数上限がある命題では必須"}, "戻り値": {"key": "命題キー"}, "副作用": "なし", "エラー": {"std::invalid_argument": "必須項目が空、または手数上限がある命題で残り手数が無い場合"}} */
std::string proposition_key(const PropositionSpec& spec, std::optional<std::uint32_t> remaining_plies);

/* {"責務": "NodeKey: 局面の照合キー。ハッシュ値と完全な状態表現の両方を持ち、両方が一致した時だけ同一とみなす", "フィールド": {"hash": "局面ハッシュ（衝突しうる）", "full_key": "局面と履歴の完全な表現"}, "補足": ["ハッシュ一致だけで同一局面とみなさない"]} */
struct NodeKey {
    std::uint64_t hash = 0;
    std::string full_key;

    bool operator==(const NodeKey& other) const = default;
};

/* {"責務": "ProofCache: 検証済みの証明・反証結果を、命題キーと完全な局面キーで照合して保持する", "処理": ["store: 確定した結果を保存する", "find: ハッシュと完全キーと命題キーが全て一致する結果だけを返す"], "フィールド": {"buckets_": "ハッシュごとの候補列"}, "補足": ["未確定（Unknown）の結果は保存できない", "保存する結果は独立 checker で検証済みであること"]} */
class ProofCache {
  public:
    /* {"責務": "store: 検証済みの確定結果を保存する", "処理": ["1: 結果が未確定でないか検査する", "2: ハッシュの候補列へ追加する"], "引数": {"key": "局面キー", "proposition_key": "命題キー", "numbers": "確定した証明数・反証数"}, "戻り値": {}, "副作用": "候補列を変更する", "エラー": {"std::invalid_argument": "pn と dn のどちらも 0 でない（未確定）場合"}} */
    void store(const NodeKey& key, const std::string& proposition_key, ProofNumbers numbers);

    /* {"責務": "find: 完全一致する確定結果を探す", "処理": ["1: ハッシュの候補列を読む", "2: 局面キーと命題キーが完全一致する候補だけを返す"], "引数": {"key": "局面キー", "proposition_key": "命題キー"}, "戻り値": {"numbers": "一致した確定結果。無ければ空"}, "副作用": "なし", "エラー": "なし"} */
    std::optional<ProofNumbers> find(const NodeKey& key, const std::string& proposition_key) const;

  private:
    /* {"責務": "Entry: キャッシュの1件。照合に必要な全項目を持つ", "フィールド": {"key": "局面キー", "proposition_key": "命題キー", "numbers": "確定結果"}} */
    struct Entry {
        NodeKey key;
        std::string proposition_key;
        ProofNumbers numbers;
    };

    std::unordered_map<std::uint64_t, std::vector<Entry>> buckets_;
};

/* {"責務": "ProofWorkRecord: 中断した証明探索の作業記録。再開できるかを判定する情報を持つ", "フィールド": {"proposition_key": "命題キー", "rule_version": "審判ルールの版", "checker_version": "独立 checker の版", "nodes_used": "使った探索回数"}} */
struct ProofWorkRecord {
    std::string proposition_key;
    std::string rule_version;
    std::string checker_version;
    std::uint64_t nodes_used = 0;
};

/* {"責務": "can_resume: 作業記録を、同じ命題・同じ審判版・同じ checker 版として再開してよいか判定する", "処理": ["1: 命題キーが一致するか調べる", "2: ルール版と checker 版が一致するか調べる", "3: 全て一致した時だけ再開を許す"], "引数": {"record": "保存された作業記録", "proposition_key": "今回の命題キー", "rule_version": "今回の審判ルールの版", "checker_version": "今回の checker の版"}, "戻り値": {"resumable": "再開してよければ true"}, "副作用": "なし", "エラー": "なし"} */
bool can_resume(const ProofWorkRecord& record, const std::string& proposition_key, const std::string& rule_version,
                const std::string& checker_version);

} // namespace kadoka::proof_number
