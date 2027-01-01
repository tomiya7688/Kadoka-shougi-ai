#include "kadoka/proof_number/proposition.hpp"

#include <algorithm>
#include <stdexcept>

namespace kadoka::proof_number {

namespace {

/* {"責務": "append_field: 文字列を長さ付きで連結し、項目の区切りを曖昧にしないようにする", "処理": ["1: 文字列の長さを連結する", "2: コロンと本文を連結する"], "引数": {"out": "連結先", "value": "追加する値"}, "戻り値": {}, "副作用": "out を変更する", "エラー": "なし"} */
void append_field(std::string& out, const std::string& value) {
    // 長さを先頭に付けると、値の中に区切り文字が含まれても項目を取り違えない
    out += std::to_string(value.size());
    out += ':';
    out += value;
}

/* {"責務": "side_name: 手番の識別子を返す", "処理": ["1: Root と Opponent を文字列にする"], "引数": {"side": "手番"}, "戻り値": {"name": "手番の識別子"}, "副作用": "なし", "エラー": "なし"} */
std::string side_name(Side side) {
    return side == Side::Root ? "root" : "opponent";
}

/* {"責務": "quantifier_name: 量化の識別子を返す", "処理": ["1: 各量化を文字列にする"], "引数": {"quantifier": "量化"}, "戻り値": {"name": "量化の識別子"}, "副作用": "なし", "エラー": "なし"} */
std::string quantifier_name(Quantifier quantifier) {
    switch (quantifier) {
    case Quantifier::ForcedWin:
        return "forced_win";
    case Quantifier::NonLoss:
        return "non_loss";
    case Quantifier::ForcedLoss:
        return "forced_loss";
    }
    throw std::invalid_argument("未知の量化です");
}

} // namespace

/* {"責務": "proposition_key: 命題を一意に表すキー文字列を作る。期限付き命題は残り手数を含める", "処理": ["1: 必須項目（述語・ルール版・終局の意味づけ）が空でないか検査する", "2: 各項目を長さ付きで連結し、区切りの曖昧さを避ける", "3: 手数上限がある場合は残り手数を加える。無い場合は残り手数を無視する"], "引数": {"spec": "命題", "remaining_plies": "残り手数。手数上限がある命題では必須"}, "戻り値": {"key": "命題キー"}, "副作用": "なし", "エラー": {"std::invalid_argument": "必須項目が空、または手数上限がある命題で残り手数が無い場合"}} */
std::string proposition_key(const PropositionSpec& spec, std::optional<std::uint32_t> remaining_plies) {
    if (spec.predicate_id.empty() || spec.ruleset_id.empty() || spec.terminal_semantics.empty())
        throw std::invalid_argument("命題の述語・ルール版・終局の意味づけは空にできません");

    std::string key;
    append_field(key, spec.predicate_id);
    append_field(key, side_name(spec.target_side));
    append_field(key, quantifier_name(spec.quantifier));
    append_field(key, spec.ruleset_id);
    append_field(key, spec.history_context);
    append_field(key, spec.terminal_semantics);
    if (spec.horizon_plies.has_value()) {
        // 期限付き命題は、同じ上限でも残り手数が違えば別の命題になる
        if (!remaining_plies.has_value())
            throw std::invalid_argument("手数上限がある命題には残り手数が必要です");
        append_field(key, "horizon=" + std::to_string(*spec.horizon_plies));
        append_field(key, "remaining=" + std::to_string(*remaining_plies));
    } else {
        append_field(key, "horizon=none");
    }
    return key;
}

/* {"責務": "store: 検証済みの確定結果を保存する", "処理": ["1: 結果が未確定でないか検査する", "2: ハッシュの候補列へ追加する"], "引数": {"key": "局面キー", "proposition_key": "命題キー", "numbers": "確定した証明数・反証数"}, "戻り値": {}, "副作用": "候補列を変更する", "エラー": {"std::invalid_argument": "pn と dn のどちらも 0 でない（未確定）場合"}} */
void ProofCache::store(const NodeKey& key, const std::string& proposition_key, ProofNumbers numbers) {
    // 未確定の結果を確定済みとして再利用すると、誤った証明が広がるため受け付けない
    if (status_of(numbers) == ProofStatus::Unknown)
        throw std::invalid_argument("未確定の結果は ProofCache に保存できません");
    buckets_[key.hash].push_back(Entry{key, proposition_key, numbers});
}

/* {"責務": "find: 完全一致する確定結果を探す", "処理": ["1: ハッシュの候補列を読む", "2: 局面キーと命題キーが完全一致する候補だけを返す"], "引数": {"key": "局面キー", "proposition_key": "命題キー"}, "戻り値": {"numbers": "一致した確定結果。無ければ空"}, "副作用": "なし", "エラー": "なし"} */
std::optional<ProofNumbers> ProofCache::find(const NodeKey& key, const std::string& proposition_key) const {
    const auto bucket = buckets_.find(key.hash);
    if (bucket == buckets_.end())
        return std::nullopt;
    // ハッシュが同じでも完全キーが違えば別局面として扱う
    const auto match = std::find_if(bucket->second.begin(), bucket->second.end(), [&](const Entry& entry) {
        return entry.key == key && entry.proposition_key == proposition_key;
    });
    if (match == bucket->second.end())
        return std::nullopt;
    return match->numbers;
}

/* {"責務": "can_resume: 作業記録を、同じ命題・同じ審判版・同じ checker 版として再開してよいか判定する", "処理": ["1: 命題キーが一致するか調べる", "2: ルール版と checker 版が一致するか調べる", "3: 全て一致した時だけ再開を許す"], "引数": {"record": "保存された作業記録", "proposition_key": "今回の命題キー", "rule_version": "今回の審判ルールの版", "checker_version": "今回の checker の版"}, "戻り値": {"resumable": "再開してよければ true"}, "副作用": "なし", "エラー": "なし"} */
bool can_resume(const ProofWorkRecord& record, const std::string& proposition_key,
                const std::string& rule_version, const std::string& checker_version) {
    // 審判ルールや checker が変わった途中の探索は、結果の根拠が揃わないため再開しない
    return record.proposition_key == proposition_key && record.rule_version == rule_version &&
           record.checker_version == checker_version;
}

} // namespace kadoka::proof_number
