#undef NDEBUG
#include "kadoka/pure_reference/technique_manifest.hpp"

#include <cassert>
#include <stdexcept>

using namespace kadoka::pure_reference;

/*
{
  "責務": "main: manifest・identity・登録契約・公平比較・dashboard・regressionを検証する",
  "戻り値": "成功時0"
}
*/
int main() {
    auto batch = initial_pure_batch();
    assert(batch.size() == 5);
    for (const auto& m : batch)
        assert(validate_technique_manifest(m).empty());

    // identity は設定で変わり、順序や表示名に依存しない
    auto a = batch[0];
    auto b = a;
    b.helper_components = {"standard_evaluator", "legal_move_generator", "game_adapter"};
    assert(make_participant(a).id == make_participant(b).id);
    b.inference_budget = "other_budget";
    assert(!(make_participant(a).id == make_participant(b).id));

    // 不正 manifest
    auto bad = a;
    bad.technique_id = "official_x";
    assert(!validate_technique_manifest(bad).empty());
    bad = a;
    bad.disabled_components.push_back("game_adapter");
    assert(!validate_technique_manifest(bad).empty());
    bad = a;
    bad.deterministic = false;
    bad.seed.clear();
    assert(!validate_technique_manifest(bad).empty());

    // provenance
    const auto prov = make_provenance(a);
    assert(prov.source_family == "technique_reference" && validate_provenance(prov).empty());
    assert(!validate_provenance({"x", "pure_a", "h"}).empty());

    // League 契約
    kadoka::best::ParticipantRegistry registry;
    assert(register_initial_batch(registry).size() == 5 && registry.participants().size() == 5);
    bool threw = false;
    try {
        register_for_league(registry, batch[0]);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    assert(threw);
    auto minimal = a;
    minimal.tier = TechniqueTier::minimal;
    minimal.technique_id = "pure_minimal_case";
    threw = false;
    try {
        register_for_league(registry, minimal);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    assert(threw);
    auto early = a;
    early.technique_id = "pure_early_case";
    early.stage = RegistryStage::minimal_available;
    threw = false;
    try {
        register_for_league(registry, early);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    assert(threw);

    // training-only 比較と公平計算
    auto treat = a;
    treat.technique_id = "pure_novelty_search";
    treat.training_only = true;
    treat.checkpoint = "ckpt_novelty";
    auto control = treat;
    control.training_only = false;
    control.checkpoint = "ckpt_base";
    const FairComputeSpec spec{"nnue_small", "1M", "10gpuh", "100", "gpu0"};
    assert(validate_training_only_pair(treat, control, spec, spec).empty());
    auto spec2 = spec;
    spec2.train_compute = "20gpuh";
    assert(!validate_training_only_pair(treat, control, spec, spec2).empty());
    assert(!validate_training_only_pair(control, control, spec, spec).empty());

    // fair-compute: 5項目すべての一致を個別に検査する
    assert(validate_fair_compute(spec, spec).empty());
    assert(validate_fair_compute(spec, spec2).size() == 1);
    auto spec3 = spec;
    spec3.hardware = "gpu1";
    spec3.inference_time_ms = "200";
    assert(validate_fair_compute(spec, spec3).size() == 2);

    // dashboard と regression
    const auto rows = build_dashboard({{"pure_a", "official_x", true, 6, 2, 2}, {"pure_a", "pure_b", false, 1, 1, 0}});
    assert(rows.size() == 1 && rows[0].official_games == 10 && rows[0].official_win_rate == 0.7);
    assert(rows[0].pure_games == 2 && rows[0].pure_win_rate == 0.5);
    assert(render_dashboard(rows).find("pure_a") != std::string::npos);
    assert(detect_regression(0.6, 0.4, 100, 0.1, 50));
    assert(!detect_regression(0.6, 0.55, 100, 0.1, 50));
    assert(!detect_regression(0.6, 0.1, 10, 0.1, 50));
    return 0;
}
