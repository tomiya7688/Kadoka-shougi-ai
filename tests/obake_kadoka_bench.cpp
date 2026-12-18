#include "kadoka/obake_kadoka/kadoka_engine.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iostream>

using namespace kadoka::shogi;
using namespace kadoka::shogi::obake_kadoka;

/* {
  "責務": { "main": "かどかの1手あたりの提案時間を測り、軽量性の基準値として標準出力へ書く" },
  "処理": [
    "初期局面から新しいかどかで1手ずつ提案させ、提案の回数と経過時間を数える",
    "1手あたりの平均時間をマイクロ秒で出力する"
  ],
  "戻り値": { "exit_code": "正常終了なら0" },
  "副作用": { "標準出力": "測定結果を1行書く" },
  "補足": [
    "この数値は実行環境に依存する。Random / Maru との勝率比較は league benchmark（#428、#305）の担当で、ここでは行わない",
    "Core の合法性検査は測定に含めない（Runtime の時計と同じく Engine の思考時間だけを測る）"
  ]
} */
int main() {
    constexpr std::size_t kRounds = 500;
    std::uint64_t proposed = 0;
    std::chrono::nanoseconds total{0};
    for (std::size_t round = 0; round < kRounds; ++round) {
        KadokaConfig config{};
        config.seed = round + 1U;
        KadokaEngine engine(config);
        const Position position = Position::startpos();
        const auto begin = std::chrono::steady_clock::now();
        const SearchResult result = engine.search(position, SearchLimits{});
        total += std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - begin);
        if (result.action == EngineAction::Move) {
            ++proposed;
        }
    }
    const double per_decision_us = static_cast<double>(total.count()) / 1000.0 / static_cast<double>(kRounds);
    std::cout << "obake_kadoka bench: decisions=" << kRounds << " proposed=" << proposed
              << " avg_us_per_decision=" << per_decision_us << '\n';
    return proposed == kRounds ? 0 : 1;
}
