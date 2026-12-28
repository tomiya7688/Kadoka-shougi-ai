#include "kadoka/technique_reference/reference_ai.hpp"

#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

namespace tr = kadoka::technique_reference;

int failures = 0;

/* {
  "責務": "[check: 条件が偽なら失敗を記録する]",
  "引数": "[ok: 条件] [name: 検査名]",
  "副作用": "[failures を増やし標準エラーへ出力する]"
} */
void check(bool ok, const char* name) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", name);
        ++failures;
    }
}

/* {
  "責務": "[throws_invalid: 処理が invalid_argument を投げるか調べる]",
  "引数": "[action: 処理]",
  "戻り値": "[thrown: 投げたら true]"
} */
template <typename Action> bool throws_invalid(Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/* {
  "責務": "[hash_of: 試験用の sha256 形式の値を作る]",
  "引数": "[digit: 繰り返す hex 文字]",
  "戻り値": "[hash: sha256:<64桁>]"
} */
std::string hash_of(char digit) {
    return "sha256:" + std::string(64, digit);
}

/* {
  "責務": "[sample: 有効な推論型 Reference の manifest を作る]",
  "戻り値": "[manifest: 試験用]"
} */
tr::ReferenceManifest sample() {
    tr::ReferenceManifest m;
    m.machine_name = "pure_novelty_search_v1";
    m.technique_id = "novelty_search";
    m.game = "shogi";
    m.model_backend = "linear";
    m.config_hash = hash_of('a');
    m.helper_components = {"legal_moves", "alpha_beta"};
    m.hardware = "cpu-x86";
    m.node_limit = 1000;
    m.time_limit_ms = 100;
    m.lineage = "Lehman and Stanley 2011";
    return m;
}

/* {
  "責務": "[trained: 学習専用 Technique の manifest を作る]",
  "引数": "[technique: 技法] [checkpoint: hex 文字]",
  "戻り値": "[manifest: 試験用]"
} */
tr::ReferenceManifest trained(const std::string& technique, char checkpoint) {
    auto m = sample();
    m.technique_id = technique;
    m.machine_name = "pure_" + technique + "_v1";
    m.mode = tr::TechniqueMode::training_only;
    m.training_source = "selfplay";
    m.checkpoint = hash_of(checkpoint);
    m.dataset_samples = 100;
    m.train_steps = 10;
    return m;
}

/* {
  "責務": "[test_manifest: manifest の検査規則を確かめる]"
} */
void test_manifest() {
    check(tr::validate_manifest(sample()).empty(), "valid sample");
    const auto invalid = [](auto change) {
        auto m = sample();
        change(m);
        return !tr::validate_manifest(m).empty();
    };
    check(invalid([](auto& m) { m.machine_name = "Yuna"; }), "official-like name");
    check(invalid([](auto& m) { m.machine_name = "pure_novelty_search_v2"; }), "version mismatch");
    check(invalid([](auto& m) { m.machine_name = "pure_novelty_searchx"; }), "other technique");
    check(!invalid([](auto& m) { m.machine_name = "pure_novelty_search_v1_shogi"; }), "suffix");
    check(invalid([](auto& m) { m.disabled_components = {"alpha_beta"}; }), "helper and disabled");
    check(invalid([](auto& m) { m.helper_components = {"novelty_search"}; }), "self component");
    check(invalid([](auto& m) { m.node_limit = m.time_limit_ms = 0; }), "no budget");
    check(invalid([](auto& m) { m.mode = tr::TechniqueMode::training_only; }), "training without checkpoint");
    check(invalid([](auto& m) { m.train_steps = 1; }), "steps without checkpoint");
    check(invalid([](auto& m) { m.lineage.clear(); }), "no lineage");
    check(invalid([](auto& m) { m.deterministic = false, m.seed = 1; }), "seed without determinism");
}

/* {
  "責務": "[test_identity_and_league: 個体ID、League 登録、到達段階を確かめる]"
} */
void test_identity_and_league() {
    const auto base = tr::make_participant(sample());
    auto reordered = sample();
    reordered.helper_components = {"alpha_beta", "legal_moves"};
    reordered.lineage = "other note";
    check(tr::make_participant(reordered).id == base.id, "id ignores order and lineage");
    const auto differs = [&base](auto change) {
        auto m = sample();
        change(m);
        return !(tr::make_participant(m).id == base.id);
    };
    check(differs([](auto& m) { m.time_limit_ms = 200; }), "time control changes id");
    check(differs([](auto& m) { m.config_hash = hash_of('b'); }), "config changes id");
    check(differs([](auto& m) { m.model_backend = "mlp"; }), "model changes id");
    check(differs([](auto& m) { m.tier = tr::Tier::tuned_pure; }), "tier changes id");
    check(differs([](auto& m) { m.helper_components.clear(); }), "helpers change id");

    kadoka::best::ParticipantRegistry registry;
    auto minimal = sample();
    minimal.tier = tr::Tier::minimal;
    check(throws_invalid([&] { tr::register_league_reference(registry, minimal); }), "minimal rejected");
    const std::vector<tr::ReferenceManifest> manifests{minimal, sample()};
    check(!tr::technique_status("novelty_search", manifests, registry).league_registered, "not yet registered");
    tr::register_league_reference(registry, sample());
    check(throws_invalid([&] { tr::register_league_reference(registry, sample()); }), "duplicate rejected");
    const auto status = tr::technique_status("novelty_search", manifests, registry);
    check(status.minimal_available && status.reference_available && status.league_registered &&
              !status.tuned_pure_available && !status.trained_checkpoint_available,
          "status");
}

/* {
  "責務": "[test_comparison: 学習専用比較と計算条件の規約を確かめる]"
} */
void test_comparison() {
    const auto treatment = trained("novelty_search", 'c');
    auto control = trained("standard_training", 'd');
    control.disabled_components = {"novelty_search"};
    check(tr::check_training_only_comparison(treatment, control).empty(), "controlled pair");
    check(tr::fair_compute_mismatches(treatment, control).empty(), "same compute");
    auto bigger = control;
    bigger.train_steps = 1000;
    check(tr::fair_compute_mismatches(treatment, bigger) == std::vector<std::string>{"train_steps"}, "steps differ");
    check(!tr::check_training_only_comparison(treatment, bigger).empty(), "unfair pair");
    auto same_checkpoint = control;
    same_checkpoint.checkpoint = treatment.checkpoint;
    check(!tr::check_training_only_comparison(treatment, same_checkpoint).empty(), "same checkpoint");
    check(!tr::check_training_only_comparison(treatment, treatment).empty(), "control role");
}

/* {
  "責務": "[test_provenance_and_preset: 出所の往復と Preset 接続を確かめる]"
} */
void test_provenance_and_preset() {
    const auto provenance = tr::make_provenance(sample());
    const auto text = tr::serialize_provenance(provenance);
    check(tr::deserialize_provenance(text) == provenance, "round trip");
    check(provenance.source_family == "technique_reference", "source family");
    check(throws_invalid([] { (void)tr::deserialize_provenance("{"); }), "broken JSON");
    check(throws_invalid([&] { (void)tr::deserialize_provenance(text.substr(0, text.size() - 1) + ",\"x\":1}"); }),
          "unknown field");
    auto wrong = text;
    wrong.replace(wrong.find("\"technique_reference\""), 21, "\"official\"");
    check(throws_invalid([&] { (void)tr::deserialize_provenance(wrong); }), "wrong family");

    kadoka::shogi::preset_catalog::PresetCatalog presets;
    check(!tr::check_preset_binding(sample(), presets).empty(), "missing preset");
    kadoka::shogi::preset_catalog::PresetEntry entry;
    entry.manifest.id = "novelty_search";
    entry.manifest.version = "1";
    entry.manifest.compatible_games = {"shogi"};
    entry.manifest.config = "{}";
    presets.register_preset(entry);
    check(tr::check_preset_binding(sample(), presets).empty(), "bound preset");
    auto chess = sample();
    chess.game = "chess";
    check(!tr::check_preset_binding(chess, presets).empty(), "unsupported game");
}

} // namespace

/* {
  "責務": "[main: 全試験を実行する]",
  "戻り値": "[code: 失敗があれば1]"
} */
int main() {
    test_manifest();
    test_identity_and_league();
    test_comparison();
    test_provenance_and_preset();
    return failures == 0 ? 0 : 1;
}
