#include "kadoka/insurance/insurance_policy.hpp"
#include "kadoka/insurance/pure_reference.hpp"
#include "kadoka/insurance/recovery_search_policy.hpp"

#include <cmath>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::insurance::AccidentScenario;
using kadoka::insurance::AccidentType;
using kadoka::insurance::CandidateInput;
using kadoka::insurance::InsuranceWeights;
using kadoka::insurance::PremiumTerms;
using kadoka::insurance::PureReferenceId;
using kadoka::insurance::RecoveryCategory;
using kadoka::insurance::RecoveryMoveKind;
using kadoka::insurance::RecoveryRoute;

/* {
  "責務": "[require: 条件が偽なら失敗理由を報告する]",
  "処理": "[1: 条件が偽なら runtime_error を送出する]",
  "引数": "[condition: 期待条件] [message: 失敗理由]",
  "戻り値": "[]",
  "エラー": "[期待条件が偽なら runtime_error]"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "[near: 2つの浮動小数が許容誤差内で等しいかを判定する]",
  "引数": "[a: 比較する値] [b: 比較する値]",
  "戻り値": "[equal: 差が1e-9以下なら true]"
} */
bool near(const double a, const double b) {
    return std::fabs(a - b) <= 1e-9;
}

/* {
  "責務": "[expect_invalid: 関数が invalid_argument を送出することを確かめる]",
  "処理": "[1: 関数を呼ぶ] [2: invalid_argument なら成功、それ以外や送出なしは失敗]",
  "引数": "[action: 呼び出す処理] [message: 失敗理由]",
  "戻り値": "[]"
} */
template <typename Action> void expect_invalid(Action action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": "[reference_fixture: 逃走路・偽の反撃・無保険の事故を含む固定の候補手を作る]",
  "処理": "[1: 事故Aは復旧経路が2種あり生還する] [2: 事故Bは経路があるが生還の下限未満（偽の保険）] [3: 事故Cは経路が無い（逃走路消失）] [4: 切り捨て分と保険料を置く]",
  "引数": "[なし]",
  "戻り値": "[candidate: 固定の候補手の入力]",
  "副作用": "[なし]",
  "補足": "[期待値は手計算で、補償0.0216・補償外0.35・保険つき評価-295.68（cp）。事故Aは経路2種（EscapeRoutes が2本でも1種）]"
} */
CandidateInput reference_fixture() {
    CandidateInput candidate;
    candidate.move_index = 3;
    candidate.primary_value = 150.0;
    candidate.premium = PremiumTerms{10.0, 20.0, 30.0, 40.0};
    candidate.dropped_weight = 0.05;
    candidate.accidents = {
        AccidentScenario{AccidentType::TacticalRefutation,
                         0.3,
                         -500.0,
                         200.0,
                         0.8,
                         0.9,
                         {RecoveryRoute{RecoveryCategory::EscapeRoutes, 0.5},
                          RecoveryRoute{RecoveryCategory::Counterplay, 0.4},
                          RecoveryRoute{RecoveryCategory::EscapeRoutes, 0.2}}},
        AccidentScenario{AccidentType::MajorPieceLoss,
                         0.2,
                         -2000.0,
                         -1500.0,
                         0.5,
                         1.0,
                         {RecoveryRoute{RecoveryCategory::Compensation, 0.6}}},
        AccidentScenario{AccidentType::KingAttack, 0.1, -3000.0, -100.0, 0.0, 1.0, {}},
    };
    return candidate;
}

/* {
  "責務": "[test_manifests: 6件の manifest と機械名の引きを確かめる]",
  "処理": "[1: 各識別子の機械名が pure_*_v1 で一意か確かめる] [2: 機械名から識別子へ戻せるか確かめる] [3: 未知の機械名は nullopt]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待と違えば runtime_error]"
} */
void test_manifests() {
    const PureReferenceId ids[] = {
        PureReferenceId::RecoveryValue, PureReferenceId::RecoveryDiversity, PureReferenceId::InsuranceCoverage,
        PureReferenceId::UninsuredTail, PureReferenceId::InsurancePremium,  PureReferenceId::InsuredSelector,
    };
    for (const PureReferenceId id : ids) {
        const auto& manifest = kadoka::insurance::pure_reference_manifest(id);
        require(manifest.machine_name.starts_with("pure_") && manifest.machine_name.ends_with("_v1"),
                "機械名が pure_*_v1 でない");
        require(manifest.implementation_version >= 1 && manifest.deterministic, "manifest の版か決定性が不正");
        require(manifest.helper_components.empty(), "本実装の補助部品は空であるべき");
        require(!manifest.forbidden_components.empty(), "統合版の禁止部品が書かれていない");
        const auto back = kadoka::insurance::pure_reference_from_machine_name(manifest.machine_name);
        require(back.has_value() && *back == id, "機械名から識別子へ戻らない");
    }
    require(!kadoka::insurance::pure_reference_from_machine_name("pure_unknown_v1").has_value(),
            "未知の機械名を受け入れている");
    expect_invalid([] { (void)kadoka::insurance::pure_reference_manifest(static_cast<PureReferenceId>(200)); },
                   "範囲外の識別子を拒否していない");
}

/* {
  "責務": "[test_reference_matches_policy: 固定フィクスチャで参照実装の値と統合版の build_policy が一致することを確かめる]",
  "処理": "[1: 参照実装の補償・尾部・保険料・保険つき評価を求める] [2: build_policy の結果と比べる] [3: 手計算の期待値とも比べる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[一致しなければ runtime_error]"
} */
void test_reference_matches_policy() {
    const CandidateInput candidate = reference_fixture();
    const InsuranceWeights weights{};
    const std::size_t max_routes = 4;
    const auto policy = kadoka::insurance::build_policy(candidate, weights, max_routes);

    const double coverage =
        kadoka::insurance::pure_reference_value(PureReferenceId::InsuranceCoverage, candidate, weights, max_routes);
    const double tail =
        kadoka::insurance::pure_reference_value(PureReferenceId::UninsuredTail, candidate, weights, max_routes);
    const double premium =
        kadoka::insurance::pure_reference_value(PureReferenceId::InsurancePremium, candidate, weights, max_routes);
    const double score =
        kadoka::insurance::pure_reference_value(PureReferenceId::InsuredSelector, candidate, weights, max_routes);
    require(near(coverage, policy.coverage) && near(coverage, 0.0216), "補償が統合版・手計算と一致しない");
    require(near(tail, policy.uninsured_tail) && near(tail, 0.35), "補償外の尾部が統合版・手計算と一致しない");
    require(near(premium, policy.premium) && near(premium, 100.0), "保険料が統合版と一致しない");
    require(near(score, policy.insured_score) && near(score, -295.68), "保険つき評価が統合版・手計算と一致しない");

    const double diversity =
        kadoka::insurance::pure_reference_value(PureReferenceId::RecoveryDiversity, candidate, weights, max_routes);
    const double gain =
        kadoka::insurance::pure_reference_value(PureReferenceId::RecoveryValue, candidate, weights, max_routes);
    require(near(diversity, 0.2), "重み付き多様性が手計算と一致しない");
    require(near(gain, 600.0), "重み付き復旧幅が手計算と一致しない");
}

/* {
  "責務": "[test_reference_empty_candidate: 事故の無い候補手で、保険料だけが減点される参照値を確かめる]",
  "処理": "[1: 事故を持たない候補を作る] [2: 補償・尾部・復旧幅が0、保険つき評価が基準から保険料を引いた値になることを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待と違えば runtime_error]"
} */
void test_reference_empty_candidate() {
    CandidateInput candidate;
    candidate.primary_value = 150.0;
    candidate.premium = PremiumTerms{10.0, 20.0, 30.0, 40.0};
    const InsuranceWeights weights{};
    require(
        near(kadoka::insurance::pure_reference_value(PureReferenceId::InsuranceCoverage, candidate, weights, 4), 0.0),
        "事故の無い候補の補償が0でない");
    require(near(kadoka::insurance::pure_reference_value(PureReferenceId::UninsuredTail, candidate, weights, 4), 0.0),
            "事故の無い候補の尾部が0でない");
    require(
        near(kadoka::insurance::pure_reference_value(PureReferenceId::InsuredSelector, candidate, weights, 4), 50.0),
        "事故の無い候補の保険つき評価が基準から保険料を引いた値でない");
}

/* {
  "責務": "[test_reference_rejects_invalid_inputs: 参照実装が範囲外の入力を拒否することを確かめる]",
  "処理": "[1: 経路の上限0を拒否する] [2: 事故の質量の超過を拒否する] [3: 非有限の基準評価を拒否する] [4: 未知の識別子を拒否する]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[拒否しなければ runtime_error]"
} */
void test_reference_rejects_invalid_inputs() {
    const CandidateInput candidate = reference_fixture();
    const InsuranceWeights weights{};
    expect_invalid(
        [&] { (void)kadoka::insurance::pure_reference_value(PureReferenceId::InsuredSelector, candidate, weights, 0); },
        "経路の上限0を拒否していない");
    CandidateInput over = candidate;
    over.accidents[0].accident_weight = 0.99;
    expect_invalid(
        [&] { (void)kadoka::insurance::pure_reference_value(PureReferenceId::UninsuredTail, over, weights, 4); },
        "事故の質量の超過を拒否していない");
    CandidateInput nan = candidate;
    nan.primary_value = std::nan("");
    expect_invalid(
        [&] { (void)kadoka::insurance::pure_reference_value(PureReferenceId::InsuredSelector, nan, weights, 4); },
        "非有限の基準評価を拒否していない");
    expect_invalid(
        [&] {
            (void)kadoka::insurance::pure_reference_value(static_cast<PureReferenceId>(200), candidate, weights, 4);
        },
        "未知の識別子を拒否していない");
}

/* {
  "責務": "[test_recovery_move_order: 復旧探索の候補手の優先順が仕様どおりで、同順位は元の順を保つことを確かめる]",
  "処理": "[1: 王の逃走が最優先、退避が最後になることを確かめる] [2: 同じ種類は生成順を保つことを確かめる] [3: 空の列は空の順を返す]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待と違えば runtime_error]"
} */
void test_recovery_move_order() {
    const RecoveryMoveKind kinds[] = {
        RecoveryMoveKind::Retreat,    RecoveryMoveKind::KingEscape,    RecoveryMoveKind::CounterCheck,
        RecoveryMoveKind::KingEscape, RecoveryMoveKind::ThreatRemoval,
    };
    const auto order = kadoka::insurance::order_recovery_moves(kinds);
    const std::vector<std::size_t> expected{1, 3, 4, 2, 0};
    require(order == expected, "復旧探索の優先順が仕様と一致しない");
    require(kadoka::insurance::order_recovery_moves(std::span<const RecoveryMoveKind>{}).empty(),
            "空の列の順が空でない");
    expect_invalid(
        [] {
            const RecoveryMoveKind bad[] = {static_cast<RecoveryMoveKind>(9)};
            (void)kadoka::insurance::order_recovery_moves(bad);
        },
        "範囲外の手の種類を拒否していない");
    require(kadoka::insurance::recovery_move_kind_name(RecoveryMoveKind::ExchangeSimplification) ==
                "ExchangeSimplification",
            "手の種類の名前が仕様と一致しない");
}

} // namespace

int main() {
    try {
        test_manifests();
        test_reference_matches_policy();
        test_reference_empty_candidate();
        test_reference_rejects_invalid_inputs();
        test_recovery_move_order();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_insurance_reference_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_insurance_reference_test passed\n";
    return 0;
}
