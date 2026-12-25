#include "kadoka/pure_bstar_interval/interval_selection.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::pure_bstar_interval::BoundKind;
using kadoka::pure_bstar_interval::CandidateInterval;
using kadoka::pure_bstar_interval::overlaps;
using kadoka::pure_bstar_interval::select_separated_best;
using kadoka::pure_bstar_interval::validate_interval;

// {
//   責務: [require: 条件が偽なら失敗理由を報告して例外を送出する],
//   処理: [1: 条件が偽なら std::runtime_error を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [なし],
//   エラー: [std::runtime_error: 条件が偽の時]
// }
void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [exact: 厳密な区間を作る],
//   処理: [1: 悲観・楽観・Exact の区間を返す],
//   引数: [pessimistic: 下限] [optimistic: 上限],
//   戻り値: [厳密な CandidateInterval],
//   エラー: [なし]
// }
CandidateInterval exact(double pessimistic, double optimistic) {
    return CandidateInterval{pessimistic, optimistic, BoundKind::Exact};
}

// {
//   責務: [empirical: 経験的な区間を作る],
//   処理: [1: 悲観・楽観・Empirical の区間を返す],
//   引数: [pessimistic: 下限] [optimistic: 上限],
//   戻り値: [経験的な CandidateInterval],
//   エラー: [なし]
// }
CandidateInterval empirical(double pessimistic, double optimistic) {
    return CandidateInterval{pessimistic, optimistic, BoundKind::Empirical};
}

// {
//   責務: [無効な区間の拒否を確かめる],
//   処理: [1: 有限でない値と悲観が楽観より大きい区間で例外が出ることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   エラー: [require 失敗時は std::runtime_error]
// }
void test_rejects_invalid_intervals() {
    bool threw = false;
    try {
        validate_interval(exact(2.0, 1.0));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "悲観が楽観より大きい区間を拒否すること");

    threw = false;
    try {
        validate_interval(exact(std::numeric_limits<double>::quiet_NaN(), 1.0));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "NaN の境界を拒否すること");

    threw = false;
    try {
        std::vector<CandidateInterval> candidates{exact(0.0, std::numeric_limits<double>::infinity())};
        select_separated_best(candidates);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "無限大の境界を選択で拒否すること");
}

// {
//   責務: [重なりの判定を確かめる],
//   処理: [1: 端の一致を含む重なりと、離れた区間を判定する],
//   引数: [なし],
//   戻り値: [なし],
//   エラー: [require 失敗時は std::runtime_error]
// }
void test_overlaps() {
    require(overlaps(exact(0.0, 1.0), exact(1.0, 2.0)), "端が一致する区間は重なること");
    require(!overlaps(exact(0.0, 1.0), exact(1.5, 2.0)), "離れた区間は重ならないこと");
    require(overlaps(exact(0.0, 5.0), exact(1.0, 2.0)), "包含される区間は重なること");
}

// {
//   責務: [厳密な区間での分離と未確定を確かめる],
//   処理: [1: 分離する時だけ証明付きで最良を返し、同点や重なりでは証明しないことを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   エラー: [require 失敗時は std::runtime_error]
// }
void test_exact_separation() {
    const auto separated = select_separated_best({exact(5.0, 6.0), exact(0.0, 4.0), exact(-1.0, 3.0)});
    require(separated.proven, "下限が他の上限を超える候補は証明されること");
    require(separated.best.has_value() && *separated.best == 0, "分離された候補の添字が返ること");

    const auto tied = select_separated_best({exact(5.0, 6.0), exact(0.0, 5.0)});
    require(!tied.proven && !tied.best.has_value(), "下限が他の上限と等しい時は分離と見なさないこと");

    const auto overlapping = select_separated_best({exact(5.0, 9.0), exact(4.0, 8.0)});
    require(!overlapping.proven && !overlapping.best.has_value(), "重なる区間は証明しないこと");
}

// {
//   責務: [等号の境界を分離と見なさないことを確かめる],
//   処理: [1: 悲観と他の楽観が等しい時は証明しないことを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   エラー: [require 失敗時は std::runtime_error]
// }
void test_equal_bounds_are_not_separated() {
    const auto result = select_separated_best({exact(5.0, 6.0), exact(0.0, 5.0), exact(1.0, 5.0)});
    require(!result.proven, "下限 5.0 が他の楽観 5.0 と等しいため、分離は成立しないこと");
}

// {
//   責務: [経験的な区間が証明を作らないことを確かめる],
//   処理: [1: 分離しているように見えても経験的な区間が1つでもあれば証明しないことを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   エラー: [require 失敗時は std::runtime_error]
// }
void test_empirical_never_proves() {
    const auto result = select_separated_best({empirical(5.0, 6.0), exact(0.0, 4.0)});
    require(!result.proven && !result.best.has_value(), "経験的な区間では証明を宣言しないこと");
}

// {
//   責務: [空の候補と単独候補の扱いを確かめる],
//   処理: [1: 空は未確定、単独の厳密な候補は証明付きで返ることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   エラー: [require 失敗時は std::runtime_error]
// }
void test_empty_and_single() {
    require(!select_separated_best({}).proven, "空の候補は証明しないこと");
    const auto single = select_separated_best({exact(0.0, 0.0)});
    require(single.proven && *single.best == 0, "厳密な単独候補は証明付きで返ること");
}

} // namespace

int main() {
    try {
        test_rejects_invalid_intervals();
        test_overlaps();
        test_exact_separation();
        test_equal_bounds_are_not_separated();
        test_empirical_never_proves();
        test_empty_and_single();
    } catch (const std::exception& error) {
        std::cerr << "pure_bstar_interval_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "pure_bstar_interval_test passed\n";
    return 0;
}
