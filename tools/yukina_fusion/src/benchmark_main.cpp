#include "kadoka/yukina_fusion/network.hpp"

#include <cstdio>
#include <cstdlib>
#include <exception>

/*
{
  "責務": "平手局面でYukina-Mの推論を繰り返し、区間ごとの平均時間を表示する（CPU実測。GPUの推論は未接続、#404）",
  "引数": { "argc": "引数の数", "argv": "任意の第1引数は繰り返し回数（1以上、既定3）" },
  "戻り値": { "status": "成功は0、引数不正や例外は1" },
  "副作用": "標準出力へ結果を書く"
}
*/
int main(int argc, char** argv) {
    using namespace kadoka::yukina_fusion;
    try {
        const int runs = argc > 1 ? std::atoi(argv[1]) : 3;
        if (runs < 1) {
            std::fputs("usage: kadoka_yukina_benchmark [runs>=1]\n", stderr);
            return 1;
        }
        const YukinaNetwork network{NetworkConfig{}};
        const auto position = kadoka::shogi::Position::startpos();
        LatencySplit sum;
        for (int i = 0; i < runs; ++i) {
            const LatencySplit t = network.evaluate(position).latency;
            sum.cnn_ms += t.cnn_ms;
            sum.gnn_ms += t.gnn_ms;
            sum.fusion_ms += t.fusion_ms;
            sum.head_ms += t.head_ms;
        }
        std::printf("device=cpu runs=%d cnn_ms=%.3f gnn_ms=%.3f fusion_ms=%.3f head_ms=%.3f\n", runs, sum.cnn_ms / runs,
                    sum.gnn_ms / runs, sum.fusion_ms / runs, sum.head_ms / runs);
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
