#include "kadoka/formula_search/formula_lab.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

namespace {

using namespace kadoka::formula_search;

/* {"責務": {"read_file": "ファイルを読む"}, "処理": [], "引数": {"path": "経路"}, "戻り値": {"text": "内容"},
    "エラー": {"std::runtime_error": "開けない"}} */
std::string read_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in)
        throw std::runtime_error("cannot read " + path.string());
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

/* {"責務": {"write_file": "一時ファイルに書いて置き換える"}, "処理": ["中断しても旧内容が残る"],
    "引数": {"path": "経路", "text": "内容"}, "戻り値": [], "エラー": {"std::runtime_error": "書けない"}} */
void write_file(const std::filesystem::path& path, const std::string& text) {
    auto temporary = path;
    temporary += ".tmp";
    {
        std::ofstream out(temporary, std::ios::binary);
        out << text;
        if (!out.flush())
            throw std::runtime_error("cannot write " + path.string());
    }
    std::filesystem::rename(temporary, path);
}

/* {"責務": {"evolve": "1世代進めてarchiveを保存する"},
    "処理": ["archiveがあれば再開する", "区分ごとの最良を親に変異・交叉・新規生成する", "固定局面でscreeningする"],
    "引数": {"path": "archive", "seed": "seed（世代ごとに変える）", "population": "この世代の候補数"},
    "戻り値": [], "副作用": {"path": "archiveを更新する"}} */
void evolve(const std::filesystem::path& path, const std::uint64_t seed, const std::size_t population) {
    // 記録数の上限（生成予算）と局面数・予算は仮の値 #433
    auto archive = std::filesystem::exists(path) ? FormulaArchive::deserialize(read_file(path)) : FormulaArchive(10000);
    FormulaGenerator generator(seed);
    std::vector<Candidate> candidates;
    const auto elites = archive.elites();
    if (elites.empty()) {
        candidates = generator.initial_population(population);
    } else {
        while (candidates.size() < population) {
            const auto first = parse_formula(archive.find(elites[generator.index(elites.size())])->text);
            const auto second = parse_formula(archive.find(elites[generator.index(elites.size())])->text);
            const auto kind = generator.index(4);
            candidates.push_back(kind == 0   ? generator.random_formula()
                                 : kind == 1 ? generator.crossover(first, second)
                                             : generator.mutate(first));
        }
    }
    std::vector<std::uint64_t> hashes;
    for (const auto& candidate : candidates) {
        if (archive.add(candidate, seed))
            hashes.push_back(candidate.spec.canonical_hash());
    }
    const auto positions = split_positions(sample_openings(24, 12, 433)).generation;
    Budget budget;
    budget.simulations = 64;
    const MaterialPolicyEvaluator evaluator(2.0);
    const auto survivors = successive_halving(archive, hashes, positions, evaluator, budget, 4);
    write_file(path, archive.serialize());
    for (const auto hash : survivors)
        std::cout << hash << '\t' << archive.find(hash)->fitness << '\t' << archive.find(hash)->text << '\n';
}

/* {"責務": {"promote": "候補を独立holdoutで現Championと対局させ、条件を満たせば昇格する"},
    "処理": ["holdoutの利用を台帳に登録する", "対局して判定し、Championを保存する"],
    "引数": {"directory": "champion.tsvとholdout.tsvの置き場", "formula": "候補の正規形"}, "戻り値": [],
    "副作用": {"directory": "台帳とChampionを更新する"}} */
void promote(const std::filesystem::path& directory, const std::string& formula) {
    const auto champion_path = directory / "champion.tsv";
    const auto ledger_path = directory / "holdout.tsv";
    auto store =
        std::filesystem::exists(champion_path) ? ChampionStore::deserialize(read_file(champion_path)) : ChampionStore();
    auto ledger = std::filesystem::exists(ledger_path) ? HoldoutLedger::deserialize(read_file(ledger_path))
                                                       : HoldoutLedger(20); // 仮の値 #433
    const auto openings = split_positions(sample_openings(150, 12, 4330)).holdout;
    const auto candidate = parse_formula(formula);
    const auto id = holdout_id(openings);
    const double z = ledger.claim(id, candidate.canonical_hash());
    // 対局の前に台帳を保存し、中断しても再利用できないようにする
    write_file(ledger_path, ledger.serialize());
    const MaterialPolicyEvaluator evaluator(2.0);
    Budget budget;
    budget.simulations = 200; // 仮の値 #433
    const auto result = paired_match(FormulaStrategy(candidate, 1.5, false),
                                     FormulaStrategy(store.current(), 1.5, false), openings, evaluator, budget, 160, z);
    const bool promoted = store.promote(candidate, result, {}, "holdout-" + id);
    write_file(champion_path, store.serialize());
    std::cout << (promoted ? "promoted" : "kept") << " diff=" << result.mean_diff << " ci=[" << result.ci_low << ", "
              << result.ci_high << "]\n";
}

/* {"責務": {"ablation": "選抜用の局面で比較報告を出す"}, "処理": [], "引数": {"formula": "候補", "output": "出力先"},
    "戻り値": [], "副作用": {"output": "報告を書く"}} */
void ablation(const std::string& formula, const std::filesystem::path& output) {
    const auto split = split_positions(sample_openings(36, 12, 4331));
    AblationConfig config;
    // 予算・評価器・局面数は仮の値 #433
    config.budgets = {{64, {}}, {256, {}}, {kMaxSimulations, std::chrono::milliseconds(100)}};
    config.capture_weights = {0.0, 2.0};
    config.openings = split.selection;
    config.positions = split.selection;
    write_file(output, run_ablation(parse_formula(formula), config));
}

} // namespace

/* {"責務": {"main": "育成・昇格・rollback・報告・exportの入口"}, "処理": ["副命令ごとに処理する"],
    "引数": {"argc": "引数の数", "argv": "引数"}, "戻り値": {"code": "成功0、失敗1、使い方の誤り2"}} */
int main(const int argc, char** argv) {
    const std::vector<std::string> args(argv + 1, argv + argc);
    try {
        if (args.size() == 4 && args[0] == "evolve") {
            evolve(args[1], std::stoull(args[2]), std::stoull(args[3]));
        } else if (args.size() == 3 && args[0] == "promote") {
            promote(args[1], args[2]);
        } else if (args.size() == 2 && args[0] == "rollback") {
            const auto path = std::filesystem::path(args[1]) / "champion.tsv";
            auto store = ChampionStore::deserialize(read_file(path));
            if (!store.rollback())
                throw std::runtime_error("no previous champion");
            write_file(path, store.serialize());
        } else if (args.size() == 3 && args[0] == "ablation") {
            ablation(args[1], args[2]);
        } else if (args.size() == 6 && args[0] == "export") {
            auto archive = FormulaArchive::deserialize(read_file(args[1]));
            const auto* record = archive.find(std::stoull(args[2]));
            if (record == nullptr)
                throw std::runtime_error("formula not found");
            const std::filesystem::path directory(args[3]);
            std::filesystem::create_directories(directory);
            for (const auto& [name, content] : export_formula(*record, args[4], args[5]).files)
                write_file(directory / name, content);
        } else {
            std::cerr << "usage: kadoka_formula_lab evolve ARCHIVE SEED N | promote DIR FORMULA | rollback DIR | "
                         "ablation FORMULA OUTPUT | export ARCHIVE HASH DIR LICENSE SOURCE\n";
            return 2;
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
