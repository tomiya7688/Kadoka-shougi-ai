#undef NDEBUG
#include "kadoka/kotodama_swamp/core_facts.hpp"
#include "kadoka/kotodama_swamp/decision.hpp"
#include "kadoka/kotodama_swamp/types.hpp"

#include <cassert>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi::kotodama;

namespace {

/*
{ "責務": "expect_throws: 処理が例外を投げることを確かめる", "引数": { "action": "試す処理" } }
*/
template <typename Action> void expect_throws(Action&& action) {
    bool thrown = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    assert(thrown);
}

/*
{
  "責務": "make_env: 試験用の型環境(領域 square と piece、述語 at(piece, square) と attacks(square, square))を作る",
  "戻り値": "型環境"
}
*/
TypeEnv make_env() {
    const std::vector<TypeDomain> domains = {
        {"square", {"s1", "s2", "s3"}},
        {"piece", {"gold", "rook"}},
        {"move", {"m1", "m2"}},
    };
    const std::vector<PredicateSignature> signatures = {
        {"at", {"piece", "square"}}, {"attacks", {"square", "square"}}, {"legal", {"move"}}, {"supports", {"move"}},
        {"opposes", {"move"}},
    };
    return make_type_env(signatures, domains);
}

/*
{ "責務": "test_env_construction: 型環境の作成時の整合検査(重複・未定義の型名)を確かめる" }
*/
void test_env_construction() {
    (void)make_env();
    expect_throws([] { (void)make_type_env({}, {{"a", {"x"}}, {"a", {"y"}}}); });
    expect_throws([] { (void)make_type_env({{"p", {"a"}}, {"p", {"a"}}}, {{"a", {"x"}}}); });
    expect_throws([] { (void)make_type_env({{"p", {"missing"}}}, {{"a", {"x"}}}); });
}

/*
{ "責務": "test_atom_types: 基底の事実が型宣言に従うかを確かめる" }
*/
void test_atom_types() {
    const TypeEnv env = make_env();
    check_atom_types(Atom{"at", {"gold", "s1"}}, env);
    expect_throws([&] { check_atom_types(Atom{"at", {"gold"}}, env); });       // 引数の数
    expect_throws([&] { check_atom_types(Atom{"at", {"s1", "gold"}}, env); }); // 型の取り違え
    expect_throws([&] { check_atom_types(Atom{"at", {"gold", "s9"}}, env); }); // 領域外の定数
    expect_throws([&] { check_atom_types(Atom{"unknown", {"s1"}}, env); });    // 未宣言
}

/*
{ "責務": "test_bundle_types: 規則束の型検査(変数の型の矛盾・定数の所属・未宣言の述語)を確かめる" }
*/
void test_bundle_types() {
    const TypeEnv env = make_env();
    // 型の整合する規則は通る。定数と変数の両方を使う。
    const RuleBundle ok =
        parse_rules("rule A prio=1 truth=exact : supports(M) :- legal(M), at(gold, S), attacks(S, T), at(rook, T).\n"
                    "rule B prio=1 truth=exact : opposes(M) :- legal(M), at(gold, S) unless attacks(S, s1).",
                    "v");
    check_bundle_types(ok, env);

    // 同じ変数を piece と square の位置に使うと矛盾する
    const RuleBundle clash =
        parse_rules("rule C prio=1 truth=exact : supports(M) :- legal(M), at(X, S), attacks(X, S).", "v");
    expect_throws([&] { check_bundle_types(clash, env); });

    // 型領域に無い定数は拒否する
    const RuleBundle outside = parse_rules("rule D prio=1 truth=exact : supports(M) :- legal(M), at(gold, s9).", "v");
    expect_throws([&] { check_bundle_types(outside, env); });

    // 引数の数の違いは拒否する
    const RuleBundle arity = parse_rules("rule E prio=1 truth=exact : supports(M) :- legal(M), at(gold).", "v");
    expect_throws([&] { check_bundle_types(arity, env); });

    // 例外の中のリテラルも検査する
    const RuleBundle exception =
        parse_rules("rule F prio=1 truth=exact : supports(M) :- legal(M), at(gold, S) unless at(gold, s9).", "v");
    expect_throws([&] { check_bundle_types(exception, env); });

    // 未宣言の述語は厳格に拒否する
    const RuleBundle undeclared = parse_rules("rule G prio=1 truth=exact : supports(M) :- legal(M), hangs(M).", "v");
    expect_throws([&] { check_bundle_types(undeclared, env); });
}

/*
{ "責務": "test_core_type_env: Core 事実と既定規則の型表が、型宣言どおりの事実と規則を受け入れ、外れたものを拒否するかを確かめる" }
*/
void test_core_type_env() {
    const TypeEnv env = core_type_env({"7g7f"});
    check_atom_types(Atom{"legal_move", {"7g7f"}}, env);
    check_atom_types(Atom{"dest_square", {"7g7f", "7f"}}, env);
    check_atom_types(Atom{"piece_moved", {"7g7f", "pawn"}}, env);
    check_atom_types(Atom{"opp_reply_count", {"7g7f", "30"}}, env);
    expect_throws([&] { check_atom_types(Atom{"legal_move", {"zz"}}, env); });               // 合法手に無い手
    expect_throws([&] { check_atom_types(Atom{"dest_square", {"7g7f", "0z"}}, env); });      // 盤外の升
    expect_throws([&] { check_atom_types(Atom{"piece_moved", {"7g7f", "none"}}, env); });    // 駒種の領域外
    expect_throws([&] { check_atom_types(Atom{"opp_reply_count", {"7g7f", "594"}}, env); }); // 個数の上限超え
    expect_throws([&] { check_atom_types(Atom{"is_capture", {}}, env); });                   // 手の引数の欠落

    // 既定規則は、局面に依らない型表で型検査に通る。
    check_bundle_types(default_bundle(), core_type_env({}));
    check_bundle_types(default_bundle(), env);
}

} // namespace

/*
{ "責務": "main: 型宣言の試験を順に実行する", "戻り値": "成功なら 0" }
*/
int main() {
    test_env_construction();
    test_atom_types();
    test_bundle_types();
    test_core_type_env();
    std::cout << "kotodama_swamp_types_test ok\n";
    return 0;
}
