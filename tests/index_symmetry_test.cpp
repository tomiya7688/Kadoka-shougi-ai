#undef NDEBUG
#include "kadoka/symmetry/index_symmetry.hpp"

#include <cassert>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::symmetry;

namespace {

// 例外が投げられることを確かめる（投げられなければ assert で止める）
template <typename Action> void expect_invalid(Action&& action) {
    bool rejected = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
}

// 81マスの左右反転（9x9）が既知の対応を持つことを検査する
void test_mirror_9x9_mapping() {
    IndexPermutation mirror = make_left_right_mirror(9, 9);
    assert(mirror.image.size() == 81);
    // 同じ段の左端と右端が入れ替わる
    assert(mirror.image[0] == 8);
    assert(mirror.image[8] == 0);
    // 2段目の左端は 2段目の右端へ写る
    assert(mirror.image[9] == 17);
    // 中央の筋は動かない
    assert(mirror.image[4] == 4);
    assert(mirror.image[40] == 40);
}

// 左右反転は自分自身の逆変換であり、2回適用すると元に戻る
void test_mirror_is_involution() {
    IndexPermutation mirror = make_left_right_mirror(9, 9);
    IndexPermutation back = inverse(mirror);
    assert(back.image == mirror.image);

    std::vector<int> values(81);
    for (std::size_t index = 0; index < values.size(); ++index) {
        values[index] = static_cast<int>(index * 7 + 3);
    }
    std::vector<int> twice = apply_to_values(mirror, apply_to_values(mirror, values));
    assert(twice == values);
}

// 小さい格子の値の写像が期待どおりであることを確かめる
void test_apply_small_grid() {
    IndexPermutation mirror = make_left_right_mirror(3, 1);
    std::vector<std::string> row = {"a", "b", "c"};
    std::vector<std::string> mirrored = apply_to_values(mirror, row);
    assert((mirrored == std::vector<std::string>{"c", "b", "a"}));

    // 2段 3筋の格子では段の中だけで反転する
    IndexPermutation grid = make_left_right_mirror(3, 2);
    std::vector<int> values = {1, 2, 3, 4, 5, 6};
    assert((apply_to_values(grid, values) == std::vector<int>{3, 2, 1, 6, 5, 4}));
}

// 一般の置換で、逆変換が写す値を元へ戻すことを確かめる
void test_inverse_round_trip() {
    IndexPermutation p = make_symmetry({2, 0, 3, 1});
    IndexPermutation q = inverse(p);
    // 逆変換の定義どおり、q[p[i]] == i が成り立つ
    for (std::size_t index = 0; index < p.image.size(); ++index) {
        assert(q.image[p.image[index]] == index);
    }
    std::vector<int> values = {10, 20, 30, 40};
    std::vector<int> moved = apply_to_values(p, values);
    assert(apply_to_values(q, moved) == values);
}

// 不正な置換は全て拒否し、正しい置換は受け入れる
void test_validation() {
    expect_invalid([] { (void)make_symmetry({}); });
    expect_invalid([] { (void)make_symmetry({0, 3, 1}); });
    expect_invalid([] { (void)make_symmetry({1, 1, 0}); });
    expect_invalid([] { (void)make_symmetry({0, 0}); });
    expect_invalid([] { validate_permutation({2, 0}); });
    // 恒等変換は正しい置換として受け入れる
    IndexPermutation identity = make_symmetry({0, 1, 2});
    assert(identity.image.size() == 3);
}

// 格子の大きさが範囲外の左右反転は拒否する
void test_mirror_size_limits() {
    expect_invalid([] { (void)make_left_right_mirror(0, 9); });
    expect_invalid([] { (void)make_left_right_mirror(9, 0); });
    expect_invalid([] { (void)make_left_right_mirror(10, 9); });
    expect_invalid([] { (void)make_left_right_mirror(9, 10); });
    // 上限 9 は受け入れる
    assert(make_left_right_mirror(1, 1).image == std::vector<std::size_t>{0});
}

// 値の個数と対称変換の大きさが違うときは拒否する
void test_apply_size_mismatch() {
    IndexPermutation mirror = make_left_right_mirror(3, 1);
    expect_invalid([&] { (void)apply_to_values(mirror, std::vector<int>{1, 2}); });
    expect_invalid([&] { (void)apply_to_values(mirror, std::vector<int>{1, 2, 3, 4}); });
}

} // namespace

int main() {
    test_mirror_9x9_mapping();
    test_mirror_is_involution();
    test_apply_small_grid();
    test_inverse_round_trip();
    test_validation();
    test_mirror_size_limits();
    test_apply_size_mismatch();
    return 0;
}
