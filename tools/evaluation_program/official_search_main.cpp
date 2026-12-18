/*
{
  "責務": {"kadoka_fushigi_tane_search": "公式 AI「不気味な種」の探索を1回実行し、アーカイブ・manifest・登録入力・内訳を保存する"},
  "補足": ["#319。学習と保留の開始局面は手続き的に生成し、閾値は探索の前に決めた値を使う", "kadoka_shogi_evaluation_program", "kadoka_shogi_best_manifest"]
}
*/

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/evaluation_program/archive.hpp"
#include "kadoka/evaluation_program/match_fitness.hpp"
#include "kadoka/evaluation_program/official_manifest.hpp"
#include "kadoka/evaluation_program/program_evaluator.hpp"
#include "kadoka/evaluation_program/reference_fit.hpp"

#include <cstdlib>
#include <iostream>
#include <string>

namespace {

using namespace kadoka::evaluation_program;

} // namespace

int main(int argc, char** argv) {
    const std::string output_dir = argc > 1 ? argv[1] : "official/fushigi_tane";
    try {
        const FeatureLibrary& library = FeatureLibrary::v1();
        const ProgramLimits limits;
        const kadoka::alpha_beta::MaterialEvaluator material;

        // 探索の前に決める設定（#319 仮の値）
        OfficialRun run;
        run.config.seed = 1;
        run.config.population_size = 4;          // #319 仮の値
        run.config.generations = 2;              // #319 仮の値
        run.config.offspring_per_generation = 6; // #319 仮の値
        run.config.limits = limits;    // #319 仮の値（式の上限 max_depth 等は ProgramLimits の既定値）
        run.settings.search_depth = 1; // #319 仮の値
        run.settings.node_limit = 100000;                      // #319 仮の値
        run.settings.max_plies = 40;                           // #319 仮の値
        run.train_openings = procedural_openings(101, 32, 10); // #319 仮の値（学習用の開始局面の種と手数）
        run.heldout_openings = procedural_openings(202, 32, 12); // #319 仮の値（保留用の開始局面の種と手数）
        run.policy = AntiOverfitPolicy{}; // #319 仮の値（閾値は optimizer.hpp の既定値を使う）

        MatchSettings train = run.settings;
        train.opening_sfens = run.train_openings;
        MatchSettings heldout = run.settings;
        heldout.opening_sfens = run.heldout_openings;

        const FitnessFunction train_fitness = [&](const Node& root) {
            const ProgramEvaluator evaluator(root, library, limits);
            return match_score(evaluator, material, train);
        };
        const FitnessFunction heldout_fitness = [&](const Node& root) {
            const ProgramEvaluator evaluator(root, library, limits);
            return match_score(evaluator, material, heldout);
        };

        // 参照は学習局面（先頭4局面）だけで係数を決める。保留局面は使わない（#319）
        MatchSettings fit = train;
        fit.opening_sfens.assign(run.train_openings.begin(), run.train_openings.begin() + 4);
        run.reference_coefficients = fit_piece_count_coefficients(library, fit);
        const ProgramEvaluator reference(make_piece_count_reference(library, run.reference_coefficients), library,
                                         limits);
        run.reference_train = match_score(reference, material, train);
        run.reference_heldout = match_score(reference, material, heldout);

        run.result = run_program_search(library, run.config, train_fitness);
        run.heldout = check_heldout(run.result.champion, heldout_fitness, run.reference_heldout,
                                    run.result.champion.fitness, run.policy);

        save_text_file(output_dir + "/archive.tsv", serialize_search_archive(run.result, library));
        save_text_file(output_dir + "/manifest.json", build_manifest_json(run, library));
        save_text_file(output_dir + "/participant_registry.tsv", build_registry_text(run, library));

        const ProgramEvaluator champion(run.result.champion.root, library, limits);
        std::vector<ContributionRecord> records;
        for (const auto& sfen : run.heldout_openings)
            records.push_back(make_contribution_record(champion, kadoka::shogi::Position::from_sfen(sfen)));
        save_text_file(output_dir + "/contributions.tsv", serialize_contributions(records));

        std::cout << "champion " << run.result.champion.hash << " fitness " << run.result.champion.fitness
                  << " heldout " << run.heldout.heldout_score << " reference_heldout " << run.reference_heldout
                  << " gap " << run.heldout.gap << " passes " << (run.heldout.passes ? "yes" : "no") << "\n";
    } catch (const std::exception& error) {
        std::cerr << "kadoka_fushigi_tane_search failed: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
