#include "kadoka/ai_technique/layer_update_contract.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::ai_technique::IntegratedComponent;
using kadoka::ai_technique::IntegratedUpdateInput;
using kadoka::ai_technique::RawUpdateInput;
using kadoka::ai_technique::UpdateLayer;
using kadoka::ai_technique::integrated_update;
using kadoka::ai_technique::raw_update;
using kadoka::ai_technique::td0_update;
using kadoka::ai_technique::update_layer_name;
using kadoka::ai_technique::weighted_td0_update;

void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void expect_near(double actual, double expected, const char* message) {
    expect(std::fabs(actual - expected) < 1e-12, message);
}

template <class Exception, class Fn> void expect_throw(Fn&& fn, const char* message) {
    try {
        fn();
    } catch (const Exception&) {
        return;
    }
    throw std::runtime_error(message);
}

// 手計算: value 0、target 1、学習率 0.5、重み 0.5 なら 0 + 0.25 × (1 - 0) = 0.25。
void test_raw_by_hand() {
    const auto out = raw_update(RawUpdateInput{0.0, 1.0, 0.5, 0.5});
    expect_near(out.value, 0.25, "raw update by hand");
    expect_near(raw_update(RawUpdateInput{0.0, 1.0, 0.5, 1.0}).value, 0.5, "raw update with weight 1");
    expect_near(raw_update(RawUpdateInput{0.3, 1.0, 0.5, 0.0}).value, 0.3, "raw weight 0 keeps the value");
}

// Raw 層は learning_updates.hpp の td0_update と、重み 1 で一致する。
void test_raw_matches_learning_updates() {
    const double values[] = {-2.0, -0.5, 0.0, 0.7, 3.0};
    const double targets[] = {-1.0, 0.0, 0.4, 2.5};
    const double steps[] = {0.1, 0.5, 1.0};
    for (const double value : values) {
        for (const double target : targets) {
            for (const double step : steps) {
                expect_near(raw_update(RawUpdateInput{value, target, step, 1.0}).value,
                            td0_update(value, target, step),
                            "raw update must match td0_update at weight 1");
                expect_near(raw_update(RawUpdateInput{value, target, step, 0.6}).value,
                            weighted_td0_update(value, target, step, 0.6),
                            "raw update must match weighted_td0_update");
            }
        }
    }
}

// 手計算: 構成要素 {0 採用, 1 不採用}、教師値 2、学習率 0.5、重み 1。
// 予測は更新前の平均 (0 + 1) / 2 = 0.5。採用の 0 は 0 + 0.5 × 2 = 1、不採用の 1 は変わらない。
// 重み 0.5 なら採用の値は 0 + 0.25 × 2 = 0.5。
void test_integrated_by_hand() {
    const std::vector<IntegratedComponent> components{{0.0, true}, {1.0, false}};
    const auto full = integrated_update(IntegratedUpdateInput{components, 2.0, 0.5, 1.0});
    expect_near(full.prediction, 0.5, "integrated prediction is the mean before update");
    expect(full.component_values.size() == 2, "integrated keeps the component count");
    expect_near(full.component_values[0], 1.0, "included component is updated");
    expect_near(full.component_values[1], 1.0, "excluded component is unchanged");

    const auto half = integrated_update(IntegratedUpdateInput{components, 2.0, 0.5, 0.5});
    expect_near(half.component_values[0], 0.5, "included component with weight 0.5");
    expect_near(half.component_values[1], 1.0, "excluded component stays with weight 0.5");
}

// 採用されない構成要素は、どの重みでも値が変わらない。
void test_integrated_excluded_never_changes() {
    const std::vector<IntegratedComponent> components{{0.4, false}, {-0.8, false}};
    const auto out = integrated_update(IntegratedUpdateInput{components, 3.0, 1.0, 1.0});
    expect_near(out.component_values[0], 0.4, "excluded value 0 unchanged");
    expect_near(out.component_values[1], -0.8, "excluded value 1 unchanged");
}

// 合成データ: 採用された構成要素は一定の教師値へ収束する。
void test_integrated_converges_on_synthetic_target() {
    std::vector<IntegratedComponent> components{{0.0, true}, {5.0, true}};
    for (int step = 0; step < 200; ++step) {
        const auto out = integrated_update(IntegratedUpdateInput{components, 1.5, 0.2, 1.0});
        for (std::size_t i = 0; i < components.size(); ++i) {
            components[i].value = out.component_values[i];
        }
    }
    expect(std::fabs(components[0].value - 1.5) < 1e-6, "component 0 converges to the target");
    expect(std::fabs(components[1].value - 1.5) < 1e-6, "component 1 converges to the target");
}

void test_layer_names() {
    expect(update_layer_name(UpdateLayer::raw) == "raw", "raw layer name");
    expect(update_layer_name(UpdateLayer::integrated) == "integrated", "integrated layer name");
}

void test_rejections() {
    expect_throw<std::invalid_argument>(
        [] { raw_update(RawUpdateInput{0.0, 1.0, 0.5, -0.1}); }, "raw weight below 0 must be rejected");
    expect_throw<std::invalid_argument>(
        [] { raw_update(RawUpdateInput{0.0, 1.0, 0.5, 1.5}); }, "raw weight above 1 must be rejected");
    expect_throw<std::invalid_argument>(
        [] { raw_update(RawUpdateInput{0.0, 1.0, 0.0, 0.5}); }, "raw step size 0 must be rejected");
    expect_throw<std::invalid_argument>(
        [] { raw_update(RawUpdateInput{0.0, std::nan(""), 0.5, 0.5}); }, "raw NaN target must be rejected");
    expect_throw<std::invalid_argument>(
        [] { integrated_update(IntegratedUpdateInput{{}, 1.0, 0.5, 0.5}); }, "empty components must be rejected");
    expect_throw<std::invalid_argument>(
        [] { integrated_update(IntegratedUpdateInput{{{0.0, true}}, 1.0, 0.5, 2.0}); },
        "integrated weight above 1 must be rejected");
    expect_throw<std::invalid_argument>(
        [] { integrated_update(IntegratedUpdateInput{{{0.0, false}}, 1.0, 1.5, 0.5}); },
        "integrated step size above 1 must be rejected even when excluded");
    expect_throw<std::invalid_argument>(
        [] { integrated_update(IntegratedUpdateInput{{{std::nan(""), true}}, 1.0, 0.5, 0.5}); },
        "integrated NaN component value must be rejected");
}

} // namespace

int main() {
    try {
        test_raw_by_hand();
        test_raw_matches_learning_updates();
        test_integrated_by_hand();
        test_integrated_excluded_never_changes();
        test_integrated_converges_on_synthetic_target();
        test_layer_names();
        test_rejections();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_ai_technique_layer_update_contract_test passed\n";
    return 0;
}
