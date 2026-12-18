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

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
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
        // 参照の係数を決める局面は、学習・保留と重ならない別の種（303）で作る（#319）
        run.fit_openings = procedural_openings(303, 4, 10); // #319 仮の値（参照の係数用の開始局面の種と手数）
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
        for (const auto& sfen : run.fit_openings) {
            const bool overlaps =
                std::find(run.train_openings.begin(), run.train_openings.end(), sfen) != run.train_openings.end() ||
                std::find(run.heldout_openings.begin(), run.heldout_openings.end(), sfen) != run.heldout_openings.end();
            if (overlaps)
                throw std::runtime_error("参照の係数用の局面が評価用の局面と重なっています");
        }
        MatchSettings fit = train;
        fit.opening_sfens = run.fit_openings;
        run.reference_coefficients = fit_piece_count_coefficients(library, fit);
        const ProgramEvaluator reference(make_piece_count_reference(library, run.reference_coefficients), library,
                                         limits);
        run.reference_train = match_score(reference, material, train);
        run.reference_heldout = match_score(reference, material, heldout);

        // 探索1（seed 1）と探索2（seed 2）。同じ予算で、改善の候補を増やす（#319）
        run.result = run_program_search(library, run.config, train_fitness);
        run.first_heldout = check_heldout(run.result.champion, heldout_fitness, run.reference_heldout,
                                          run.result.champion.fitness, run.policy);
        SearchConfig second = run.config;
        second.seed = run.second_seed;
        run.second_result = run_program_search(library, second, train_fitness);

        // 検証局面（seed 404）。学習・保留・係数の局面と重ならないことを検査する（#319）
        run.validation_openings = procedural_openings(404, 32, 10); // #319 仮の値（候補を選ぶための検証局面）
        for (const auto& sfen : run.validation_openings) {
            const bool overlaps =
                std::find(run.train_openings.begin(), run.train_openings.end(), sfen) != run.train_openings.end() ||
                std::find(run.heldout_openings.begin(), run.heldout_openings.end(), sfen) !=
                    run.heldout_openings.end() ||
                std::find(run.fit_openings.begin(), run.fit_openings.end(), sfen) != run.fit_openings.end();
            if (overlaps)
                throw std::runtime_error("検証用の局面が他の局面と重なっています");
        }
        MatchSettings validation = run.settings;
        validation.opening_sfens = run.validation_openings;

        // 候補: 両方の探索の champion・最終集団・殿堂（hash で重複を除く。列の順に同点の先頭を採る）
        std::vector<Individual> candidates;
        const auto add_candidates = [&candidates](const SearchResult& result) {
            std::vector<Individual> pool{result.champion};
            pool.insert(pool.end(), result.population.begin(), result.population.end());
            pool.insert(pool.end(), result.hall_of_fame.begin(), result.hall_of_fame.end());
            for (const auto& individual : pool) {
                const bool seen = std::any_of(candidates.begin(), candidates.end(),
                                              [&](const Individual& other) { return other.hash == individual.hash; });
                if (!seen)
                    candidates.push_back(individual);
            }
        };
        add_candidates(run.result);
        add_candidates(run.second_result);
        run.candidate_count = candidates.size();

        // 検証局面の平均得点が最大の候補を選ぶ（同点は先頭）
        bool has_best = false;
        for (const auto& candidate : candidates) {
            const ProgramEvaluator evaluator(candidate.root, library, limits);
            const double score = match_score(evaluator, material, validation);
            if (!has_best || score > run.selected_validation) {
                run.selected_validation = score;
                run.selected = candidate;
                has_best = true;
            }
        }

        // 選んだ個体の計測（学習・保留）と保留検査（事前登録の閾値）
        const ProgramEvaluator measured(run.selected.root, library, limits);
        run.champion_train = summarize_points(match_points(measured, material, train));
        run.champion_heldout = summarize_points(match_points(measured, material, heldout));
        run.reference_heldout_summary = summarize_points(match_points(reference, material, heldout));
        run.heldout =
            check_heldout(run.selected, heldout_fitness, run.reference_heldout, run.champion_train.mean, run.policy);

        save_text_file(output_dir + "/archive.tsv", serialize_search_archive(run.result, library));
        save_text_file(output_dir + "/manifest.json", build_manifest_json(run, library));
        save_text_file(output_dir + "/participant_registry.tsv", build_registry_text(run, library));

        std::vector<ContributionRecord> records;
        for (const auto& sfen : run.heldout_openings)
            records.push_back(make_contribution_record(measured, kadoka::shogi::Position::from_sfen(sfen)));
        save_text_file(output_dir + "/contributions.tsv", serialize_contributions(records));

        std::cout << "selected " << run.selected.hash << " validation " << run.selected_validation << " heldout "
                  << run.heldout.heldout_score << " reference_heldout " << run.reference_heldout << " gap "
                  << run.heldout.gap << " passes " << (run.heldout.passes ? "yes" : "no") << "\n";
        std::cout << "first_champion " << run.result.champion.hash << " heldout " << run.first_heldout.heldout_score
                  << " passes " << (run.first_heldout.passes ? "yes" : "no") << " candidates " << run.candidate_count
                  << "\n";
    } catch (const std::exception& error) {
        std::cerr << "kadoka_fushigi_tane_search failed: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
