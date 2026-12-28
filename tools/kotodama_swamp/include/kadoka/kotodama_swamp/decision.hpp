#pragma once

#include "kadoka/kotodama_swamp/core_facts.hpp"
#include "kadoka/kotodama_swamp/logic.hpp"

#include <atomic>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::shogi::kotodama {

/*
{
  "責務": "ConflictPolicy: 支持と反対の対立の解き方",
  "フィールド": { "Grounded": "逆極性で優先度が同じか高い論証が攻撃する(既定)", "LexicographicSides": "着手ごとに両陣営の優先度の降順列を辞書式に比べ、大きい側だけが攻撃する(同じ列なら相互攻撃、#445 の比較対象)" }
}
*/
enum class ConflictPolicy : std::uint8_t { Grounded, LexicographicSides };

/*
{ "責務": "conflict_policy_name: trace と個体設定に書く方式名を返す", "引数": { "policy": "方式" }, "戻り値": "grounded または lexicographic_sides" }
*/
[[nodiscard]] const char* conflict_policy_name(ConflictPolicy policy);

/*
{ "責務": "conflict_policy_from_name: 方式名を列挙へ戻す", "引数": { "name": "方式名" }, "戻り値": "方式", "エラー": "未知の名前は std::invalid_argument" }
*/
[[nodiscard]] ConflictPolicy conflict_policy_from_name(const std::string& name);

/*
{
  "責務": "DecisionOptions: 1手の決定に与える入力(seed・資源上限)",
  "フィールド": { "seed": "同順位の決定規則に使う種(省略時の既定1)", "extraction": "Core事実抽出の上限", "inference": "推論の上限", "conflict": "対立の解き方" }
}
*/
struct DecisionOptions {
    std::uint64_t seed{1};
    ExtractionLimits extraction{};
    InferenceLimits inference{};
    ConflictPolicy conflict{ConflictPolicy::Grounded};
};

/*
{
  "責務": "ArgumentRecord: 1つの論証(規則の1回の適用)とその文法的な状態",
  "フィールド": {
    "id": "論証ID", "rule_id": "規則ID", "support": "支持なら true、反対なら false", "move": "対象の着手(USI)",
    "priority": "規則の優先度", "truth": "導出の確かさ", "conclusion_fact": "結論の事実ID", "derivation_index": "その事実の導出の添字",
    "attackers": "この論証を攻撃する論証ID", "label": "in / out / undec / unverified"
  }
}
*/
struct ArgumentRecord {
    std::size_t id{0};
    std::string rule_id;
    bool support{true};
    std::string move;
    int priority{0};
    Truth truth{Truth::Exact};
    std::size_t conclusion_fact{0};
    std::size_t derivation_index{0};
    std::vector<std::size_t> attackers;
    std::string label;
};

/*
{
  "責務": "CandidateRecord: 候補1手の判定と理由",
  "フィールド": {
    "usi": "着手", "examined": "Core事実を抽出したか", "verdict": "accepted / neutral / contested / unexamined / rejected",
    "reason": "判定の理由(trace から作った文)", "support_key": "in の支持論証の優先度(降順)", "has_unverified": "未確認の論証を持つか",
    "tiebreak_hash": "同順位の決定に使う値"
  }
}
*/
struct CandidateRecord {
    std::string usi;
    bool examined{false};
    std::string verdict;
    std::string reason;
    std::vector<int> support_key;
    bool has_unverified{false};
    std::uint64_t tiebreak_hash{0};
};

/*
{
  "責務": "DecisionTrace: 1手の決定の完全な監査記録。再生検査(replay)に必要な情報をすべて持つ",
  "フィールド": {
    "position_sfen / history_sfens": "局面と履歴", "bundle_version / bundle_hash / rules_text": "規則版とその全文",
    "seed / node_limit / time_limit_ms": "入力", "facts / derivations": "事実とその導出(導出DAG)",
    "closed_predicates": "閉世界の述語", "unexamined": "未検討の候補", "inference_complete / inference_stop / extraction_stop": "打切り記録",
    "arguments / candidates": "論証と候補", "tied / tiebreak_applied": "同順位の候補と決定規則の適用有無",
    "stop_reason": "停止理由", "selected": "最終着手(無ければ空)", "selection_reason": "選択の理由", "unexplored": "未探索範囲の記録",
    "nodes": "数えた節点数", "conflict_policy": "対立の解き方の名前"
  }
}
*/
struct DecisionTrace {
    std::string schema{"kotodama_trace_v1"};
    std::string position_sfen;
    std::vector<std::string> history_sfens;
    std::string bundle_version;
    std::string bundle_hash;
    std::string rules_text;
    std::uint64_t seed{1};
    std::optional<std::uint64_t> node_limit;
    std::optional<std::int64_t> time_limit_ms;
    std::vector<Fact> facts;
    std::vector<std::vector<Derivation>> derivations;
    std::vector<std::string> closed_predicates;
    std::vector<std::string> unexamined;
    bool inference_complete{true};
    std::string inference_stop;
    std::string extraction_stop;
    std::vector<ArgumentRecord> arguments;
    std::vector<CandidateRecord> candidates;
    std::vector<std::string> tied;
    bool tiebreak_applied{false};
    std::string stop_reason;
    std::string selected;
    std::string selection_reason;
    std::vector<std::string> unexplored;
    std::uint64_t nodes{0};
    std::string conflict_policy{"grounded"};
};

/*
{
  "責務": "default_rules_text: 同梱の初期規則(固定規則)のDSL全文を返す",
  "戻り値": "DSL の全文"
}
*/
[[nodiscard]] const std::string& default_rules_text();

/*
{
  "責務": "default_type_env_text: Core事実と同梱規則の述語の型宣言を返す(#445)",
  "戻り値": "parse_type_env で読める型宣言。着手・升・件数は開いた領域"
}
*/
[[nodiscard]] const std::string& default_type_env_text();

/*
{
  "責務": "default_bundle: 同梱の初期規則束を返す",
  "戻り値": "版名 kotodama-rules-v1 の規則束",
  "エラー": "同梱の型宣言に反する規則があれば std::invalid_argument"
}
*/
[[nodiscard]] RuleBundle default_bundle();

/*
{
  "責務": "tiebreak_hash: seed と着手から同順位の決定に使う値を作る",
  "引数": { "seed": "種", "usi": "着手" },
  "戻り値": "FNV-1a 64bit の値(処理系によらず同じ)"
}
*/
[[nodiscard]] std::uint64_t tiebreak_hash(std::uint64_t seed, const std::string& usi);

/*
{
  "責務": "build_arguments: 事実と導出から論証を作り、攻撃関係と grounded ラベルを付ける",
  "処理": "supports/opposes の導出ごとに論証を作る。同じ着手で逆極性かつ優先度が同じか高い論証が攻撃する。確かさが Unknown の論証は参加させず unverified にする",
  "引数": { "facts": "事実", "derivations": "導出", "bundle_rules": "規則(優先度の参照に使う)", "policy": "対立の解き方" },
  "戻り値": "ラベル付きの論証の列"
}
*/
[[nodiscard]] std::vector<ArgumentRecord> build_arguments(const std::vector<Fact>& facts,
                                                          const std::vector<std::vector<Derivation>>& derivations,
                                                          const RuleBundle& bundle,
                                                          ConflictPolicy policy = ConflictPolicy::Grounded);

/*
{
  "責務": "judge_candidates: 論証のラベルから候補の判定・順位・同順位の決定を行い trace を完成させる",
  "処理": "判定の順は accepted > neutral > contested > unexamined > rejected。次に in の支持の優先度を辞書式に比べ、未確認の無い方を優先し、最後に seed 由来の値で決める。全候補が rejected なら反対の優先度が最も低い手を選ぶ",
  "引数": { "trace": "facts/arguments/candidates(usi と examined)を埋めた trace(結果を書き込む)" },
  "副作用": "trace の candidates・tied・stop_reason・selected・selection_reason を更新する"
}
*/
void judge_candidates(DecisionTrace& trace);

/*
{
  "責務": "decide: 局面から着手を決め、完全な trace を返す",
  "処理": "Core事実抽出 → 推論 → 論証 → 判定。時間・節点の上限で候補が残ったら未検討として記録する。数値の加重和は使わない",
  "引数": { "position": "対象局面", "history": "履歴(末尾は対象局面)", "bundle": "固定した規則束", "options": "入力", "cancel": "中断旗" },
  "戻り値": "trace。合法手が無ければ selected は空で stop_reason は no_legal_move",
  "エラー": "履歴が不正なら std::invalid_argument"
}
*/
[[nodiscard]] DecisionTrace decide(const Position& position, std::span<const Position> history,
                                   const RuleBundle& bundle, const DecisionOptions& options,
                                   const std::atomic<bool>* cancel = nullptr);

/*
{
  "責務": "trace_to_json: 完全な監査 trace をJSON文字列にする",
  "引数": { "trace": "trace" },
  "戻り値": "JSON 文字列(trace_from_json で戻せる)"
}
*/
[[nodiscard]] std::string trace_to_json(const DecisionTrace& trace);

/*
{
  "責務": "trace_from_json: JSON文字列から trace を復元する",
  "引数": { "text": "trace_to_json の出力" },
  "戻り値": "trace",
  "エラー": "不正なJSONや欠けた項目は std::invalid_argument"
}
*/
[[nodiscard]] DecisionTrace trace_from_json(const std::string& text);

/*
{
  "責務": "explain_short: trace だけから短い自然言語の説明を作る(事後の理由は足さない)",
  "引数": { "trace": "trace" },
  "戻り値": "選択・採用規則・停止理由を含む数行の説明"
}
*/
[[nodiscard]] std::string explain_short(const DecisionTrace& trace);

/*
{
  "責務": "explain_full: trace だけから、全候補の判定・理由・未探索範囲・選択の導出を並べた説明を作る",
  "引数": { "trace": "trace" },
  "戻り値": "複数行の説明"
}
*/
[[nodiscard]] std::string explain_full(const DecisionTrace& trace);

} // namespace kadoka::shogi::kotodama
