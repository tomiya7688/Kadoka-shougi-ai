#include "kadoka/fuzzy/feature_spec.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>

namespace {

namespace fz = kadoka::fuzzy;

// {
//   責務: [expect: 失敗した契約検証を位置と共にテスト失敗へ変換する],
//   引数: [condition: 成立を期待する条件] [message: 失敗理由],
//   処理: [1: 条件が偽なら例外を送出する],
//   戻り値: [なし]
// }
void expect(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [near: 2つの浮動小数が許容誤差内で等しいかを調べる],
//   引数: [lhs: 一方の値] [rhs: もう一方の値],
//   戻り値: [差が 1e-9 以下ならtrue],
//   処理: [1: 絶対差を求めて比べる]
// }
bool near(double lhs, double rhs) {
    return std::fabs(lhs - rhs) <= 1e-9;
}

// {
//   責務: [make_material: 駒得の仕様（先後差、範囲 -10..10）を作る],
//   引数: なし,
//   戻り値: [検証済みのFeatureSpec],
//   処理: [1: make_feature_spec を呼ぶ] [2: 作れなければ例外にする]
// }
fz::FeatureSpec make_material() {
    auto spec = fz::make_feature_spec("駒得", "点", -10.0, 10.0, true, 1);
    expect(spec.has_value(), "駒得の仕様は作れるべきです");
    return *spec;
}

// {
//   責務: [test_spec_validation: 不正な仕様が作られないことを確かめる],
//   引数: なし,
//   戻り値: [なし],
//   処理: [1: 空の名前・版0・min>=max・非有限の値を拒否する] [2: 正しい仕様は全フィールドを保持する]
// }
void test_spec_validation() {
    const double inf = std::numeric_limits<double>::infinity();
    const double nan = std::numeric_limits<double>::quiet_NaN();
    expect(!fz::make_feature_spec("", "点", 0.0, 1.0, false, 1).has_value(), "空の名前は拒否するべきです");
    expect(!fz::make_feature_spec("x", "", 0.0, 1.0, false, 0).has_value(), "版0は拒否するべきです");
    expect(!fz::make_feature_spec("x", "", 1.0, 1.0, false, 1).has_value(), "min==max は拒否するべきです");
    expect(!fz::make_feature_spec("x", "", 2.0, 1.0, false, 1).has_value(), "min>max は拒否するべきです");
    expect(!fz::make_feature_spec("x", "", nan, 1.0, false, 1).has_value(), "NaN の min は拒否するべきです");
    expect(!fz::make_feature_spec("x", "", 0.0, inf, false, 1).has_value(), "無限大の max は拒否するべきです");

    auto spec = fz::make_feature_spec("持駒", "枚", 0.0, 18.0, false, 3);
    expect(spec.has_value(), "正しい仕様は作れるべきです");
    expect(spec->name == "持駒" && spec->unit == "枚", "名前と単位を保持するべきです");
    expect(near(spec->min, 0.0) && near(spec->max, 18.0), "範囲を保持するべきです");
    expect(!spec->balance && spec->version == 3, "balance と版を保持するべきです");
}

// {
//   責務: [test_normalize_boundaries: 正規化の端点・切り詰め・欠損と0の区別を確かめる],
//   引数: なし,
//   戻り値: [なし],
//   処理: [1: min と max の端点が 0 と 1 になる] [2: 範囲外は 0 と 1 に切り詰める] [3: 値0は欠損と区別して 0 として残る] [4: 欠損と非有限は nullopt になる]
// }
void test_normalize_boundaries() {
    const fz::FeatureSpec spec = make_material();
    auto at_min = fz::normalize_feature(spec, -10.0);
    auto at_max = fz::normalize_feature(spec, 10.0);
    auto middle = fz::normalize_feature(spec, 0.0);
    expect(at_min && near(*at_min, 0.0), "min は 0 になるべきです");
    expect(at_max && near(*at_max, 1.0), "max は 1 になるべきです");
    expect(middle && near(*middle, 0.5), "中央の値は 0.5 になるべきです");

    auto below = fz::normalize_feature(spec, -50.0);
    auto above = fz::normalize_feature(spec, 50.0);
    expect(below && near(*below, 0.0), "範囲より小さい値は 0 に切り詰めるべきです");
    expect(above && near(*above, 1.0), "範囲より大きい値は 1 に切り詰めるべきです");

    // 値0は欠損ではない（この仕様では 0 は中央、別の仕様では 0 が下限）
    auto zero_floor = fz::make_feature_spec("手数", "手", 0.0, 100.0, false, 1);
    expect(zero_floor.has_value(), "手数の仕様は作れるべきです");
    auto zero = fz::normalize_feature(*zero_floor, 0.0);
    expect(zero.has_value() && near(*zero, 0.0), "値0は欠損ではなく 0 として返るべきです");

    expect(!fz::normalize_feature(spec, std::nullopt).has_value(), "欠損は nullopt であるべきです");
    expect(!fz::normalize_feature(spec, std::numeric_limits<double>::quiet_NaN()).has_value(),
           "NaN は欠損扱いで nullopt であるべきです");
    expect(!fz::normalize_feature(spec, std::numeric_limits<double>::infinity()).has_value(),
           "無限大は欠損扱いで nullopt であるべきです");
}

// {
//   責務: [test_mover_view: 先後反転が先後差の特徴にだけ働き、端点で保たれることを確かめる],
//   引数: なし,
//   戻り値: [なし],
//   処理: [1: 先手番は値をそのまま返す] [2: 後手番の先後差は範囲の中心に対して反転する] [3: 反転の端点は入れ替わる] [4: 先後に依らない特徴は反転しない] [5: 欠損は nullopt のまま]
// }
void test_mover_view() {
    const fz::FeatureSpec material = make_material();
    auto sente = fz::view_for_mover(material, fz::Side::Sente, 3.0);
    expect(sente && near(*sente, 3.0), "先手番は値をそのまま返すべきです");

    auto gote = fz::view_for_mover(material, fz::Side::Gote, 3.0);
    expect(gote && near(*gote, -3.0), "後手番の先後差は符号が反転するべきです");

    auto gote_min = fz::view_for_mover(material, fz::Side::Gote, -10.0);
    auto gote_max = fz::view_for_mover(material, fz::Side::Gote, 10.0);
    expect(gote_min && near(*gote_min, 10.0), "反転後の端点 min は max になるべきです");
    expect(gote_max && near(*gote_max, -10.0), "反転後の端点 max は min になるべきです");

    auto zero = fz::view_for_mover(material, fz::Side::Gote, 0.0);
    expect(zero && near(*zero, 0.0), "中央の値0は反転後も 0 であるべきです");

    auto count = fz::make_feature_spec("持駒", "枚", 0.0, 18.0, false, 1);
    expect(count.has_value(), "持駒の仕様は作れるべきです");
    auto count_gote = fz::view_for_mover(*count, fz::Side::Gote, 4.0);
    expect(count_gote && near(*count_gote, 4.0), "balance が偽の特徴は後手番でも反転しないべきです");

    expect(!fz::view_for_mover(material, fz::Side::Gote, std::nullopt).has_value(),
           "欠損は後手番でも nullopt であるべきです");
}

} // namespace

int main() {
    try {
        test_spec_validation();
        test_normalize_boundaries();
        test_mover_view();
    } catch (const std::exception& error) {
        std::cerr << "fuzzy_feature_spec_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "fuzzy_feature_spec_test passed\n";
    return 0;
}
