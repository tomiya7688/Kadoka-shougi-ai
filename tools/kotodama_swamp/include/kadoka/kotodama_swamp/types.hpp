#pragma once

#include "kadoka/kotodama_swamp/logic.hpp"

#include <map>
#include <set>
#include <string>
#include <vector>

namespace kadoka::shogi::kotodama {

/*
{
  "責務": "TypeDomain: 引数の型(領域)。定数の有限集合で表す",
  "フィールド": { "name": "型名", "constants": "この型に属する定数の集合" }
}
*/
struct TypeDomain {
    std::string name;
    std::set<std::string> constants;
};

/*
{
  "責務": "PredicateSignature: 述語の引数の型宣言。引数の数と各位置の型名を固定する",
  "フィールド": { "predicate": "述語名", "arg_types": "引数の位置ごとの型名の列(長さが述語の引数の数になる)" }
}
*/
struct PredicateSignature {
    std::string predicate;
    std::vector<std::string> arg_types;
};

/*
{
  "責務": "TypeEnv: 型宣言の一式。述語の型と型領域を保持する",
  "フィールド": {
    "signatures": "述語名から型宣言への対応",
    "domains": "型名から型領域への対応"
  }
}
*/
struct TypeEnv {
    std::map<std::string, PredicateSignature> signatures;
    std::map<std::string, TypeDomain> domains;
};

/*
{
  "責務": "make_type_env: 型宣言と型領域の列から型環境を作り、整合を検査する",
  "処理": "同じ述語の二重宣言、同じ型名の二重定義、未定義の型名の参照を拒否する",
  "引数": { "signatures": "述語の型宣言の列", "domains": "型領域の列" },
  "戻り値": "検証済みの型環境",
  "エラー": "上記の違反は std::invalid_argument(述語名または型名を含む)"
}
*/
[[nodiscard]] TypeEnv make_type_env(const std::vector<PredicateSignature>& signatures,
                                    const std::vector<TypeDomain>& domains);

/*
{
  "責務": "check_atom_types: 基底の述語が型宣言に従うかを検査する",
  "処理": "未宣言の述語、引数の数の不一致、定数が型領域に属さない場合を拒否する",
  "引数": { "atom": "基底の述語", "env": "型環境" },
  "戻り値": "なし(違反は例外で知らせる)",
  "エラー": "違反は std::invalid_argument(述語名と引数の位置を含む)"
}
*/
void check_atom_types(const Atom& atom, const TypeEnv& env);

/*
{
  "責務": "check_bundle_types: 規則束の全リテラルが型宣言に従い、変数の型が矛盾しないかを検査する",
  "処理": "各規則について、変数の型を出現位置の宣言から集め、同じ変数の型の食い違いを拒否する。定数は型領域に属すること、述語の引数の数が宣言と一致することを確かめる。未宣言の述語は拒否する(厳格な検査)",
  "引数": { "bundle": "規則束", "env": "型環境" },
  "戻り値": "なし(違反は例外で知らせる)",
  "エラー": "違反は std::invalid_argument(規則IDと述語名を含む)"
}
*/
void check_bundle_types(const RuleBundle& bundle, const TypeEnv& env);

} // namespace kadoka::shogi::kotodama
