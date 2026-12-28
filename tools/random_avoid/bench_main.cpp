#include "kadoka/random_avoid/benchmark.hpp"

#include <fstream>
#include <iostream>
#include <string>

/*
{
  "責務": "main: 変異12個体を一様乱数の相手と比較し、比較結果のJSONを出力する",
  "引数": { "argc": "引数の数", "argv": "[1] seed 数（既定1）、[2] 手数上限（既定100）、[3] provenance の出力先（任意）" },
  "戻り値": { "code": "成功0、失敗1" },
  "副作用": "標準出力に書く。出力先を指定した場合はファイルに追記する"
}
*/
int main(const int argc, const char* const* argv) {
    using namespace kadoka::random_avoid;
    try {
        ComparisonOptions options;
        if (argc > 1) {
            options.seeds.clear();
            for (std::uint64_t seed = 1; seed <= std::stoull(argv[1]); ++seed)
                options.seeds.push_back(seed);
        }
        if (argc > 2)
            options.max_plies = std::stoull(argv[2]);
        kadoka::best::ParticipantRegistry registry;
        const auto configs =
            register_variant_population(registry, kadoka::best::compute_config_hash({{"match", "bench_v1"}}));
        const auto reports = run_comparison(configs, uniform_policy(), options);
        if (argc > 3) {
            std::ofstream output(argv[3], std::ios::app);
            for (const VariantReport& report : reports) {
                for (const std::string& record : report.records)
                    output << record << '\n';
            }
            if (!output)
                throw std::runtime_error("cannot write provenance");
        }
        std::cout << reports_json(reports) << '\n';
    } catch (const std::exception& error) {
        std::cerr << "kadoka_random_family_bench: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
