#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::shogi::kotodama {

/*
{
  "責務": "Truth: 事実・規則・導出結果の確かさ。Unknown は偽ではなく未確認を表す",
  "補足": "数値が大きいほど強い。導出結果は前提と規則の最小値になる"
}
*/
enum class Truth : std::uint8_t { Unknown = 0, Hypothesis = 1, Heuristic = 2, Exact = 3 };

/*
{
  "責務": "RuleState: 規則の運用状態。妥当性(Truth)とは直交する",
  "補足": "active だけが推論に使われる。quarantine と retired は trace の規則表にだけ残る"
}
*/
enum class RuleState : std::uint8_t { Active, Quarantine, Retired };

/*
{
  "責務": "Term: 述語の引数1つ。変数(先頭が英大文字か下線)または定数",
  "フィールド": { "variable": "変数なら true", "text": "変数名または定数の文字列" }
}
*/
struct Term {
    bool variable{false};
    std::string text;
};

/*
{
  "責務": "Literal: 述語と引数の列。否定(not)を持てる",
  "フィールド": { "predicate": "述語名", "args": "引数の列", "negated": "not が付くなら true" }
}
*/
struct Literal {
    std::string predicate;
    std::vector<Term> args;
    bool negated{false};
};

/*
{
  "責務": "Rule: 型付き規則。head :- body unless 例外... の形で、優先度と妥当性を持つ",
  "フィールド": {
    "id": "規則ID",
    "head": "結論。述語 supports/opposes は論証を作り、それ以外は導出事実になる",
    "body": "前提(正リテラルが変数を束縛し、負リテラルは束縛済みの変数だけを使う)",
    "exceptions": "例外。各要素は連言で、成立すると規則を無効にする",
    "priority": "論証の優先度。大きいほど強い。明示的な比較にだけ使い、加算しない",
    "truth": "規則の妥当性(Exact/Heuristic/Hypothesis)",
    "state": "運用状態",
    "version": "規則の版"
  }
}
*/
struct Rule {
    std::string id;
    Literal head;
    std::vector<Literal> body;
    std::vector<std::vector<Literal>> exceptions;
    int priority{0};
    Truth truth{Truth::Exact};
    RuleState state{RuleState::Active};
    std::uint32_t version{1};
};

/*
{
  "責務": "RuleBundle: 対局中に固定する規則の集合と版",
  "フィールド": { "version": "束の版名", "rules": "規則の列" }
}
*/
struct RuleBundle {
    std::string version;
    std::vector<Rule> rules;
};

/*
{
  "責務": "Atom: 基底の述語(変数なし)",
  "フィールド": { "predicate": "述語名", "args": "定数の列" }
}
*/
struct Atom {
    std::string predicate;
    std::vector<std::string> args;
};

/*
{
  "責務": "Fact: 出典と確かさを持つ基底事実",
  "フィールド": { "id": "FactBase 内の添字", "atom": "事実の本体", "source": "出典(core:... または rule:...)", "truth": "確かさ" }
}
*/
struct Fact {
    std::size_t id{0};
    Atom atom;
    std::string source;
    Truth truth{Truth::Exact};
};

/*
{
  "責務": "Derivation: 導出事実1つの根拠。規則・束縛・前提事実・確認した否定と例外を保持する",
  "フィールド": {
    "rule_id": "適用した規則",
    "binding": "変数と定数の対応",
    "premises": "正リテラルに対応する事実ID",
    "absent": "不在を確認した否定リテラルの基底形",
    "exceptions": "確認した例外の結果(偽のものだけが残る)",
    "truth": "この導出の確かさ"
  }
}
*/
struct Derivation {
    std::string rule_id;
    std::vector<std::pair<std::string, std::string>> binding;
    std::vector<std::size_t> premises;
    std::vector<std::string> absent;
    std::vector<std::string> exceptions;
    Truth truth{Truth::Exact};
};

/*
{
  "責務": "FactBase: 事実の集合、閉世界として扱う述語、未検討の対象を保持する",
  "フィールド": {
    "facts": "事実の列",
    "derivations": "事実ごとの導出の列(基礎事実は空)",
    "closed_predicates": "不在を偽として扱ってよい述語",
    "unexamined_keys": "未検討の対象(第1引数)。この対象の不在は偽でなく未確認になる",
    "incomplete": "資源上限で推論が途中終了したら true。この時の不在は未確認になる"
  }
}
*/
struct FactBase {
    std::vector<Fact> facts;
    std::vector<std::vector<Derivation>> derivations;
    std::set<std::string> closed_predicates;
    std::set<std::string> unexamined_keys;
    bool incomplete{false};
    std::map<std::string, std::size_t> index;
};

/*
{
  "責務": "InferenceLimits: 推論の資源上限。再帰規則の停止性を保証する",
  "フィールド": { "max_facts": "事実数の上限", "max_rounds": "1層あたりの反復数の上限", "max_alternatives": "事実ごとに保持する導出数の上限" }
}
*/
struct InferenceLimits {
    std::size_t max_facts{20000};
    std::size_t max_rounds{64};
    std::size_t max_alternatives{8};
};

/*
{
  "責務": "InferenceReport: 推論の完了状況",
  "フィールド": { "complete": "上限に達せず固定点に達したら true", "stop": "complete なら空、そうでなければ打切り理由", "rounds": "実行した反復数" }
}
*/
struct InferenceReport {
    bool complete{true};
    std::string stop;
    std::size_t rounds{0};
};

/*
{
  "責務": "atom_key: 基底の述語を一意な文字列にする",
  "引数": { "atom": "基底の述語" },
  "戻り値": "p(a,b) 形式の文字列"
}
*/
[[nodiscard]] std::string atom_key(const Atom& atom);

/*
{
  "責務": "truth_name: 確かさを固定名にする",
  "引数": { "truth": "確かさ" },
  "戻り値": "exact / heuristic / hypothesis / unknown"
}
*/
[[nodiscard]] const char* truth_name(Truth truth);

/*
{
  "責務": "truth_from_name: 固定名から確かさを得る",
  "引数": { "name": "固定名" },
  "戻り値": "確かさ",
  "エラー": "未知の名前は std::invalid_argument"
}
*/
[[nodiscard]] Truth truth_from_name(std::string_view name);

/*
{
  "責務": "state_name: 運用状態を固定名にする",
  "引数": { "state": "運用状態" },
  "戻り値": "active / quarantine / retired"
}
*/
[[nodiscard]] const char* state_name(RuleState state);

/*
{
  "責務": "state_from_name: 固定名から運用状態を得る",
  "引数": { "name": "固定名" },
  "戻り値": "運用状態",
  "エラー": "未知の名前は std::invalid_argument"
}
*/
[[nodiscard]] RuleState state_from_name(std::string_view name);

/*
{
  "責務": "parse_rules: DSL の文字列から規則束を作り、検証する",
  "処理": "1行1規則。形式は rule ID prio=N truth=T state=S : head :- body unless 例外, ... 。# 以降は注釈",
  "引数": { "text": "DSL の文字列", "version": "束の版名" },
  "戻り値": "検証済みの規則束",
  "エラー": "構文違反・範囲制限違反・否定を含む循環(層化不能)は std::invalid_argument"
}
*/
[[nodiscard]] RuleBundle parse_rules(std::string_view text, const std::string& version);

/*
{
  "責務": "rule_to_text: 規則を DSL の1行にする(parse_rules で戻せる)",
  "引数": { "rule": "規則" },
  "戻り値": "DSL の1行"
}
*/
[[nodiscard]] std::string rule_to_text(const Rule& rule);

/*
{
  "責務": "bundle_to_text: 規則束を DSL の全文にする",
  "引数": { "bundle": "規則束" },
  "戻り値": "DSL の全文(規則の順は束の順)"
}
*/
[[nodiscard]] std::string bundle_to_text(const RuleBundle& bundle);

/*
{
  "責務": "bundle_hash: 規則束の内容から安定した16進のハッシュを作る",
  "引数": { "bundle": "規則束" },
  "戻り値": "FNV-1a 64bit の16進文字列(版名と全規則を含む)"
}
*/
[[nodiscard]] std::string bundle_hash(const RuleBundle& bundle);

/*
{
  "責務": "validate_bundle: 範囲制限・否定の安全性・層化可能性を検査し、各述語の層を返す",
  "引数": { "bundle": "規則束" },
  "戻り値": "述語名から層番号への対応",
  "エラー": "違反は std::invalid_argument(規則IDを含む)"
}
*/
[[nodiscard]] std::map<std::string, int> validate_bundle(const RuleBundle& bundle);

/*
{
  "責務": "PredicateDecl: 述語の引数の型を宣言する。規則の型検査(validate_types)の入力",
  "フィールド": {
    "name": "述語名",
    "arg_types": "引数ごとの型名。先頭は規則の対象を表す move を置く。引数なしの述語は空"
  },
  "補足": "宣言の無い述語を規則で使うと検査で拒否する。型名の定数域は TypeDomains で与える"
}
*/
struct PredicateDecl {
    std::string name;
    std::vector<std::string> arg_types;
};

/*
{
  "責務": "validate_types: 規則の全リテラルを述語の型宣言に照らして検査する",
  "引数": {
    "bundle": "検査する規則束",
    "decls": "述語の型宣言の列。同じ述語名の重複は不可",
    "domains": "型名から許容定数の集合への対応。集合が空の型は任意の定数を許す"
  },
  "処理": "未宣言の述語、引数の個数の違い、同じ規則内で型が食い違う変数、許容集合に無い定数を検出する",
  "エラー": "違反は std::invalid_argument(規則IDと述語名を含む)。合法な規則束では投げない"
}
*/
void validate_types(const RuleBundle& bundle, const std::vector<PredicateDecl>& decls,
                    const std::map<std::string, std::set<std::string>>& domains);

/*
{
  "責務": "fact_add: 事実を追加する。同じ基底が既にあれば確かさを強い方へ上げる",
  "引数": { "base": "事実の集合", "atom": "基底の述語", "source": "出典", "truth": "確かさ" },
  "戻り値": "事実ID"
}
*/
std::size_t fact_add(FactBase& base, const Atom& atom, const std::string& source, Truth truth);

/*
{
  "責務": "infer: 層ごとの固定点計算で活性規則から導出事実を作る",
  "処理": "層の低い順に、正リテラルの結合で束縛を作り、否定・例外を3値で評価して導出する。未確認は Unknown の事実として保存し偽にしない",
  "引数": { "base": "基礎事実を入れた事実の集合(導出事実が追加される)", "bundle": "規則束", "limits": "資源上限" },
  "戻り値": "完了状況。上限に達した時は base.incomplete も立つ",
  "エラー": "規則束が不正なら std::invalid_argument"
}
*/
InferenceReport infer(FactBase& base, const RuleBundle& bundle, const InferenceLimits& limits = {});

} // namespace kadoka::shogi::kotodama
