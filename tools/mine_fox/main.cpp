#include "kadoka/mine_fox/package_adapter.hpp"

#include <charconv>
#include <exception>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace {

/*
{
  "責務": { "PackageOptions": "AI Package 実行ファイルの起動引数を保持する" },
  "フィールド": {
    "checkpoint": "読み込む checkpoint のパス。無ければ空の経験表で指す",
    "seed": "乱数の種。無ければ FoxEngineConfig の既定値",
    "trace": "info へ固有 trace を入れるか"
  }
}
*/
struct PackageOptions {
    std::optional<std::string> checkpoint{};
    std::optional<std::uint64_t> seed{};
    bool trace{false};
};

/*
{
  "責務": { "parse_options": "起動引数を解釈する" },
  "引数": { "argc": "引数の数", "argv": "引数" },
  "戻り値": { "options": "解釈できなければ空" },
  "補足": ["--kadoka-session は受け付けて無視する"]
}
*/
std::optional<PackageOptions> parse_options(int argc, char** argv) {
    PackageOptions options;
    for (int index = 1; index < argc; ++index) {
        const std::string argument = argv[index];
        if (argument == "--kadoka-session") {
            continue; // runtime の外部プロセス backend が常に付ける目印。動作は変えない。
        }
        if (argument == "--trace") {
            options.trace = true;
        } else if (argument == "--checkpoint" && index + 1 < argc) {
            options.checkpoint = argv[++index];
        } else if (argument == "--seed" && index + 1 < argc) {
            const std::string text = argv[++index];
            std::uint64_t seed = 0;
            const auto parsed = std::from_chars(text.data(), text.data() + text.size(), seed);
            if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size()) {
                return std::nullopt;
            }
            options.seed = seed;
        } else {
            return std::nullopt;
        }
    }
    return options;
}

} // namespace

/*
{
  "責務": { "main": "一人ぼっちのキツネ コンを AI Package の外部プロセスとして実行する" },
  "処理": ["引数を解釈する", "checkpoint があれば復元する", "標準入出力で対局プロトコルに応答する"],
  "引数": { "argc": "引数の数", "argv": "[--checkpoint PATH] [--seed N] [--trace]" },
  "戻り値": { "code": "正常終了 0、読込・実行の失敗 1、引数の誤り 2" }
}
*/
int main(int argc, char** argv) {
    using namespace kadoka::shogi::mine_fox;
    const std::optional<PackageOptions> options = parse_options(argc, argv);
    if (!options) {
        std::cerr << "usage: kadoka_mine_fox_ai [--checkpoint PATH] [--seed N] [--trace]\n";
        return 2;
    }
    try {
        auto store = std::make_shared<ExperienceStore>();
        if (options->checkpoint) {
            std::ifstream file(*options->checkpoint, std::ios::binary);
            if (!file) {
                std::cerr << "cannot open checkpoint\n";
                return 1;
            }
            const std::string text{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
            *store = deserialize_checkpoint(text);
        }
        FoxEngineConfig config;
        if (options->seed) {
            config.seed = *options->seed;
        }
        FoxEngine engine(std::move(store), config);
        serve_package(std::cin, std::cout, engine, options->trace);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
