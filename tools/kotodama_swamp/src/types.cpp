#include "kadoka/kotodama_swamp/types.hpp"

#include <stdexcept>

namespace kadoka::shogi::kotodama {

namespace {

/*
{
  "責務": "domain_of: 型名から型領域を引く。未定義の型名は拒否する",
  "引数": { "env": "型環境", "type_name": "型名", "where": "エラー文に出す参照元" },
  "戻り値": "型領域への参照",
  "エラー": "未定義の型名は std::invalid_argument"
}
*/
const TypeDomain& domain_of(const TypeEnv& env, const std::string& type_name, const std::string& where) {
    const auto found = env.domains.find(type_name);
    if (found == env.domains.end()) {
        throw std::invalid_argument("undefined type " + type_name + " referenced by " + where);
    }
    return found->second;
}

/*
{
  "責務": "signature_of: 述語の型宣言を引く。未宣言の述語は拒否する",
  "引数": { "env": "型環境", "predicate": "述語名", "where": "エラー文に出す参照元" },
  "戻り値": "型宣言への参照",
  "エラー": "未宣言の述語は std::invalid_argument"
}
*/
const PredicateSignature& signature_of(const TypeEnv& env, const std::string& predicate, const std::string& where) {
    const auto found = env.signatures.find(predicate);
    if (found == env.signatures.end()) {
        throw std::invalid_argument("undeclared predicate " + predicate + " in " + where);
    }
    return found->second;
}

/*
{
  "責務": "check_arity: リテラルの引数の数が型宣言と一致するかを確かめる",
  "引数": { "literal": "リテラル", "signature": "型宣言", "where": "エラー文に出す参照元" },
  "戻り値": "なし",
  "エラー": "引数の数が違えば std::invalid_argument"
}
*/
void check_arity(const Literal& literal, const PredicateSignature& signature, const std::string& where) {
    if (literal.args.size() != signature.arg_types.size()) {
        throw std::invalid_argument("arity mismatch for " + literal.predicate + " in " + where);
    }
}

} // namespace

TypeEnv make_type_env(const std::vector<PredicateSignature>& signatures, const std::vector<TypeDomain>& domains) {
    TypeEnv env;
    for (const TypeDomain& domain : domains) {
        if (domain.name.empty()) {
            throw std::invalid_argument("type domain name must be non-empty");
        }
        if (!env.domains.emplace(domain.name, domain).second) {
            throw std::invalid_argument("duplicate type domain: " + domain.name);
        }
    }
    for (const PredicateSignature& signature : signatures) {
        if (signature.predicate.empty()) {
            throw std::invalid_argument("predicate signature name must be non-empty");
        }
        for (const std::string& type_name : signature.arg_types) {
            (void)domain_of(env, type_name, "signature " + signature.predicate);
        }
        if (!env.signatures.emplace(signature.predicate, signature).second) {
            throw std::invalid_argument("duplicate predicate signature: " + signature.predicate);
        }
    }
    return env;
}

void check_atom_types(const Atom& atom, const TypeEnv& env) {
    const std::string where = "fact " + atom.predicate;
    const PredicateSignature& signature = signature_of(env, atom.predicate, where);
    if (atom.args.size() != signature.arg_types.size()) {
        throw std::invalid_argument("arity mismatch for " + atom.predicate + " in " + where);
    }
    for (std::size_t i = 0; i < atom.args.size(); ++i) {
        const TypeDomain& domain = domain_of(env, signature.arg_types[i], where);
        if (domain.constants.count(atom.args[i]) == 0) {
            throw std::invalid_argument("constant " + atom.args[i] + " is outside type " + signature.arg_types[i] +
                                        " at position " + std::to_string(i) + " of " + atom.predicate);
        }
    }
}

void check_bundle_types(const RuleBundle& bundle, const TypeEnv& env) {
    for (const Rule& rule : bundle.rules) {
        const std::string where = "rule " + rule.id;
        // 変数名から、最初に確定した型名を保持する。
        std::map<std::string, std::string> variable_types;

        // 1リテラルの引数を型宣言と照合し、変数の型の食い違いと定数の所属を確かめる。
        auto check_literal = [&](const Literal& literal) {
            const PredicateSignature& signature = signature_of(env, literal.predicate, where);
            check_arity(literal, signature, where);
            for (std::size_t i = 0; i < literal.args.size(); ++i) {
                const Term& term = literal.args[i];
                const std::string& type_name = signature.arg_types[i];
                if (term.variable) {
                    const auto seen = variable_types.find(term.text);
                    if (seen == variable_types.end()) {
                        variable_types.emplace(term.text, type_name);
                    } else if (seen->second != type_name) {
                        throw std::invalid_argument("variable " + term.text + " has conflicting types " + seen->second +
                                                    " and " + type_name + " in " + where);
                    }
                } else {
                    const TypeDomain& domain = domain_of(env, type_name, where);
                    if (domain.constants.count(term.text) == 0) {
                        throw std::invalid_argument("constant " + term.text + " is outside type " + type_name + " in " +
                                                    where);
                    }
                }
            }
        };

        check_literal(rule.head);
        for (const Literal& literal : rule.body) {
            check_literal(literal);
        }
        for (const std::vector<Literal>& exception : rule.exceptions) {
            for (const Literal& literal : exception) {
                check_literal(literal);
            }
        }
    }
}

} // namespace kadoka::shogi::kotodama
