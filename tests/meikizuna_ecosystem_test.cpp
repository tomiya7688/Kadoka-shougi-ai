#include "kadoka/meikizuna/ecosystem.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

namespace meikizuna = kadoka::meikizuna;

// 成功した検証の件数。
int g_checks = 0;

/* {
  "責務": "[check: 1件の検証結果を数え、失敗時は理由付きで例外にする]",
  "引数": "[condition: 成立を期待する条件] [label: 失敗時に表示する検証名]",
  "副作用": "[g_checks を1増やす]",
  "エラー": "[条件が偽のとき std::runtime_error]"
} */
void check(bool condition, const char* label) {
    ++g_checks;
    if (!condition)
        throw std::runtime_error(std::string("check failed: ") + label);
}

/* {
  "責務": "[make_features: 形質の数と同じ特徴量を作る]",
  "引数": "[value: 全ての特徴量に入れる値] [first: 先頭の特徴量]",
  "戻り値": "[features: 候補手の特徴量]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
meikizuna::MoveFeatures make_features(double value, double first) {
    meikizuna::MoveFeatures features;
    features.values.fill(value);
    features.values[0] = first;
    return features;
}

/* {
  "責務": "[make_single_organism_state: 1個体だけの生態系を作る（個体の方策を試験で固定するため）]",
  "引数": "[trait0: 先頭の形質の値]",
  "戻り値": "[state: 1個体の生態系]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
meikizuna::EcosystemState make_single_organism_state(double trait0) {
    meikizuna::EcosystemState state;
    state.rng_state = 1;
    meikizuna::Organism organism;
    organism.id = 1;
    organism.parent_id = 1;
    organism.species = meikizuna::SpeciesId::Attacker;
    organism.genome.traits.fill(0.0);
    organism.genome.traits[0] = trait0;
    organism.energy = 1.0;
    state.population.push_back(organism);
    state.next_id = 2;
    return state;
}

/* {
  "責務": "[run_games: 同じ入力列で指定手数だけ反映し、最後の状態を返す]",
  "処理": "[1: 候補手を固定し、各手で採点・選択・反映を繰り返す] [2: 結果の差は手番の添字から決める]",
  "引数": "[manifest: 初期集団の版と seed] [config: 数値の設定] [turns: 反映する手数] [outcome_sign: 結果の符号（1 または -1）]",
  "戻り値": "[state: 最後の生態系]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
meikizuna::EcosystemState run_games(const meikizuna::InitialPopulationManifest& manifest,
                                    const meikizuna::EcoConfig& config, int turns, double outcome_sign) {
    auto state = meikizuna::build_starter_state(manifest, config);
    const std::vector<meikizuna::MoveFeatures> candidates{make_features(0.2, 0.9), make_features(0.5, 0.1),
                                                          make_features(0.4, 0.4)};
    const std::vector<double> base{0.0, 0.0, 0.0};
    for (int turn = 0; turn < turns; ++turn) {
        const auto decision = meikizuna::evaluate_candidates(state, candidates, base, config);
        const double outcome = outcome_sign * (0.5 + 0.5 * std::sin(static_cast<double>(turn)));
        meikizuna::commit_transition(state, candidates, decision, outcome, config);
    }
    return state;
}

/* {
  "責務": "[test_species_names_are_distinct: 種の機械名が空でなく互いに異なる]",
  "処理": "[1: 全ての種の名前を集め、空でないことと重複が無いことを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[検証件数を増やす]",
  "エラー": "[検証が失敗した時は例外]"
} */
void test_species_names_are_distinct() {
    std::vector<std::string> names;
    for (std::size_t i = 0; i < meikizuna::kSpeciesCount; ++i)
        names.emplace_back(meikizuna::species_name(static_cast<meikizuna::SpeciesId>(i)));
    for (std::size_t i = 0; i < names.size(); ++i) {
        check(!names[i].empty(), "species name is not empty");
        for (std::size_t j = i + 1; j < names.size(); ++j)
            check(names[i] != names[j], "species names are distinct");
    }
}

/* {
  "責務": "[test_starter_population_has_minimum_per_species: 初期集団が種の最低数と初期個体数を満たす]",
  "処理": "[1: 個体数が max(initial_size, 種数×最低数) になるか確かめる] [2: 全種が最低数以上いるか確かめる] [3: 種子銀行が初期集団と同じか確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[検証件数を増やす]",
  "エラー": "[検証が失敗した時は例外]"
} */
void test_starter_population_has_minimum_per_species() {
    meikizuna::InitialPopulationManifest manifest;
    meikizuna::EcoConfig config;
    const auto state = meikizuna::build_starter_state(manifest, config);
    check(state.population.size() == manifest.initial_size, "starter size equals initial_size");

    std::array<std::size_t, meikizuna::kSpeciesCount> counts{};
    for (const auto& organism : state.population)
        counts[static_cast<std::size_t>(organism.species)] += 1;
    for (const std::size_t count : counts)
        check(count >= config.min_per_species, "every species meets min_per_species");
    check(state.seed_bank.size() == state.population.size(), "seed bank holds the starter population");

    // 初期個体数が種の最低数を下回る時は、最低数まで増やす。
    meikizuna::InitialPopulationManifest small;
    small.initial_size = 1;
    const auto minimum = meikizuna::build_starter_state(small, config);
    check(minimum.population.size() == meikizuna::kSpeciesCount * config.min_per_species,
          "starter grows to the minimum total");
}

/* {
  "責務": "[test_evaluate_selects_by_eco_vote_and_floor: EcoVote で選び、基本評価の下限で候補を絞る]",
  "処理": "[1: 形質0だけを見る個体で、特徴量の大きい手が選ばれるか確かめる] [2: 基本評価の下限で、下限外の手が選ばれないか確かめる] [3: 状態が変わらないか確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[検証件数を増やす]",
  "エラー": "[検証が失敗した時は例外]"
} */
void test_evaluate_selects_by_eco_vote_and_floor() {
    const auto state = make_single_organism_state(1.0);
    meikizuna::EcoConfig config;
    const std::vector<meikizuna::MoveFeatures> candidates{make_features(0.0, 0.1), make_features(0.0, 0.9)};

    const auto free = meikizuna::evaluate_candidates(state, candidates, {}, config);
    check(free.selected_index == 1, "pure ecology selects the higher score");
    check(free.safe_candidates.size() == 2, "without base scores every candidate is safe");

    const std::vector<double> base{10.0, 0.0};
    const auto floored = meikizuna::evaluate_candidates(state, candidates, base, config);
    check(floored.selected_index == 0, "base floor removes the candidate below the best base");
    check(floored.safe_candidates.size() == 1 && floored.safe_candidates[0] == 0,
          "only the floor-passing move is safe");
    check(state.turn == 0 && state.population.size() == 1, "evaluation does not change the state");
}

/* {
  "責務": "[test_evaluate_rejects_bad_input: 候補が空や基本評価の長さが違う入力を拒否する]",
  "処理": "[1: 候補が空の時に例外を投げるか確かめる] [2: 基本評価の長さが違う時に例外を投げるか確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[検証件数を増やす]",
  "エラー": "[検証が失敗した時は例外]"
} */
void test_evaluate_rejects_bad_input() {
    const auto state = make_single_organism_state(1.0);
    meikizuna::EcoConfig config;
    bool threw = false;
    try {
        (void)meikizuna::evaluate_candidates(state, {}, {}, config);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "empty candidates throw");

    const std::vector<meikizuna::MoveFeatures> candidates{make_features(0.0, 0.1), make_features(0.0, 0.2)};
    const std::vector<double> wrong{1.0};
    threw = false;
    try {
        (void)meikizuna::evaluate_candidates(state, candidates, wrong, config);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "base size mismatch throws");
}

/* {
  "責務": "[test_commit_rejects_mismatch: 選択の添字が範囲外、または決定と個体数が合わない時に例外を投げる]",
  "処理": "[1: 選択の添字が範囲外の時に例外を投げるか確かめる] [2: 個体数が違う決定の時に例外を投げるか確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[検証件数を増やす]",
  "エラー": "[検証が失敗した時は例外]"
} */
void test_commit_rejects_mismatch() {
    auto state = make_single_organism_state(1.0);
    meikizuna::EcoConfig config;
    const std::vector<meikizuna::MoveFeatures> candidates{make_features(0.0, 0.1)};
    auto decision = meikizuna::evaluate_candidates(state, candidates, {}, config);

    decision.selected_index = 5;
    bool threw = false;
    try {
        meikizuna::commit_transition(state, candidates, decision, 0.0, config);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "selected index out of range throws");

    decision.selected_index = 0;
    decision.proposals.push_back(0);
    threw = false;
    try {
        meikizuna::commit_transition(state, candidates, decision, 0.0, config);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "decision size mismatch throws");
}

/* {
  "責務": "[test_seed_replay_is_deterministic: 同じ seed と同じ入力は同じ生態系になり、seed が違えば別になる]",
  "処理": "[1: 同じ条件で2回走らせ、指紋が一致するか確かめる] [2: seed を変えた時に指紋が変わるか確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[検証件数を増やす]",
  "エラー": "[検証が失敗した時は例外]"
} */
void test_seed_replay_is_deterministic() {
    meikizuna::InitialPopulationManifest manifest;
    meikizuna::EcoConfig config;
    const auto first = run_games(manifest, config, 80, 1.0);
    const auto second = run_games(manifest, config, 80, 1.0);
    check(meikizuna::state_fingerprint(first) == meikizuna::state_fingerprint(second), "same seed replays");

    meikizuna::InitialPopulationManifest other = manifest;
    other.seed = manifest.seed + 1;
    const auto different = run_games(other, config, 80, 1.0);
    check(meikizuna::state_fingerprint(first) != meikizuna::state_fingerprint(different), "other seed differs");
}

/* {
  "責務": "[test_population_cap_and_bounded_traits: 上限を超えず、形質が [0, 1] に収まる]",
  "処理": "[1: 上限を小さくして長く走らせ、毎手の個体数が上限以下か確かめる] [2: 最後の形質が [0, 1] に収まるか確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[検証件数を増やす]",
  "エラー": "[検証が失敗した時は例外]"
} */
void test_population_cap_and_bounded_traits() {
    meikizuna::InitialPopulationManifest manifest;
    meikizuna::EcoConfig config;
    config.population_cap = 16;
    config.birth_threshold = 0.6;
    auto state = meikizuna::build_starter_state(manifest, config);
    const std::vector<meikizuna::MoveFeatures> candidates{make_features(0.2, 0.9), make_features(0.5, 0.1)};
    bool within_cap = true;
    for (int turn = 0; turn < 300; ++turn) {
        const auto decision = meikizuna::evaluate_candidates(state, candidates, {}, config);
        meikizuna::commit_transition(state, candidates, decision, 1.0, config);
        within_cap = within_cap && state.population.size() <= config.population_cap;
    }
    check(within_cap, "population never exceeds the cap");

    bool bounded = true;
    for (const auto& organism : state.population)
        for (const double trait : organism.genome.traits)
            bounded = bounded && trait >= 0.0 && trait <= 1.0;
    check(bounded, "traits stay within [0, 1]");
}

/* {
  "責務": "[test_birth_death_and_lineage: 良い結果で繁殖が起き、悪い結果で死亡が起き、子は親の id を持つ]",
  "処理": "[1: 結果が正の走らせで Birth が出るか確かめる] [2: 結果が負の走らせで Death が出るか確かめる] [3: Birth の親が個体の系譜として記録されるか確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[検証件数を増やす]",
  "エラー": "[検証が失敗した時は例外]"
} */
void test_birth_death_and_lineage() {
    meikizuna::InitialPopulationManifest manifest;
    meikizuna::EcoConfig config;

    bool births = false;
    bool lineage_ok = true;
    auto state = meikizuna::build_starter_state(manifest, config);
    const std::vector<meikizuna::MoveFeatures> candidates{make_features(0.2, 0.9), make_features(0.5, 0.1)};
    for (int turn = 0; turn < 40; ++turn) {
        const auto decision = meikizuna::evaluate_candidates(state, candidates, {}, config);
        meikizuna::commit_transition(state, candidates, decision, 1.0, config);
        for (const auto& event : state.events) {
            if (event.kind != meikizuna::LifeEventKind::Birth)
                continue;
            births = true;
            lineage_ok = lineage_ok && event.parent_id != event.id && event.parent_id != 0;
        }
    }
    check(births, "positive results produce births");
    check(lineage_ok, "births record a parent different from the child");

    bool deaths = false;
    auto dying = meikizuna::build_starter_state(manifest, config);
    for (int turn = 0; turn < 120; ++turn) {
        const auto decision = meikizuna::evaluate_candidates(dying, candidates, {}, config);
        meikizuna::commit_transition(dying, candidates, decision, -1.0, config);
        for (const auto& event : dying.events)
            deaths = deaths || event.kind == meikizuna::LifeEventKind::Death;
    }
    check(deaths, "negative results produce deaths");
}

/* {
  "責務": "[test_extinction_restores_from_seed_bank: 全滅した時は種子銀行から復元し、Restore を記録する]",
  "処理": "[1: 個体を空にして反映し、個体が戻るか確かめる] [2: Restore の出来事が記録されるか確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[検証件数を増やす]",
  "エラー": "[検証が失敗した時は例外]"
} */
void test_extinction_restores_from_seed_bank() {
    meikizuna::InitialPopulationManifest manifest;
    meikizuna::EcoConfig config;
    auto state = meikizuna::build_starter_state(manifest, config);
    const std::size_t seed_size = state.seed_bank.size();
    state.population.clear();

    const std::vector<meikizuna::MoveFeatures> candidates{make_features(0.0, 0.1)};
    const auto decision = meikizuna::evaluate_candidates(state, candidates, {}, config);
    meikizuna::commit_transition(state, candidates, decision, 0.0, config);

    check(state.population.size() == seed_size, "extinction restores the seed bank");
    bool restore_event = false;
    for (const auto& event : state.events)
        restore_event = restore_event || event.kind == meikizuna::LifeEventKind::Restore;
    check(restore_event, "restore is recorded as an event");
}

/* {
  "責務": "[test_biodiversity_metrics: 多様性の指標が初期集団と単一種で期待どおりの値になる]",
  "処理": "[1: 初期集団で7種が残り、単一種崩壊でないか確かめる] [2: 1体だけの集団で単一種崩壊と Shannon 0 になるか確かめる] [3: 空の集団で全種が絶滅と記録されるか確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[検証件数を増やす]",
  "エラー": "[検証が失敗した時は例外]"
} */
void test_biodiversity_metrics() {
    meikizuna::InitialPopulationManifest manifest;
    meikizuna::EcoConfig config;
    const auto starter = meikizuna::build_starter_state(manifest, config);
    const auto metrics = meikizuna::compute_biodiversity(starter, config);
    check(metrics.richness == meikizuna::kSpeciesCount, "starter has every species");
    check(metrics.extinct_species == 0, "starter has no extinct species");
    check(!metrics.monoculture_collapse, "starter is not a monoculture");
    check(metrics.shannon > 0.0 && metrics.genome_diversity > 0.0, "starter has positive diversity");

    const auto single = make_single_organism_state(0.5);
    const auto one = meikizuna::compute_biodiversity(single, config);
    check(one.monoculture_collapse, "single species is a monoculture collapse");
    check(std::abs(one.shannon) < 1e-12, "single species has zero Shannon index");

    meikizuna::EcosystemState empty;
    check(meikizuna::compute_biodiversity(empty, config).extinct_species == meikizuna::kSpeciesCount,
          "empty ecosystem has every species extinct");
}

} // namespace

/* {
  "責務": "[main: 生態系の試験を全て実行し、件数を表示する]",
  "引数": "[なし]",
  "戻り値": "[exit_code: 全て成功なら0]",
  "副作用": "[標準出力へ結果を表示する]",
  "エラー": "[検証が失敗した時は1を返す]"
} */
int main() {
    try {
        test_species_names_are_distinct();
        test_starter_population_has_minimum_per_species();
        test_evaluate_selects_by_eco_vote_and_floor();
        test_evaluate_rejects_bad_input();
        test_commit_rejects_mismatch();
        test_seed_replay_is_deterministic();
        test_population_cap_and_bounded_traits();
        test_birth_death_and_lineage();
        test_extinction_restores_from_seed_bank();
        test_biodiversity_metrics();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    std::printf("meikizuna ecosystem tests passed: %d checks\n", g_checks);
    return 0;
}
