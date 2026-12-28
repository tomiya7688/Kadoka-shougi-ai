#include "kadoka/stardust/stardust_engine.hpp"
#include "kadoka/stardust/stardust_training.hpp"

#include <charconv>
#include <cstdint>
#include <exception>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using namespace kadoka::stardust;

/*
{
  "責務": "number: コマンド引数の非負整数を読む",
  "引数": { "text": "引数" },
  "戻り値": { "value": "値" },
  "処理": ["1: 全体が数値か確かめる"],
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "数値でない時" }
}
*/
std::uint32_t number(std::string_view text) {
    std::uint32_t value = 0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    if (text.empty() || result.ec != std::errc{} || result.ptr != text.data() + text.size()) {
        throw std::invalid_argument("not a number: " + std::string(text));
    }
    return value;
}

/*
{
  "責務": "print: 1条件の結果と速度を1行で出す",
  "引数": { "label": "条件の名前", "report": "結果" },
  "戻り値": "なし",
  "処理": ["1: 勝敗・手数・ノード数・時間を書く"],
  "副作用": "標準出力に書く",
  "エラー": "なし"
}
*/
void print(const char* label, const MatchReport& report) {
    std::cout << label << " wins=" << report.record.wins << " draws=" << report.record.draws
              << " losses=" << report.record.losses << " moves=" << report.moves << " nodes=" << report.nodes
              << " elapsed_ms=" << report.elapsed_ms << "\n";
}

/*
{
  "責務": "apply_budget: 省略可能な予算の引数を対局の条件へ反映する",
  "引数": { "argc": "引数の数", "argv": "引数（6番目が1手のノード上限、7番目が上限手数）", "config": "反映先" },
  "戻り値": "なし",
  "処理": ["1: 両方が指定された時だけ置き換える"],
  "副作用": "config を書き換える",
  "エラー": { "std::invalid_argument": "数値でない時" }
}
*/
void apply_budget(int argc, char** argv, MatchConfig& config) {
    if (argc == 7) {
        config.node_limit = number(argv[5]);
        config.max_plies = static_cast<int>(number(argv[6]));
    }
}

} // namespace

/*
{
  "責務": "main: train（標本箱を作って保存）と eval（未見の相手で ablation と比較）を実行する",
  "処理": [
    "1: train <出力> <seed> <反復数> は recipe で標本箱を作り保存する",
    "2: eval <標本箱> <seed> <組数> は訓練に使わない方策の相手と、同条件で ablation と比べる"
  ],
  "引数": { "argc": "引数の数", "argv": "引数" },
  "戻り値": { "code": "成功は0、失敗は1、使い方の誤りは2" },
  "副作用": "ファイルの読み書きと標準出力",
  "エラー": "例外は標準エラーへ出して1を返す"
}
*/
int main(int argc, char** argv) {
    try {
        if ((argc == 5 || argc == 7) && std::string_view(argv[1]) == "train") {
            TrainingRecipe recipe;
            recipe.match.seed = number(argv[3]);
            recipe.iterations = static_cast<int>(number(argv[4]));
            apply_budget(argc, argv, recipe.match);
            const SpecimenArchive archive = train_archive(recipe);
            std::ofstream out(argv[2], std::ios::binary);
            out << archive.serialize();
            out.close();
            if (!out) {
                throw std::runtime_error("cannot write the archive");
            }
            std::cout << "cells=" << archive.filled_count() << "\n";
            return 0;
        }
        if ((argc == 5 || argc == 7) && std::string_view(argv[1]) == "eval") {
            std::ifstream in(argv[2], std::ios::binary);
            if (!in) {
                throw std::runtime_error("cannot read the archive");
            }
            const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
            const SpecimenArchive archive = SpecimenArchive::parse(text);
            // 未見の相手: 訓練の相手（既定の方策）と違う、固定の方策（暫定値 #556）
            const StrategyParams unseen_params{120, 10};
            SpecimenArchive unseen;
            unseen.offer(Specimen{"unseen", unseen_params, {}, {}}, describe(unseen_params, 1));
            StardustSpecimenEngine opponent{std::move(unseen)};
            MatchConfig config;
            config.seed = number(argv[3]);
            config.pairs = static_cast<int>(number(argv[4]));
            apply_budget(argc, argv, config);
            const Comparison comparison = compare_ablation(archive, opponent, config);
            print("with_archive", comparison.with_archive);
            print("ablation", comparison.ablation);
            std::cout << "cells=" << archive.filled_count() << " archive_bytes=" << text.size()
                      << " archive_object_bytes=" << sizeof(SpecimenArchive) << "\n";
            return 0;
        }
        std::cerr << "usage: train <out> <seed> <iterations> | eval <archive> <seed> <pairs>  [node_limit max_plies]\n";
        return 2;
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
}
