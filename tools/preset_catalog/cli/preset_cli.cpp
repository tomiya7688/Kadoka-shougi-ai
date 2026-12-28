#include "kadoka/preset_catalog/preset_catalog.hpp"
#include "kadoka/preset_checkpoint/preset_checkpoint_store.hpp"
#include "kadoka/preset_training/preset_training.hpp"
#include "kadoka/trainer_v1/trainer_v1.hpp"

#include <cstdio>
#include <exception>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace kadoka::shogi;

/*
{
  "責務": {
    "main": "preset CLI の入口。[--config <file>] list / techniques / show <id> [--heavy] / compose <name> <id>... / select <file> / train <id> <samples> <root> <dataset-version> [--key-mode history_aware|position_only] を処理する"
  },
  "戻り値": { "code": "成功 0、使い方の誤りや検証失敗 1" }
}
*/
int main(int argc, char** argv) {
    try {
        auto catalog = preset_catalog::builtin_catalog();
        std::vector<std::string> args(argv + 1, argv + argc);
        // 先頭の --config <file> で、config ファイルの Preset を追加登録する
        while (args.size() >= 2 && args[0] == "--config") {
            preset_catalog::load_preset_config_file(args[1], catalog);
            args.erase(args.begin(), args.begin() + 2);
        }
        if (args.empty()) {
            std::fprintf(stderr,
                         "usage: preset_cli [--config <file>] list | techniques | show <id> [--heavy] | compose <name> "
                         "<id>... | select <file> | train <id> <samples> <root> <dataset-version> "
                         "[--key-mode history_aware|position_only]\n");
            return 1;
        }
        if (args[0] == "list") {
            for (const auto& id : catalog.list())
                std::printf("%s\n", id.c_str());
            return 0;
        }
        if (args[0] == "techniques") {
            // 公開対象の手法を、登録済みか未登録（対応 Issue 番号つき）かで表示する
            for (const auto& row : preset_catalog::technique_listing(catalog)) {
                std::printf("%s\t%s\t%d\t%s\n", row.technique_id.c_str(), row.registered ? "registered" : "pending",
                            row.issue, row.title.c_str());
            }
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
        if (args[0] == "select" && args.size() >= 2) {
            // GUI が出力した kadoka.preset_selection の JSON ファイルから custom AI を作り、その ID を表示する
            std::ifstream in(args[1], std::ios::binary);
            if (!in) {
                std::fprintf(stderr, "cannot open: %s\n", args[1].c_str());
                return 1;
            }
            const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            const auto participant = preset_catalog::make_selection_participant(text, catalog, "shogi");
            std::printf("%s\n", participant.id.value.c_str());
            return 0;
        }
        if (args[0] == "train" && args.size() >= 5) {
            // Preset の学習テンプレートを Trainer v1 の入口で1回実行し、利用者の Preset として checkpoint を保存する
            const auto* entry = catalog.find(args[1]);
            if (entry == nullptr) {
                std::fprintf(stderr, "unknown preset: %s\n", args[1].c_str());
                return 1;
            }
            kadoka::trainer_v1::KeyMode mode = kadoka::trainer_v1::KeyMode::history_aware;
            if (args.size() == 7 && args[5] == "--key-mode") {
                if (args[6] == "position_only")
                    mode = kadoka::trainer_v1::KeyMode::position_only;
                else if (args[6] != "history_aware") {
                    std::fprintf(stderr, "unknown key mode: %s\n", args[6].c_str());
                    return 1;
                }
            } else if (args.size() != 5) {
                std::fprintf(stderr, "invalid arguments\n");
                return 1;
            }
            preset_checkpoint::PresetCheckpointStore store(args[3], entry->manifest,
                                                           kadoka::trainer_v1::training_config_hash(mode),
                                                           preset_checkpoint::PresetOrigin::user, "", 1);
            const auto result = preset_training::run_preset_training(entry->manifest, store, args[2], mode, args[4]);
            std::printf("%s\n", result.checkpoint.string().c_str());
            return 0;
        }
        std::fprintf(stderr, "invalid arguments\n");
        return 1;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}
