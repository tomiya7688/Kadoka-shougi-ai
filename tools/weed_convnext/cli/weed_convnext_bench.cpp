#include "kadoka/weed/comparison.hpp"
#include "kadoka/weed/shared_schema.hpp"

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <string>

/*
{
  "責務": {"main": "S・M・L の CPU 遅延と、泉とパラメータ数を揃えた channels を Dashboard 用の JSON で出力する"},
  "処理": [
    "1: S・M・L を順に測る",
    "2: 泉の S・M・L のパラメータ数に揃う channels を表示する"
  ],
  "引数": {"argc": "引数の数", "argv": "argv[1] は測定回数（省略時 5、仮の値 #398）"},
  "戻り値": "成功は0、失敗は1"
}
*/
int main(int argc, char** argv) {
    using namespace kadoka::weed;
    try {
        const int iterations = argc > 1 ? std::stoi(argv[1]) : 5; // 仮の値 #398
        if (iterations < 1)
            return EXIT_FAILURE;
        const struct {
            const char* name;
            WeedScale scale;
            uint32_t crystal_width;
            uint32_t crystal_depth;
        } rows[] = {
            {"weed_s", WeedScale::kS, 64, 6}, {"weed_m", WeedScale::kM, 128, 6}, {"weed_l", WeedScale::kL, 128, 12}};
        for (const auto& row : rows) {
            DashboardEntry entry;
            entry.name = row.name;
            entry.spec = make_weed_spec(row.scale, kFeaturePlanes, kPolicyActions);
            const BoardConvNeXtModel model(entry.spec, 1);
            entry.latency = measure_latency(model, static_cast<uint32_t>(iterations));
            std::puts(dashboard_json(entry).c_str());
            const std::size_t target = crystal_parameter_count(row.crystal_width, row.crystal_depth);
            std::printf("{\"matched_param\":\"%s\",\"crystal_params\":%zu,\"weed_channels\":%u}\n", row.name, target,
                        find_channels_for_param_budget(entry.spec, target));
        }
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
