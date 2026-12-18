// {
//   責務: [kadoka_world_model: まだない世界の公式AIを、探索・誤差計測・登録の3通りで実行するCLI（#301）],
//   依存: [kadoka_shogi_world_model（公式AI定義・潜在モデル・Engine）]
// }

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/usi.hpp"
#include "kadoka/world_model/world_model.hpp"

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::world_model::LatentWorldModel;
using kadoka::world_model::ModelProfile;
using kadoka::world_model::ModelWeights;
using kadoka::world_model::OfficialAiDefinition;
using kadoka::world_model::WorldModelEngine;

/*
{
  "責務": { "usage": "使い方を標準エラーへ書く" },
  "処理": ["コマンドと主な指定の書式を表示する"]
}
*/
void usage() {
    std::cerr << "usage:\n"
              << "  kadoka_world_model [--weights FILE] search SFEN [--nodes N] [--time-ms T] [--depth D] "
                 "[--profile standard|strong|experimental]\n"
              << "  kadoka_world_model [--weights FILE] drift SFEN USI...\n"
              << "  kadoka_world_model [--weights FILE] definition\n";
}

/*
{
  "責務": { "load_model": "指定があれば保存形式の重みを読み、無ければ未学習の重みでモデルを作る" },
  "処理": ["ファイルを開けるか確かめる", "保存形式から復元する", "未指定なら既定（未学習）を使う"],
  "引数": { "path": "重みのファイル。空なら未学習" },
  "戻り値": { "model": "潜在モデル" },
  "エラー": {
    "std::runtime_error": "ファイルが開けない場合",
    "std::invalid_argument": "形式が不正な場合"
  }
}
*/
LatentWorldModel load_model(const std::optional<std::string>& path) {
    if (!path.has_value()) {
        // 学習済み重みは未作成（依存: #428）のため、既定は未学習の重みになる
        return LatentWorldModel(ModelWeights{});
    }
    std::ifstream in(*path);
    if (!in) {
        throw std::runtime_error("cannot open weights file: " + *path);
    }
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return LatentWorldModel(ModelWeights::from_text(text));
}

/*
{
  "責務": { "parse_profile": "構成の名前を ModelProfile に変換する" },
  "引数": { "name": "standard・strong・experimental のいずれか" },
  "戻り値": { "profile": "構成" },
  "エラー": { "std::invalid_argument": "名前が不明な場合" }
}
*/
ModelProfile parse_profile(const std::string& name) {
    if (name == "standard") {
        return ModelProfile::standard;
    }
    if (name == "strong") {
        return ModelProfile::strong;
    }
    if (name == "experimental") {
        return ModelProfile::experimental;
    }
    throw std::invalid_argument("unknown profile: " + name);
}

} // namespace

/*
{
  "責務": { "main": "引数に応じて search・drift・definition のいずれかを実行する" },
  "処理": ["--weights の指定を読む", "コマンドを解釈する", "結果を標準出力へ書く"],
  "引数": { "argc": "引数の数", "argv": "引数列" },
  "戻り値": { "exit_code": "成功なら0、使い方の誤りは2、実行時の失敗は1" }
}
*/
int main(int argc, char** argv) {
    try {
        std::vector<std::string> args(argv + 1, argv + argc);
        std::optional<std::string> weights_path{};
        if (args.size() >= 2 && args[0] == "--weights") {
            weights_path = args[1];
            args.erase(args.begin(), args.begin() + 2);
        }
        if (args.empty()) {
            usage();
            return 2;
        }

        const LatentWorldModel model = load_model(weights_path);
        const std::string& command = args[0];

        if (command == "search" && args.size() >= 2) {
            // 探索の指定を読む。省略した項目は制限なし（段数は構成の既定）
            kadoka::shogi::SearchLimits limits{};
            ModelProfile profile = ModelProfile::standard;
            for (std::size_t index = 2; index < args.size(); ++index) {
                if (index + 1 >= args.size()) {
                    throw std::invalid_argument("missing value for " + args[index]);
                }
                const std::string& flag = args[index];
                const std::string& value = args[index + 1];
                if (flag == "--nodes") {
                    limits.node_limit = std::stoull(value);
                } else if (flag == "--time-ms") {
                    limits.time_limit = std::chrono::milliseconds(std::stoll(value));
                } else if (flag == "--depth") {
                    limits.depth_limit = static_cast<unsigned>(std::stoul(value));
                } else if (flag == "--profile") {
                    profile = parse_profile(value);
                } else {
                    throw std::invalid_argument("unknown option: " + flag);
                }
                ++index;
            }
            WorldModelEngine engine(kadoka::world_model::make_definition(model, profile), model);
            const auto position = kadoka::shogi::Position::from_sfen(args[1]);
            const auto result = engine.search(position, limits);
            std::cout << "bestmove "
                      << (result.action == kadoka::shogi::EngineAction::Move
                              ? kadoka::shogi::move_to_usi(result.best_move)
                              : std::string("resign"))
                      << "\n"
                      << result.info << "\n";
            return 0;
        }
        if (command == "drift" && args.size() >= 2) {
            const auto start = kadoka::shogi::Position::from_sfen(args[1]);
            const std::span<const std::string> moves(args.data() + 2, args.size() - 2);
            for (const auto& step : kadoka::world_model::measure_drift(model, start, moves)) {
                std::cout << "step " << step.step << " one_step " << step.one_step_error << " k_step "
                          << step.k_step_error << "\n";
            }
            return 0;
        }
        if (command == "definition" && args.size() == 1) {
            const OfficialAiDefinition definition = kadoka::world_model::make_definition(model);
            kadoka::best::ParticipantRegistry registry;
            const auto id = kadoka::world_model::register_official_ai(registry, definition);
            std::cout << "name " << definition.name << "\n"
                      << "identity " << kadoka::world_model::definition_identity(definition) << "\n"
                      << "participant " << id.value << "\n";
            return 0;
        }
        usage();
        return 2;
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << "\n";
        return 1;
    }
}
