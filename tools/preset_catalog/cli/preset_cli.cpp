#include "kadoka/preset_catalog/preset_catalog.hpp"

#include <cstdio>
#include <exception>
#include <string>
#include <vector>

using namespace kadoka::shogi;

namespace {

/*
{
  "責務": {
    "builtin_catalog": "CLI が既定で使う Preset カタログ（軽量の既定値つき）を作る"
  },
  "戻り値": { "catalog": "学習不要の手法（alpha-beta、flat-monte-carlo、pure-tabu-search、pure-simulated-annealing）と、学習が要る mcts-puct を登録したカタログ" },
  "補足": [
    "学習を要しない手法は、既存実装の既定値（config 構造体）をそのまま軽量 config に写す。重い config は既定値の根拠が無いため置かない（#302）",
    "学習を要する手法（mcts-puct など）の登録は、学習器の Issue（#210、#211）に依存するため、ここでは契約の確認用の既存2件のみを残す（#302）"
  ]
}
*/
preset_catalog::PresetCatalog builtin_catalog() {
    preset_catalog::PresetCatalog catalog;
    ai_package::PresetManifest ab;
    ab.id = "alpha-beta";
    ab.version = "1";
    ab.compatible_games = {"shogi"};
    ab.required_capabilities = {"legal_moves"};
    ab.learning = ai_package::LearningMode::none;
    ab.config = "{\"depth\":3}";
    // 重い config（depth 8）は根拠の無い推測値のため置かない。決定は仕様不足として設計書に記録（#302）
    catalog.register_preset({ab, ""});
    ai_package::PresetManifest mcts;
    mcts.id = "mcts-puct";
    mcts.version = "1";
    mcts.compatible_games = {"shogi"};
    mcts.required_capabilities = {"legal_moves", "position_encoding"};
    mcts.learning = ai_package::LearningMode::trainable;
    mcts.config = "{\"playouts\":200}";
    // 重い config（playouts 5000）は学習器の設定が決まるまでの推測値のため置かない。決定は学習器の Issue（#210、#211）と仕様不足として記録（#302）
    catalog.register_preset({mcts, ""});
    // 学習を要しない手法。既定値は既存の config 構造体（FlatMonteCarloConfig など）から写す。
    ai_package::PresetManifest flat;
    flat.id = "flat-monte-carlo";
    flat.version = "1";
    flat.compatible_games = {"shogi"};
    flat.required_capabilities = {"legal_moves"};
    flat.learning = ai_package::LearningMode::none;
    // seed・trials・rollout_cap・score_scale_cp の値は暫定 preset（#475）の既定値。
    flat.config = "{\"seed\":1,\"trials\":256,\"rollout_cap\":128,\"score_scale_cp\":1000}";
    catalog.register_preset({flat, ""});
    ai_package::PresetManifest tabu;
    tabu.id = "pure-tabu-search";
    tabu.version = "1";
    tabu.compatible_games = {"shogi"};
    tabu.required_capabilities = {"legal_moves"};
    tabu.learning = ai_package::LearningMode::none;
    tabu.config =
        "{\"seed\":0,\"neighborhood_size\":4,\"tenure\":5,\"max_iterations\":64,\"aspiration_on_best_update\":true}";
    catalog.register_preset({tabu, ""});
    ai_package::PresetManifest annealing;
    annealing.id = "pure-simulated-annealing";
    annealing.version = "1";
    annealing.compatible_games = {"shogi"};
    annealing.required_capabilities = {"legal_moves"};
    annealing.learning = ai_package::LearningMode::none;
    // calibration_samples は暫定値（#484）。
    annealing.config = "{\"seed\":0,\"cooling_rate\":0.95,\"max_iterations\":64,\"calibration_samples\":8}";
    catalog.register_preset({annealing, ""});
    return catalog;
}

} // namespace

/*
{
  "責務": {
    "main": "preset CLI の入口。list / show <id> [--heavy] / compose <name> <id>... を処理する"
  },
  "戻り値": { "code": "成功 0、使い方の誤りや検証失敗 1" }
}
*/
int main(int argc, char** argv) {
    try {
        // 設定ファイル（config）からの Preset 読み込みは、ファイル形式と置き場所が未決のため未実装（#302）。決定後に追加する
        const auto catalog = builtin_catalog();
        const std::vector<std::string> args(argv + 1, argv + argc);
        if (args.empty()) {
            std::fprintf(stderr, "usage: preset_cli list | show <id> [--heavy] | compose <name> <id>...\n");
            return 1;
        }
        if (args[0] == "list") {
            for (const auto& id : catalog.list())
                std::printf("%s\n", id.c_str());
            return 0;
        }
        if (args[0] == "show" && args.size() >= 2) {
            const auto* entry = catalog.find(args[1]);
            if (entry == nullptr) {
                std::fprintf(stderr, "unknown preset: %s\n", args[1].c_str());
                return 1;
            }
            const bool heavy = args.size() >= 3 && args[2] == "--heavy";
            std::printf("%s\n",
                        preset_catalog::resolve_config(*entry, heavy ? preset_catalog::ConfigChoice::heavy
                                                                     : preset_catalog::ConfigChoice::lightweight)
                            .c_str());
            return 0;
        }
        if (args[0] == "compose" && args.size() >= 3) {
            std::vector<preset_catalog::CustomAiPart> parts;
            for (std::size_t i = 2; i < args.size(); ++i)
                parts.push_back({args[i], preset_catalog::ConfigChoice::lightweight});
            const auto participant = preset_catalog::make_custom_participant(args[1], parts, catalog, "shogi");
            std::printf("%s\n", participant.id.value.c_str());
            return 0;
        }
        std::fprintf(stderr, "invalid arguments\n");
        return 1;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}
