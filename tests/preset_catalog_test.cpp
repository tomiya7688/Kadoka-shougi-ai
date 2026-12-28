#include "kadoka/preset_catalog/preset_catalog.hpp"
#include "kadoka/preset_checkpoint/preset_checkpoint_store.hpp"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;

namespace {

// 失敗した検査の件数。
int g_failures = 0;

/*
{
  "責務": {
    "check": "条件を1件検査し、失敗なら説明を表示して件数を増やす"
  },
  "引数": { "ok": "検査する条件の結果", "what": "検査内容の説明" },
  "戻り値": {}
}
*/
void check(bool ok, const std::string& what) {
    if (!ok) {
        ++g_failures;
        std::fprintf(stderr, "FAILED: %s\n", what.c_str());
    }
}

/*
{
  "責務": {
    "make_preset": "テスト用の Technique Preset を作る"
  },
  "引数": { "id": "Technique ID", "learning": "学習の扱い", "caps": "必要な機能", "heavy": "重い config（空可）" },
  "戻り値": { "entry": "Preset" }
}
*/
preset_catalog::PresetEntry make_preset(const std::string& id, ai_package::LearningMode learning,
                                        std::vector<std::string> caps, const std::string& heavy) {
    preset_catalog::PresetEntry e;
    e.manifest.id = id;
    e.manifest.version = "1";
    e.manifest.compatible_games = {"shogi"};
    e.manifest.required_capabilities = std::move(caps);
    e.manifest.learning = learning;
    e.manifest.config = "{\"light\":1}";
    e.heavy_config = heavy;
    return e;
}

/*
{
  "責務": {
    "expect_throw": "関数が std::invalid_argument を投げることを検査する"
  },
  "引数": { "fn": "実行する関数", "what": "検査内容の説明" },
  "戻り値": {}
}
*/
template <typename F> void expect_throw(F fn, const std::string& what) {
    bool thrown = false;
    try {
        fn();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    check(thrown, what);
}

} // namespace

/*
{
  "責務": {
    "main": "Preset カタログ・公式AI分離・参考 Preset・custom AI の AI Pool 登録・未学習からの checkpoint 流れを検査する"
  },
  "戻り値": { "code": "失敗件数が 0 なら 0" }
}
*/
int main() {
    using ai_package::LearningMode;
    preset_catalog::PresetCatalog catalog;
    catalog.register_preset(make_preset("alpha-beta", LearningMode::none, {"legal_moves"}, "{\"depth\":8}"));
    catalog.register_preset(make_preset("world-model", LearningMode::trainable, {"legal_moves", "encode"}, ""));
    expect_throw([&] { catalog.register_preset(make_preset("alpha-beta", LearningMode::none, {}, "")); },
                 "duplicate id");
    auto ref = make_preset("ref_x", LearningMode::none, {}, "");
    ref.manifest.kind = ai_package::PresetKind::official_reference;
    expect_throw([&] { catalog.register_preset(ref); }, "reference not registrable as technique");
    expect_throw([&] { catalog.register_preset(make_preset("bad", LearningMode::none, {}, "[1]")); },
                 "bad heavy config");

    // 機能による絞り込み。
    check(catalog.find_compatible("shogi", {"legal_moves"}).size() == 1, "capability filter");
    check(catalog.find_compatible("shogi", {"legal_moves", "encode"}).size() == 2, "capability filter all");
    check(catalog.find_compatible("chess", {"legal_moves", "encode"}).empty(), "game filter");

    // 軽量既定値と重い config。
    check(preset_catalog::resolve_config(*catalog.find("alpha-beta"), preset_catalog::ConfigChoice::lightweight) ==
              "{\"light\":1}",
          "lightweight config");
    check(preset_catalog::resolve_config(*catalog.find("alpha-beta"), preset_catalog::ConfigChoice::heavy) ==
              "{\"depth\":8}",
          "heavy config");
    expect_throw(
        [&] {
            (void)preset_catalog::resolve_config(*catalog.find("world-model"), preset_catalog::ConfigChoice::heavy);
        },
        "missing heavy config");

    // 公式AI。Technique ID と別の名前空間で、Preset は公式AIを参照しない。
    preset_catalog::OfficialAiCatalog officials;
    officials.register_official({"official-nai-world", "まだない世界", "3", {"world-model", "alpha-beta"}, {}},
                                catalog);
    check(officials.find("official-nai-world") != nullptr, "official registered");
    check(catalog.find("official-nai-world") == nullptr, "official id not in technique catalog");
    check(catalog.find("world-model") != nullptr, "world model usable without official AI");
    expect_throw([&] { officials.register_official({"world-model", "x", "1", {"alpha-beta"}, {}}, catalog); },
                 "official id without prefix rejected");
    expect_throw([&] { officials.register_official({"official-y", "y", "1", {"unknown"}, {}}, catalog); },
                 "unknown component rejected");

    // 参考 Preset の書き出し。
    const auto exported =
        preset_catalog::export_official_reference(*officials.find("official-nai-world"), catalog, "shogi");
    check(exported.manifest.kind == ai_package::PresetKind::official_reference, "reference kind");
    check(exported.manifest.id == "ref_official_nai_world", "reference id");
    check(exported.manifest.version == "ref-1" && exported.manifest.version != "3", "reference version separate");
    check(exported.manifest.learning == LearningMode::trainable, "reference learning");
    check(ai_package::validate_preset_manifest(exported.manifest).empty(), "reference manifest valid");

    // 参考 Preset の checkpoint は official 名前空間へ書けない。
    const auto root =
        std::filesystem::temp_directory_path() /
        ("preset_catalog_test_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    check(preset_catalog::can_start_training(exported.manifest), "can start training untrained");
    {
        preset_checkpoint::PresetCheckpointStore store(root, exported.manifest, "sha256:x",
                                                       preset_checkpoint::PresetOrigin::official_reference, "");
        check(!store.load().has_value(), "untrained has no checkpoint");
        check(store.directory().generic_string().find("/users/") != std::string::npos,
              "reference under users namespace");
        check(store.directory().generic_string().find("/official/") == std::string::npos,
              "reference not under official");
    }
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    check(!preset_catalog::can_start_training(catalog.find("alpha-beta")->manifest), "none cannot train");

    // custom AI を AI Pool へ登録する。
    kadoka::best::ParticipantRegistry pool;
    const auto custom =
        preset_catalog::make_custom_participant("my-mix",
                                                {{"alpha-beta", preset_catalog::ConfigChoice::heavy},
                                                 {"world-model", preset_catalog::ConfigChoice::lightweight}},
                                                catalog, "shogi");
    pool.register_participant(custom);
    check(pool.find(custom.id) != nullptr, "custom registered in pool");
    const auto light =
        preset_catalog::make_custom_participant("my-mix",
                                                {{"alpha-beta", preset_catalog::ConfigChoice::lightweight},
                                                 {"world-model", preset_catalog::ConfigChoice::lightweight}},
                                                catalog, "shogi");
    check(light.id.value != custom.id.value, "config choice changes id");
    expect_throw([&] { pool.register_participant(custom); }, "duplicate custom rejected");
    expect_throw(
        [&] { (void)preset_catalog::make_custom_participant("official-x", {{"alpha-beta", {}}}, catalog, "shogi"); },
        "custom name cannot look official");
    expect_throw([&] { (void)preset_catalog::make_custom_participant("z", {{"alpha-beta", {}}}, catalog, "chess"); },
                 "incompatible game rejected");

    // config ファイル（JSON）からの読込。
    {
        const std::string good =
            R"({"schema":"kadoka.preset_config","schema_version":1,"presets":[
              {"manifest":{"schema":"kadoka.preset_manifest","schema_version":1,"id":"cfg-tech","version":"1",
                "kind":"technique","compatible_games":["shogi"],"required_capabilities":["legal_moves"],
                "learning":"trainable","config":{"k":1}},"heavy_config":{"k":100}}]})";
        preset_catalog::PresetCatalog c;
        preset_catalog::load_preset_config(good, c);
        const auto* e = c.find("cfg-tech");
        check(e != nullptr && e->heavy_config == "{\"k\":100}", "config loads preset with heavy");
        // 値の直前に空白がある場合も、保存された heavy_config の先頭は '{' であること。
        const std::string spaced =
            R"({"schema":"kadoka.preset_config","schema_version":1,"presets":[
              {"manifest":{"schema":"kadoka.preset_manifest","schema_version":1,"id":"cfg-space","version":"1",
                "kind":"technique","compatible_games":["shogi"],"required_capabilities":["legal_moves"],
                "learning":"trainable","config":{"k":1}},"heavy_config": { "depth": 6 }}]})";
        preset_catalog::PresetCatalog sp;
        preset_catalog::load_preset_config(spaced, sp);
        const auto* se = sp.find("cfg-space");
        check(se != nullptr && !se->heavy_config.empty() && se->heavy_config.front() == '{',
              "config heavy_config starts with '{' even when preceded by whitespace");
        check(e != nullptr && preset_catalog::can_start_training(e->manifest), "config preset trainable");
        expect_throw([&] { preset_catalog::load_preset_config(good, c); }, "config duplicate id rejected");
        const std::string head = R"({"schema":"kadoka.preset_config","schema_version":1,"presets":[)";
        const std::string m = R"({"manifest":{"schema":"kadoka.preset_manifest","schema_version":1,"id":"bad-one",
          "version":"1","kind":"technique","compatible_games":["shogi"],"required_capabilities":[],
          "learning":"none","config":{}})";
        preset_catalog::PresetCatalog d;
        expect_throw([&] { preset_catalog::load_preset_config("{", d); }, "config bad json");
        expect_throw([&] { preset_catalog::load_preset_config("[]", d); }, "config root not object");
        expect_throw(
            [&] { preset_catalog::load_preset_config(R"({"schema":"x","schema_version":1,"presets":[]})", d); },
            "config bad schema");
        expect_throw(
            [&] {
                preset_catalog::load_preset_config(
                    R"({"schema":"kadoka.preset_config","schema_version":2,"presets":[]})", d);
            },
            "config bad version");
        expect_throw([&] { preset_catalog::load_preset_config(head + "]}", d); }, "config empty presets");
        expect_throw([&] { preset_catalog::load_preset_config(head + m + R"(,"x":1}]})", d); },
                     "config unknown item key");
        expect_throw([&] { preset_catalog::load_preset_config(head + m + R"(,"heavy_config":3}]})", d); },
                     "config heavy not object");
        expect_throw([&] { preset_catalog::load_preset_config(head + R"({"heavy_config":{}}]})", d); },
                     "config missing manifest");
        std::string official = m;
        official.replace(official.find("technique"), 9, "official_reference");
        expect_throw([&] { preset_catalog::load_preset_config(head + official + "}]}", d); },
                     "config non-technique rejected");
        std::string bad_id = m;
        bad_id.replace(bad_id.find("bad-one"), 7, "Bad ID");
        expect_throw([&] { preset_catalog::load_preset_config(head + bad_id + "}]}", d); }, "config bad manifest id");
        // 2件目が不正なら1件目も反映しない
        expect_throw([&] { preset_catalog::load_preset_config(head + m + "}," + bad_id + "}]}", d); },
                     "config all or nothing");
        check(d.list().empty(), "failed config leaves catalog unchanged");
        preset_catalog::load_preset_config(head + m + "}]}", d);
        check(d.find("bad-one") != nullptr, "valid minimal config loads");
        expect_throw([&] { preset_catalog::load_preset_config_file("/nonexistent/preset.json", d); },
                     "config file missing");
    }

    // GUI の選択結果（kadoka.preset_selection）から custom AI を作る検査
    {
        preset_catalog::PresetCatalog sel;
        const std::string mcts_manifest =
            R"({"schema":"kadoka.preset_manifest","schema_version":1,"id":"sel-mcts","version":"1","kind":"technique","compatible_games":["shogi"],)"
            R"("required_capabilities":["legal_moves"],"learning":"trainable","config":{"playouts":200}})";
        preset_catalog::load_preset_config(
            R"({"schema":"kadoka.preset_config","schema_version":1,"presets":[{"manifest":)" + mcts_manifest +
                R"(,"heavy_config":{"playouts":5000}}]})",
            sel);
        const auto head =
            std::string(R"({"schema":"kadoka.preset_selection","schema_version":1,"name":"my-ai","parts":[)");
        const auto light = preset_catalog::make_selection_participant(
            head + R"({"preset_id":"sel-mcts","config":"lightweight"}]})", sel, "shogi");
        const auto heavy = preset_catalog::make_selection_participant(
            head + R"({"preset_id":"sel-mcts","config":"heavy"}]})", sel, "shogi");
        check(light.family == "custom", "selection participant family is custom");
        check(light.model_id == "my-ai", "selection participant keeps name");
        check(light.id.value != heavy.id.value, "lightweight and heavy selections give different ids");
        check(light.id.value == preset_catalog::make_selection_participant(
                                    head + R"({"preset_id":"sel-mcts","config":"lightweight"}]})", sel, "shogi")
                                    .id.value,
              "selection participant id is reproducible");

        auto rejects = [&](const std::string& json, const char* what) {
            try {
                (void)preset_catalog::make_selection_participant(json, sel, "shogi");
                check(false, what);
            } catch (const std::invalid_argument&) {
            }
        };
        rejects(R"({"schema":"kadoka.preset_selection","schema_version":2,"name":"my-ai","parts":[]})",
                "selection bad version");
        rejects(R"({"schema":"kadoka.preset_config","schema_version":1,"name":"my-ai","parts":[]})",
                "selection bad schema");
        rejects(head + R"({"preset_id":"sel-mcts","config":"lightweight"}],"extra":1})", "selection unknown top key");
        rejects(head + R"({"preset_id":"sel-mcts","config":"lightweight","x":1}]})", "selection unknown part key");
        rejects(head + R"({"preset_id":"sel-mcts","config":"medium"}]})", "selection unknown config value");
        rejects(head + R"({"preset_id":"missing","config":"lightweight"}]})", "selection unknown preset");
        rejects(
            R"({"schema":"kadoka.preset_selection","schema_version":1,"name":"official-x","parts":[{"preset_id":"sel-mcts","config":"lightweight"}]})",
            "selection official name rejected");
        rejects(R"({"schema":"kadoka.preset_selection","schema_version":1,"name":"my-ai","parts":[]})",
                "selection empty parts");
        rejects(
            R"({"schema":"kadoka.preset_selection","schema_version":1,"name":"Bad Name","parts":[{"preset_id":"sel-mcts","config":"lightweight"}]})",
            "selection bad name");
        rejects(
            R"({"schema":"kadoka.preset_selection","schema_version":1,"parts":[{"preset_id":"sel-mcts","config":"lightweight"}]})",
            "selection missing name");
        rejects("{", "selection broken json");
    }

    // 同梱カタログと公開対象の手法一覧（#302）。
    {
        using ai_package::LearningMode;
        const auto builtin = preset_catalog::builtin_catalog();
        const auto ids = builtin.list();
        check(ids == std::vector<std::string>({"alpha-beta", "mcts-puct"}), "builtin catalog ids");
        for (const auto& id : ids) {
            const auto* entry = builtin.find(id);
            check(entry != nullptr && !entry->heavy_config.empty(), "builtin preset has heavy config: " + id);
            check(entry != nullptr && ai_package::validate_preset_manifest(entry->manifest).empty(),
                  "builtin manifest valid: " + id);
        }

        const auto listing = preset_catalog::technique_listing(builtin);
        check(listing.size() == 12, "technique listing covers the public list");
        std::set<std::string> seen;
        for (const auto& row : listing) {
            check(seen.insert(row.technique_id).second, "technique id unique: " + row.technique_id);
            check(row.registered == (row.issue == 0), "registered and issue are exclusive: " + row.technique_id);
            check(row.registered || row.issue >= 1, "pending technique has an issue: " + row.technique_id);
            check(row.registered || builtin.find(row.technique_id) == nullptr,
                  "pending technique is not registered: " + row.technique_id);
        }
        for (const auto& id : ids) {
            bool found = false;
            for (const auto& row : listing)
                found = found || (row.technique_id == id && row.registered);
            check(found, "builtin preset is listed as registered: " + id);
        }

        // 未登録の手法を登録すると、一覧の状態が登録済みへ変わる。
        auto extended = builtin;
        extended.register_preset(make_preset("muzero-world-model", LearningMode::trainable, {"legal_moves"}, ""));
        for (const auto& row : preset_catalog::technique_listing(extended)) {
            if (row.technique_id == "muzero-world-model")
                check(row.registered && row.issue == 0, "registering a pending technique updates the listing");
        }
    }

    return g_failures == 0 ? 0 : 1;
}
