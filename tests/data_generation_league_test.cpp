#include "kadoka/datagen/league_config.hpp"

#include <cmath>
#include <cstdint>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

/* {
  "責務": "expect: 失敗した契約検証を位置と共にテスト失敗へ変換する",
  "引数": "condition: 成立を期待する条件 / message: 失敗理由",
  "処理": "条件が偽なら例外を送出する",
  "戻り値": "なし"
} */
void expect(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "expect_throws_invalid: 例外 std::invalid_argument が送出されることを確かめる",
  "引数": "action: 実行する処理 / message: 失敗理由",
  "処理": "処理を実行し、invalid_argument が出なければ失敗にする",
  "戻り値": "なし"
} */
template <typename Action> void expect_throws_invalid(Action action, const char* message) {
    try {
        static_cast<void>(action());
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": "expected_target_index: family 名から強める特徴の添字を返す（テスト用の固定表）",
  "引数": "family: family 名",
  "戻り値": "対象特徴の添字。balanced と特殊規則は -1",
  "処理": "12 family の表を線形に探す。表は tools の既定表と同じ順で書く（#500）"
} */
int expected_target_index(const std::string& family) {
    const std::vector<std::pair<std::string, int>> table{
        {"dg_material", 0},  {"dg_king_safety", 1}, {"dg_mobility", 2}, {"dg_control", 3},
        {"dg_tactical", 4},  {"dg_balanced", -1},   {"dg_attack", 5},   {"dg_defense", 1},
        {"dg_promotion", 6}, {"dg_development", 7}, {"dg_drop", 8},     {"dg_endgame", 9},
    };
    for (const auto& [name, index] : table) {
        if (name == family)
            return index;
    }
    throw std::runtime_error("unknown family in test table");
}

} // namespace

/* {
  "責務": "main: 60参加者の構成・登録・重み・選択段階・検証を確認する",
  "引数": "なし",
  "戻り値": "全検証成功時0",
  "処理": "設定数と名前、登録の再現性と重複拒否、family重みと特徴fixture、選択段階と入力検証を順に検証する"
} */
int main() {
    using kadoka::datagen::EvalFeature;
    using kadoka::datagen::FeatureVector;
    using kadoka::datagen::LeagueParticipantConfig;
    using kadoka::datagen::SelectorLevel;
    using kadoka::datagen::SelectorParams;

    // 1. 設定の構成: 基本48体（12 family × 4段階）と特殊12体で計60件
    const auto configs = kadoka::datagen::league_configs();
    expect(configs.size() == 60, "league must contain exactly 60 participants");
    std::set<std::string> names;
    std::size_t special_count = 0;
    for (const auto& config : configs) {
        expect(names.insert(config.name).second, "participant names must be unique");
        if (config.special)
            ++special_count;
    }
    expect(special_count == 12, "league must contain 12 special participants");
    expect(names.count("dg_material_r0") == 1 && names.count("dg_endgame_r3") == 1,
           "base names must follow dg_<family>_r<n>");
    expect(names.count("dg_weight_mix") == 1 && names.count("dg_opening_mix") == 1,
           "special names must use the dg_ prefix");

    // 2. 登録: 60件が登録でき、同じ設定からは同じID集合になり、保存と復元で失われない
    kadoka::best::ParticipantRegistry registry;
    kadoka::datagen::register_league(registry);
    expect(registry.participants().size() == 60, "registry must hold all 60 league participants");
    kadoka::best::ParticipantRegistry second;
    kadoka::datagen::register_league(second);
    expect(second.participants().size() == 60, "second registry must hold 60 participants");
    for (const auto& [id, participant] : registry.participants()) {
        (void)participant;
        expect(second.find(kadoka::best::ParticipantId{id}) != nullptr,
               "the same league settings must give the same participant IDs");
    }
    const auto restored = kadoka::best::deserialize_registry(kadoka::best::serialize_registry(registry));
    expect(restored.participants().size() == 60, "serialized league must restore all participants");

    // 3. 重複登録は拒否され、既存の登録を壊さない
    bool duplicate_rejected = false;
    try {
        kadoka::datagen::register_league(registry);
    } catch (const std::invalid_argument&) {
        duplicate_rejected = true;
    }
    expect(duplicate_rejected, "registering the league twice must be rejected");
    expect(registry.participants().size() == 60, "a rejected duplicate must keep the registry unchanged");

    // 4. family重み: balanced は全特徴1、対象特徴だけ仮値3倍（#500）
    const auto balanced = kadoka::datagen::family_weights("dg_balanced");
    for (const double weight : balanced)
        expect(weight == 1.0, "balanced weights must all be 1");
    const auto attack = kadoka::datagen::family_weights("dg_attack");
    expect(attack[static_cast<std::size_t>(EvalFeature::attack)] == 3.0,
           "attack family must strengthen the attack feature");
    expect_throws_invalid([] { return kadoka::datagen::family_weights("dg_unknown"); },
                          "unknown family must be rejected");

    // 5. 特徴fixture: 候補Aは対象特徴のみ1.0、候補Bは別の特徴のみ1.2。
    //    balanced は Bを選び、対象特徴をもつ family は3倍のAを選ぶ（12 family すべて）
    for (const auto& config : configs) {
        if (config.selector != SelectorLevel::r0)
            continue;
        const int target = expected_target_index(config.family);
        const int other = (target < 0 ? 0 : (target + 1) % 10);
        FeatureVector candidate_a{};
        FeatureVector candidate_b{};
        if (target >= 0)
            candidate_a[static_cast<std::size_t>(target)] = 1.0;
        candidate_b[static_cast<std::size_t>(other)] = 1.2;
        const auto weights = kadoka::datagen::family_weights(config.family);
        const std::vector<double> scores{kadoka::datagen::weighted_score(candidate_a, weights),
                                         kadoka::datagen::weighted_score(candidate_b, weights)};
        const std::size_t chosen =
            kadoka::datagen::select_move_index(scores, kadoka::datagen::selector_params(SelectorLevel::r0), true, 1);
        const std::size_t expected = (target < 0) ? 1 : 0;
        expect(chosen == expected, "each family's feature must change the R0 choice in the fixture");
    }

    // 6. R0: 同点は最小添字。空・NaN・無限大は拒否
    const SelectorParams r0 = kadoka::datagen::selector_params(SelectorLevel::r0);
    expect(kadoka::datagen::select_move_index({0.5, 0.5, 0.1}, r0, false, 9) == 0,
           "R0 must choose the lowest index among ties");
    expect_throws_invalid([&] { return kadoka::datagen::select_move_index({}, r0, true, 1); },
                          "empty candidates rejected");
    expect_throws_invalid([&] { return kadoka::datagen::select_move_index({0.1, NAN}, r0, true, 1); },
                          "NaN score must be rejected");
    expect_throws_invalid([&] { return kadoka::datagen::select_move_index({INFINITY}, r0, true, 1); },
                          "infinite score must be rejected");

    // 7. R1〜R3: 未校正は拒否。帯の外の候補は選ばれない。温度0はsoftmaxで拒否
    expect_throws_invalid(
        [&] {
            return kadoka::datagen::select_move_index({1.0, 0.9}, kadoka::datagen::selector_params(SelectorLevel::r1),
                                                      false, 1);
        },
        "R1 must require calibrated scores");
    expect_throws_invalid(
        [&] {
            return kadoka::datagen::select_move_index({1.0, 0.9}, SelectorParams{SelectorLevel::r2, 1.5, 0.0}, true, 1);
        },
        "zero temperature must be rejected for R2");
    expect_throws_invalid(
        [&] {
            return kadoka::datagen::select_move_index({1.0, 0.9}, SelectorParams{SelectorLevel::r1, -1.0, 0.2}, true,
                                                      1);
        },
        "negative band must be rejected");

    // R2: 帯 1.5 の外（差 2.0）は候補にならず、常に最善を選ぶ
    for (std::uint64_t seed = 0; seed < 200; ++seed) {
        expect(kadoka::datagen::select_move_index({0.0, -2.0}, kadoka::datagen::selector_params(SelectorLevel::r2),
                                                  true, seed) == 0,
               "candidates outside the band must never be chosen");
    }

    // R1: 帯内の2候補だけが選ばれ、両方が現れる。同じ seed は同じ結果
    bool first_seen = false;
    bool second_seen = false;
    for (std::uint64_t seed = 0; seed < 500; ++seed) {
        const std::size_t chosen = kadoka::datagen::select_move_index(
            {1.0, 0.9, 0.2}, kadoka::datagen::selector_params(SelectorLevel::r1), true, seed);
        expect(chosen == 0 || chosen == 1, "R1 must choose only candidates inside the band");
        first_seen = first_seen || chosen == 0;
        second_seen = second_seen || chosen == 1;
        const std::size_t again = kadoka::datagen::select_move_index(
            {1.0, 0.9, 0.2}, kadoka::datagen::selector_params(SelectorLevel::r1), true, seed);
        expect(again == chosen, "the same seed must reproduce the same choice");
    }
    expect(first_seen && second_seen, "R1 softmax must reach both candidates inside the band");

    // R3: 帯3.0の内側は一様に抽出され、帯の外（差6）は選ばれない
    bool r3_first = false;
    bool r3_second = false;
    for (std::uint64_t seed = 0; seed < 500; ++seed) {
        const std::size_t chosen = kadoka::datagen::select_move_index(
            {1.0, 0.0, -5.0}, kadoka::datagen::selector_params(SelectorLevel::r3), true, seed);
        expect(chosen == 0 || chosen == 1, "R3 must exclude candidates outside the band");
        r3_first = r3_first || chosen == 0;
        r3_second = r3_second || chosen == 1;
    }
    expect(r3_first && r3_second, "R3 must reach every candidate inside the band");

    // 8. 特殊12体は balanced を基準にし、R2 の選択段階をもつ
    std::size_t special_r2 = 0;
    for (const auto& config : configs) {
        if (config.special) {
            expect(config.family == "dg_balanced" && config.selector == SelectorLevel::r2,
                   "special participants must use balanced with R2");
            ++special_r2;
        }
    }
    expect(special_r2 == 12, "all special participants must use the balanced R2 base");

    return 0;
}
