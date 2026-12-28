#include "kadoka/dormant/dormant_ai.hpp"
#include "kadoka/pure_cma_es/cma_engine.hpp"

#include <exception>
#include <iostream>
#include <memory>
#include <string>

namespace dormant = kadoka::dormant;
namespace cma = kadoka::pure_cma_es;

/*
{
  "責務": { "print_measurement": "1相手の測定結果を1行で表示する" },
  "引数": { "label": "組み合わせの名前", "m": "測定結果" }
}
*/
static void print_measurement(const std::string& label, const dormant::Measurement& m) {
    std::cout << label << " W/D/L=" << m.stats.wins << '/' << m.stats.draws << '/' << m.stats.losses
              << " unresolved=" << m.stats.unresolved << " illegal=" << m.stats.a_illegal + m.stats.b_illegal
              << " mean_ms=" << m.mean_ms << " p95_ms=" << m.p95_ms << " nodes=" << m.nodes << '\n';
}

/*
{
  "責務": { "main": "既定の recipe で全 ablation を学習し、忘却量・更新回数・メモリと対局の測定を表示する" },
  "処理": [
    "5種類を同じ更新回数で学習する",
    "full を、純粋版（pure）と学習データの対局に使っていない2相手に対して先後を入れ替えて測る"
  ],
  "戻り値": { "status": "成功 0、失敗 1" }
}
*/
int main() {
    try {
        const std::vector<dormant::GenerationRecipe> recipes = dormant::default_recipes();
        dormant::DormantModel full;
        dormant::DormantModel pure;
        for (const dormant::Variant variant :
             {dormant::Variant::full, dormant::Variant::no_isolation, dormant::Variant::no_distill,
              dormant::Variant::no_replay, dormant::Variant::pure}) {
            const dormant::TrainingReport report =
                dormant::train_generations(dormant::DormantConfig{}, recipes, variant);
            std::cout << dormant::variant_name(variant) << " steps=" << report.update_steps
                      << " replay_bytes=" << report.replay_bytes << " forgetting=";
            for (const double value : report.forgetting) {
                std::cout << value << ' ';
            }
            std::cout << "final_mse=";
            for (const double value : report.holdout_mse.back()) {
                std::cout << value << ' ';
            }
            std::cout << '\n';
            if (variant == dormant::Variant::full) {
                full = report.model;
            } else if (variant == dormant::Variant::pure) {
                pure = report.model;
            }
        }
        dormant::MeasureConfig config;
        config.budget.depth = 1; // 測定の予算（#557）
        dormant::DormantEngine subject(full);
        dormant::DormantEngine baseline(pure);
        const std::unique_ptr<kadoka::shogi::Engine> material = cma::make_fixed_opponent();
        cma::PureCmaEsEngine reference(cma::reference_weights());
        print_measurement("full_vs_pure", dormant::measure_against(subject, baseline, config));
        print_measurement("full_vs_material", dormant::measure_against(subject, *material, config));
        print_measurement("full_vs_cma_reference", dormant::measure_against(subject, reference, config));
    } catch (const std::exception& error) {
        std::cerr << "kadoka_dormant_library_eval failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
