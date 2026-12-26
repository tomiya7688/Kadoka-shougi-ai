#include "kadoka/proof_number/proposition.hpp"

#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using kadoka::proof_number::is_horizon_limited;
using kadoka::proof_number::PropositionSpec;
using kadoka::proof_number::Quantifier;
using kadoka::proof_number::TargetSide;
using kadoka::proof_number::validate;

/* {"責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する", "処理": ["1: 条件が偽なら例外を送出する"], "引数": {"condition": "期待条件", "message": "失敗理由"}, "戻り値": {}, "副作用": "なし", "エラー": "期待条件が偽ならruntime_error"} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {"責務": "valid_spec: 全項目が妥当な無期限の命題を作る", "処理": ["1: 空でない識別子を入れた命題を返す"], "引数": {}, "戻り値": {"spec": "妥当な命題"}, "副作用": "なし", "エラー": "なし"} */
PropositionSpec valid_spec() {
    PropositionSpec spec;
    spec.predicate = "forced_win";
    spec.target_side = TargetSide::Root;
    spec.quantifier = Quantifier::ForcedWin;
    spec.ruleset = "ruleset-v1";
    spec.history_context = "history-none";
    return spec;
}

/* {"責務": "throws_invalid: 命題の検査が invalid_argument を送出するかを判定する", "処理": ["1: validate を呼ぶ", "2: invalid_argument なら true を返す"], "引数": {"spec": "検査する命題"}, "戻り値": {"thrown": "例外が送出されれば true"}, "副作用": "なし", "エラー": "invalid_argument 以外の例外は外へ送出する"} */
bool throws_invalid(const PropositionSpec& spec) {
    try {
        validate(spec);
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/* {"責務": "test_valid_unlimited: 妥当な無期限の命題が検査を通り、期限を持たないことを確認する", "処理": ["1: validate が例外を出さないことを確認する", "2: 期限が無いことを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_valid_unlimited() {
    const PropositionSpec spec = valid_spec();
    validate(spec);
    require(!is_horizon_limited(spec), "無期限の命題が期限ありと判定された");
}

/* {"責務": "test_horizon: 期限付きの命題が期限ありと判定され、0 手の期限は拒否されることを確認する", "処理": ["1: 正の期限を持つ命題が期限ありと判定されることを確認する", "2: 0 手の期限が invalid_argument になることを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_horizon() {
    PropositionSpec spec = valid_spec();
    spec.horizon_plies = 7;
    validate(spec);
    require(is_horizon_limited(spec), "期限付きの命題が期限なしと判定された");
    spec.horizon_plies = 0;
    require(throws_invalid(spec), "0 手の期限が拒否されなかった");
}

/* {"責務": "test_empty_identifiers: 空の識別子が拒否されることを確認する", "処理": ["1: predicate・ruleset・history_context をそれぞれ空にして invalid_argument を確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_empty_identifiers() {
    PropositionSpec no_predicate = valid_spec();
    no_predicate.predicate.clear();
    require(throws_invalid(no_predicate), "空の predicate が拒否されなかった");

    PropositionSpec no_ruleset = valid_spec();
    no_ruleset.ruleset.clear();
    require(throws_invalid(no_ruleset), "空の ruleset が拒否されなかった");

    PropositionSpec no_history = valid_spec();
    no_history.history_context.clear();
    require(throws_invalid(no_history), "空の history_context が拒否されなかった");
}

/* {"責務": "test_equality: 命題の同一性が全項目で判定され、履歴文脈の違いが区別されることを確認する", "処理": ["1: 同じ内容は等しいことを確認する", "2: 履歴文脈だけが違う命題は等しくないことを確認する", "3: 対象側だけが違う命題は等しくないことを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_equality() {
    const PropositionSpec a = valid_spec();
    const PropositionSpec b = valid_spec();
    require(a == b, "同じ内容の命題が等しくない");

    PropositionSpec other_history = valid_spec();
    other_history.history_context = "history-repetition";
    require(!(a == other_history), "履歴文脈の違う命題が等しいと判定された");

    PropositionSpec other_side = valid_spec();
    other_side.target_side = TargetSide::Opponent;
    require(!(a == other_side), "対象側の違う命題が等しいと判定された");
}

} // namespace

/* {"責務": "main: 命題型の妥当性・期限・同一性を検証する", "処理": ["1: 各試験を順に実行する", "2: 失敗があれば理由を表示して非0で終了する"], "引数": {}, "戻り値": {"exit_code": "全て成功なら0、失敗なら1"}, "副作用": "失敗理由を標準エラーへ出力する", "エラー": "失敗は標準エラーへ報告する"} */
int main() {
    try {
        test_valid_unlimited();
        test_horizon();
        test_empty_identifiers();
        test_equality();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "proposition_test: OK\n";
    return 0;
}
