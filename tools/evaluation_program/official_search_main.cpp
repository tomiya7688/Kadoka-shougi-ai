/*
{
  "責務": {
    "official_search_main": "kadoka_fushigi_tane_search: 不気味な種の公式設定で評価式の進化を行い、アーカイブと manifest を出力ディレクトリへ書く"
  },
  "補足": [
    "依存: [kadoka_shogi_evaluation_program]"
  ]
}
*/

#include "kadoka/evaluation_program/archive.hpp"
#include "kadoka/evaluation_program/match_fitness.hpp"
#include "kadoka/evaluation_program/official_manifest.hpp"
#include "kadoka/evaluation_program/optimizer.hpp"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::evaluation_program::Individual;
using kadoka::evaluation_program::MatchConfig;
using kadoka::evaluation_program::Node;
using kadoka::evaluation_program::OptimizerConfig;

// 検査用の勝率の種。学習の種（既定の MatchConfig::seed）と別の値にする。#319 仮の値。
constexpr std::uint64_t kHeldOutSeed = 3190319;

/*
{
  "責務": {
    "write_text": "テキストをファイルへ書く"
  },
  "処理": [
    "1: ファイルを開く",
    "2: 内容を書く",
    "3: 失敗を確かめる"
  ],
  "引数": {
    "path": "書き込み先",
    "text": "内容"
  },
  "戻り値": [],
  "副作用": [
    "path のファイルを作るか上書きする"
  ],
  "エラー": {
    "std::runtime_error": "開けない・書けない場合は"
  }
}
*/
void write_text(const std::filesystem::path& path, const std::string& text) {
    std::ofstream out(path, std::ios::binary);
    if (!out)
        throw std::runtime_error("出力ファイルを開けません: " + path.string());
    out << text;
    if (!out)
        throw std::runtime_error("出力ファイルへ書けません: " + path.string());
}

} // namespace

/*
{
  "責務": {
    "main": "公式設定で進化を行い、殿堂の最良の個体のアーカイブと manifest を書く"
  },
  "処理": [
    "1: 出力ディレクトリを引数で受ける",
    "2: 開始局面を作る",
    "3: 進化を行う",
    "4: 検査用の勝率を求める",
    "5: アーカイブと manifest を書く"
  ],
  "引数": {
    "argc": "引数の数",
    "argv": "引数（1つ目が出力ディレクトリ）"
  },
  "戻り値": {
    "exit_code": "成功なら0"
  },
  "副作用": [
    "出力ディレクトリに archive.txt と manifest.json を書く"
  ],
  "エラー": [
    "引数が不正・個体が無い・書けない場合は1を返す"
  ]
}
*/
int main(const int argc, const char* const* argv) {
    if (argc != 2) {
        std::cerr << "使い方: kadoka_fushigi_tane_search <出力ディレクトリ>\n";
        return 1;
    }
    try {
        const std::filesystem::path directory = argv[1];
        std::filesystem::create_directories(directory);

        // 公式の既定値。#319 仮の値で、実測後に設計書の表で版を上げる。
        OptimizerConfig optimizer;
        optimizer.population_size = 16;
        optimizer.generations = 10;
        optimizer.elite_count = 4;
        optimizer.tournament_size = 3;
        optimizer.hall_of_fame_size = 8;
        optimizer.seed = 319;

        const MatchConfig match;
        const auto openings =
            kadoka::evaluation_program::make_openings(match.opening_count, match.opening_plies, match.seed);
        const auto fitness = [&](const Node& program) {
            return kadoka::evaluation_program::program_fitness(program, openings, match);
        };

        const auto outcome = kadoka::evaluation_program::run_search(optimizer, fitness);
        if (outcome.hall_of_fame.empty())
            throw std::runtime_error("殿堂に個体がありません");
        const Individual& champion = outcome.hall_of_fame.front();
        const double held_out = kadoka::evaluation_program::held_out_rate(champion.program, match, kHeldOutSeed);

        write_text(directory / "archive.txt", kadoka::evaluation_program::serialize_archive(outcome));
        write_text(directory / "manifest.json", kadoka::evaluation_program::build_official_manifest(
                                                    champion, optimizer, match, held_out, kHeldOutSeed));
        std::cout << "champion=" << champion.hash << " fitness=" << champion.fitness << " held_out=" << held_out
                  << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "失敗: " << error.what() << '\n';
        return 1;
    }
}
