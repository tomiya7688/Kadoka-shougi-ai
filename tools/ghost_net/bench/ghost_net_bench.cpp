#include "kadoka/ghost/board_ghost_net.hpp"
#include "kadoka/ghost/ghost_player.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using namespace kadoka::shogi::ghost;

namespace {

/*
{
  "責務": { "read_floats": "リトルエンディアンの float32 の列をファイルから読む" },
  "引数": { "path": "ファイル" },
  "戻り値": { "values": "値の列" },
  "エラー": "開けなければ std::runtime_error"
}
*/
std::vector<float> read_floats(const char* path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error(std::string("開けない: ") + path);
    }
    std::vector<float> values;
    float value = 0.0f;
    while (file.read(reinterpret_cast<char*>(&value), sizeof(value))) {
        values.push_back(value);
    }
    return values;
}

/*
{
  "責務": { "evaluate_file": "export した重みと入力で推論し、policy と wdl を 1 行 1 値で出す（torch との一致確認用）" },
  "引数": { "args": "input_channels width expand blocks ratio cheap spatial se policy_channels value_hidden weights input intrinsic_only" },
  "戻り値": { "code": "0 は成功、2 は引数不足" }
}
*/
int evaluate_file(const std::vector<char*>& args) {
    if (args.size() != 13) {
        std::cerr << "引数は 13 個必要\n";
        return 2;
    }
    const auto number = [&](std::size_t i) { return static_cast<std::uint32_t>(std::strtoul(args[i], nullptr, 10)); };
    const BoardGhostNetConfig config{.version = "eval",
                                     .input_channels = number(0),
                                     .width = number(1),
                                     .expand_channels = number(2),
                                     .blocks = number(3),
                                     .ratio = number(4),
                                     .cheap_kernel = number(5),
                                     .spatial_kernel = number(6),
                                     .se_reduction = number(7),
                                     .policy_channels = number(8),
                                     .value_hidden = number(9)};
    BoardGhostNet net(config, 0);
    net.load_parameters(read_floats(args[10]));
    const BoardGhostOutput out = net.forward(read_floats(args[11]), {.intrinsic_only = number(12) != 0});
    std::cout.precision(9);
    for (const float v : out.policy_logits) {
        std::cout << v << '\n';
    }
    for (const float v : out.wdl) {
        std::cout << v << '\n';
    }
    return 0;
}

/*
{
  "責務": { "Timing": "遅延の中央値と p95（ミリ秒）を保持する" },
  "フィールド": { "median_ms": "中央値", "p95_ms": "95 パーセンタイル" }
}
*/
struct Timing {
    double median_ms;
    double p95_ms;
};

/*
{
  "責務": { "measure": "処理を繰り返して遅延の中央値と p95 を返す" },
  "引数": { "runs": "測定回数", "work": "1 回分の処理" },
  "戻り値": { "timing": "遅延" }
}
*/
template <typename Work> Timing measure(int runs, const Work& work) {
    std::vector<double> samples;
    for (int i = -runs / 10; i < runs; ++i) {
        const auto start = std::chrono::steady_clock::now();
        work();
        const std::chrono::duration<double, std::milli> elapsed = std::chrono::steady_clock::now() - start;
        if (i >= 0) {
            samples.push_back(elapsed.count());
        }
    }
    std::sort(samples.begin(), samples.end());
    return {samples[samples.size() / 2], samples[samples.size() * 95 / 100]};
}

/*
{
  "責務": { "bench_encoder": "search eval/s 測定だけに使う簡易特徴（共通 schema の代わりではない）" },
  "引数": { "position": "局面" },
  "戻り値": { "planes": "32 * 81 の配列" }
}
*/
std::vector<float> bench_encoder(const kadoka::shogi::Position& position) {
    std::vector<float> planes(std::size_t{32} * 81, 0.0f);
    for (std::size_t sq = 0; sq < 81; ++sq) {
        const auto& piece = position.board()[sq];
        if (piece.type != kadoka::shogi::PieceType::None) {
            const std::size_t side = piece.color == position.side_to_move() ? 0 : 16;
            planes[(side + static_cast<std::size_t>(piece.type)) * 81 + sq] = 1.0f;
        }
    }
    return planes;
}

} // namespace

/*
{
  "責務": { "main": "CPU の benchmark を JSON で出す。--eval は重みファイルの推論を行う" },
  "処理": [
    "規模と ratio・cheap の組ごとに params、MACs、batch1 遅延、eval/s を測る",
    "Ghost Module の primary だけと全体の時間、連結相当のコピー時間とメモリ帯域を測る",
    "共通 αβ探索で search eval/s を測る",
    "冗長性の診断を付ける"
  ],
  "引数": { "argv": "[--runs N] または --eval ..." },
  "戻り値": { "code": "0 は成功" }
}
*/
int main(int argc, char** argv) {
    try {
        if (argc > 1 && std::strcmp(argv[1], "--eval") == 0) {
            return evaluate_file(std::vector<char*>(argv + 2, argv + argc));
        }
        int runs = 100; // 仮の値 #401
        if (argc > 2 && std::strcmp(argv[1], "--runs") == 0) {
            runs = std::max(20, std::atoi(argv[2]));
        }
        const std::vector<float> input(std::size_t{32} * 81, 0.5f);
        std::cout << "{\"family\":\"yuyuru\",\"device\":\"cpu\",\"runs\":" << runs << ",\"entries\":[";
        const char* separator = "";
        for (const YuyuruScale scale : {YuyuruScale::XS, YuyuruScale::S, YuyuruScale::M, YuyuruScale::L}) {
            for (const std::uint32_t ratio : {1u, 2u, 3u, 4u}) {
                for (const std::uint32_t kernel : {3u, 5u}) {
                    BoardGhostNetConfig config = yuyuru_config(scale, 32);
                    config.ratio = ratio;
                    config.cheap_kernel = kernel;
                    const BoardGhostNet net(config, 401);
                    float sink = 0.0f;
                    const Timing t = measure(runs, [&] { sink += net.forward(input).value; });
                    std::cout << separator << "{\"name\":\"" << config.version << "-r" << ratio << "-k" << kernel
                              << "\",\"ratio\":" << ratio << ",\"cheap_kernel\":" << kernel
                              << ",\"params\":" << net.parameters().size() << ",\"macs\":" << net.multiply_accumulates()
                              << ",\"latency_ms\":" << t.median_ms << ",\"p95_ms\":" << t.p95_ms
                              << ",\"eval_per_s\":" << 1000.0 / t.median_ms << ",\"sink\":" << sink << "}";
                    separator = ",";
                }
            }
        }
        const GhostModuleSpec spec{.in_channels = 48, .out_channels = 48, .ratio = 2, .cheap_kernel = 3};
        const GhostModuleCost cost = ghost_module_cost(spec);
        const GhostModuleWeights weights{.primary = std::vector<float>(cost.primary_params, 0.01f),
                                         .cheap = std::vector<float>(cost.cheap_params, 0.01f)};
        const std::vector<float> planes(std::size_t{48} * 81, 0.5f);
        float sink = 0.0f;
        const Timing primary = measure(runs, [&] { sink += ghost_module_forward(spec, weights, planes, true)[0]; });
        const Timing whole = measure(runs, [&] { sink += ghost_module_forward(spec, weights, planes, false)[0]; });
        std::vector<float> from(std::size_t{1} << 22, 1.0f);
        std::vector<float> to(from.size());
        const Timing concat = measure(runs, [&] {
            std::vector<float> joined(planes);
            sink += joined[0];
        });
        const Timing copy = measure(20, [&] {
            std::memcpy(to.data(), from.data(), from.size() * sizeof(float));
            sink += to.back();
        });
        const double bytes = static_cast<double>(from.size() * sizeof(float));

        const BoardGhostNet net(yuyuru_config(YuyuruScale::S, 32), 401);
        const auto start = std::chrono::steady_clock::now();
        const auto result = ghost_full_search(net, kadoka::shogi::Position::startpos(), bench_encoder,
                                              {.max_depth = 2, .node_limit = 2000, .time_limit_ms = 5000});
        const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - start;

        std::cout << "],\"module\":{\"primary_ms\":" << primary.median_ms
                  << ",\"cheap_ms\":" << whole.median_ms - primary.median_ms
                  << ",\"concat_materialize_ms\":" << concat.median_ms
                  << ",\"memcpy_gb_per_s\":" << bytes / (copy.median_ms * 1e6)
                  << "},\"search_nodes_per_s\":" << static_cast<double>(result.nodes) / elapsed.count()
                  << ",\"sink\":" << sink << "}\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
