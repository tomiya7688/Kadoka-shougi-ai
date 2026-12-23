#include "kadoka/kogashi/kyumu_terms.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>

namespace {

// {
//   責務: [expect: 失敗した契約検証を位置と共にテスト失敗へ変換する],
//   引数: [condition: 成立を期待する条件] [message: 失敗理由],
//   処理: [1: 条件が偽なら例外を送出する]
// }
void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [near: 2つの実数が許容誤差の範囲で等しいかを調べる],
//   引数: [lhs: 比較する一方] [rhs: 比較するもう一方],
//   戻り値: [誤差 1e-9 以内ならtrue],
//   処理: [1: 差の絶対値を調べる]
// }
bool near(double lhs, double rhs) {
    return std::fabs(lhs - rhs) < 1e-9;
}

// {
//   責務: [throws_invalid: 関数が std::invalid_argument を送出するかを調べる],
//   引数: [call: 検査する処理],
//   戻り値: [invalid_argument を送出すればtrue],
//   処理: [1: 処理を実行し、送出された例外の型を調べる]
// }
template <typename Call> bool throws_invalid(Call call) {
    try {
        call();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

// {
//   責務: [test_entering_king: 入玉の価値が項と重みどおりに計算され、範囲外を拒否することを検証する],
//   処理: [1: 全項0.5で正の7項と負の3項の値を確かめる] [2: 重みを変えた時の値を確かめる] [3: 範囲外・NaNを拒否する]
// }
void test_entering_king() {
    kadoka::kogashi::EnteringKingTerms terms{0.5, 0.5, 0.5, 0.5, 0.5, 0.5, 0.5, 0.5, 0.5, 0.5};
    expect(near(kadoka::kogashi::entering_king_value(terms, {}), 2.0),
           "入玉の価値は 7*0.5 - 3*0.5 = 2.0 になる必要があります");
    expect(near(kadoka::kogashi::entering_king_value(terms, {2.0, 1.0}), 5.5),
           "positive 重みを 2.0 にすると 7.0 - 1.5 = 5.5 になる必要があります");
    terms.entry_trap_risk = 1.5;
    expect(throws_invalid([&] { (void)kadoka::kogashi::entering_king_value(terms, {}); }),
           "1 を超える入玉の項は拒否する必要があります");
    terms.entry_trap_risk = std::numeric_limits<double>::quiet_NaN();
    expect(throws_invalid([&] { (void)kadoka::kogashi::entering_king_value(terms, {}); }),
           "NaN の入玉の項は拒否する必要があります");
    expect(throws_invalid(
               [&] { (void)kadoka::kogashi::entering_king_value(kadoka::kogashi::EnteringKingTerms{}, {-1.0, 1.0}); }),
           "負の重みは拒否する必要があります");
}

// {
//   責務: [test_active_king: 玉の能動的価値が正負の項どおりに計算されることを検証する],
//   処理: [1: 正の項だけの値を確かめる] [2: 負の項を引くことを確かめる]
// }
void test_active_king() {
    kadoka::kogashi::ActiveKingTerms terms{};
    terms.support_value = 0.5;
    terms.mate_risk = 0.25;
    expect(near(kadoka::kogashi::active_king_value(terms, {}), 0.25),
           "能動性は 0.5 - 0.25 = 0.25 になる必要があります");
    terms.check_exposure = 2.0;
    expect(throws_invalid([&] { (void)kadoka::kogashi::active_king_value(terms, {}); }),
           "範囲外の能動性の項は拒否する必要があります");
}

// {
//   責務: [test_check_tax: CheckTax の合計と前進の判定（同点は押さない）を検証する],
//   処理: [1: 4項の和を確かめる] [2: 同点で押さないことと上回る時に押すことを確かめる] [3: 負の手数を拒否する]
// }
void test_check_tax() {
    const kadoka::kogashi::CheckTaxTerms terms{2.0, 0.25, 0.25, 0.5};
    expect(near(kadoka::kogashi::check_tax(terms), 3.0), "CheckTax は 2+0.25+0.25+0.5 = 3.0 になる必要があります");
    expect(!kadoka::kogashi::should_push_forward(1.0, 1.0), "同点では押さない必要があります");
    expect(kadoka::kogashi::should_push_forward(1.1, 1.0), "前進の価値が CheckTax を上回る時は押す必要があります");
    expect(throws_invalid([] { (void)kadoka::kogashi::check_tax(kadoka::kogashi::CheckTaxTerms{-1.0, 0, 0, 0}); }),
           "負の期待手数は拒否する必要があります");
    expect(throws_invalid(
               [] { (void)kadoka::kogashi::should_push_forward(std::numeric_limits<double>::infinity(), 1.0); }),
           "無限大の前進価値は拒否する必要があります");
}

// {
//   責務: [test_corridor_and_identity: 経路スコアと同一性スコアが各項どおりに計算されることを検証する],
//   処理: [1: 経路の加点と減点を確かめる] [2: 同一性の和を確かめる] [3: 負の同一性を拒否する]
// }
void test_corridor_and_identity() {
    const kadoka::kogashi::CorridorTerms corridor{0.5, 0.25, 0.25, 0.25, 0.25, 0.0, 0.5};
    expect(near(kadoka::kogashi::corridor_score(corridor), 0.5), "経路スコアは 1.25 - 0.75 = 0.5 になる必要があります");
    const kadoka::kogashi::IdentityTerms identity{1.0, 2.0, 0.5};
    expect(near(kadoka::kogashi::identity_score(identity), 3.5), "同一性スコアは 3.5 になる必要があります");
    expect(throws_invalid([] { (void)kadoka::kogashi::identity_score(kadoka::kogashi::IdentityTerms{-0.1, 0, 0}); }),
           "負の同一性の項は拒否する必要があります");
}

// {
//   責務: [test_constrained_objective: 制約違反の手が除外され、許容される手が WinValue + λ * Identity になることを検証する],
//   処理: [1: 通常の目的値を確かめる] [2: 同一性違反と安全性不足の手が空になることを確かめる] [3: 不正な設定を拒否する]
// }
void test_constrained_objective() {
    const kadoka::kogashi::ObjectiveConfig config{};
    const auto ok = kadoka::kogashi::constrained_objective(0.5, 2.0, 0.9, true, config);
    expect(ok.has_value() && near(*ok, 0.5 + 0.1 * 2.0), "許容される手は WinValue + λ * Identity になる必要があります");
    expect(!kadoka::kogashi::constrained_objective(0.5, 2.0, 0.9, false, config).has_value(),
           "戦法の同一性を外れる手は制約違反として除外する必要があります");
    expect(!kadoka::kogashi::constrained_objective(0.5, 2.0, 0.4, true, config).has_value(),
           "安全性が floor 未満の手は選ばない必要があります");
    expect(kadoka::kogashi::constrained_objective(0.5, 2.0, 0.5, true, config).has_value(),
           "安全性が floor と同じ手は許容する必要があります");

    kadoka::kogashi::ObjectiveConfig bad{};
    bad.lambda = 2.0; // #342 暫定: λ の上限 1.0 を超える不正な設定の検査
    expect(throws_invalid([&] { (void)kadoka::kogashi::constrained_objective(0.0, 0.0, 1.0, true, bad); }),
           "λ が範囲外の設定は拒否する必要があります");
}

// {
//   責務: [test_adjust_lambda: λ の自動調整が step 単位で動き、範囲に収まることを検証する],
//   処理: [1: 信号0で変わらないことを確かめる] [2: 正負の step を確かめる] [3: 上限と下限で止まることを確かめる] [4: 範囲外の信号を拒否する]
// }
void test_adjust_lambda() {
    kadoka::kogashi::ObjectiveConfig config{};
    expect(near(kadoka::kogashi::adjust_lambda(config, 0.0), 0.1), "信号0では λ は変わらない必要があります");
    expect(near(kadoka::kogashi::adjust_lambda(config, 1.0), 0.11), "信号1では λ が step 分増える必要があります");
    expect(near(kadoka::kogashi::adjust_lambda(config, -1.0), 0.09), "信号-1では λ が step 分減る必要があります");
    config.lambda = 0.999;
    expect(near(kadoka::kogashi::adjust_lambda(config, 1.0), 1.0), "λ は lambda_max で止まる必要があります");
    config.lambda = 0.0;
    expect(near(kadoka::kogashi::adjust_lambda(config, -1.0), 0.0), "λ は lambda_min で止まる必要があります");
    expect(throws_invalid([&] { (void)kadoka::kogashi::adjust_lambda(config, 1.5); }),
           "範囲外の信号は拒否する必要があります");
}

// {
//   責務: [test_enum_counts: 状態と区分の個数が Issue #342 の列挙と一致することを検証する],
//   処理: [1: 各 constexpr の個数を確かめる]
// }
void test_enum_counts() {
    expect(kadoka::kogashi::kKyumuStateCount == 13, "Kyumu State は13個である必要があります");
    expect(kadoka::kogashi::kDungBeetleStateCount == 11, "Dung Beetle State は11個である必要があります");
    expect(kadoka::kogashi::kDatasetBucketCount == 12, "Dataset bucket は12個である必要があります");
    expect(kadoka::kogashi::kProvenanceLayerCount == 6, "Provenance layer は6個である必要があります");
}

} // namespace

int main() {
    try {
        test_entering_king();
        test_active_king();
        test_check_tax();
        test_corridor_and_identity();
        test_constrained_objective();
        test_adjust_lambda();
        test_enum_counts();
    } catch (const std::exception& error) {
        std::cerr << "fun_kogashi_terms_test 失敗: " << error.what() << '\n';
        return 1;
    }
    std::cout << "fun_kogashi_terms_test 成功\n";
    return 0;
}
