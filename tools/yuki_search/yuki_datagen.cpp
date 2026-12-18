// {
//   責務: [ユキムラ（Issue #305）の教師データ生成。乱数着手で作った局面を、汎用の Alpha-Beta（教師）で再評価して JSONL に出す],
//   依存: [kadoka_shogi_alpha_beta（教師）] [kadoka_shogi_core],
//   補足: [教師は評価関数の違う2つの探索（駒得のみ・玉安全つき）。search_result は玉安全つき、teacher_committee は2つの平均。評価値は手番側の視点の cp。ユキムラ本体（kadoka_yuki）はこの教師に依存しない]
// }
#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/judge.hpp"
#include "kadoka/movegen.hpp"

#include <iostream>
#include <map>
#include <string>

using namespace kadoka;

namespace {

/*
{
  "責務": {
    "rnd": "擬似乱数（splitmix64）を進める"
  },
  "処理": [
    "擬似乱数（splitmix64）を進める"
  ],
  "引数": {
    "s": "状態"
  },
  "戻り値": {
    "値": "乱数"
  }
}
*/
std::uint64_t rnd(std::uint64_t& s) {
    s += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = s;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

} // namespace

/*
{
  "責務": {
    "main": "局面を生成して教師の評価値つきで出力する"
  },
  "処理": [
    "局面を生成して教師の評価値つきで出力する"
  ],
  "引数": {
    "--count": "局面数",
    "--seed": "乱数種",
    "--min-plies": "最小の手数",
    "--max-plies": "最大の手数",
    "--depth": "教師の探索の深さ"
  },
  "戻り値": {
    "値": "成功は 0"
  }
}
*/
int main(int argc, char** argv) {
    std::map<std::string, std::string> a;
    for (int i = 1; i + 1 < argc; i += 2)
        a[std::string(argv[i]).substr(2)] = argv[i + 1];
    const auto num = [&](const char* k, long d) { return a.count(k) ? std::stol(a[k]) : d; };
    const long count = num("count", 100);
    std::uint64_t seed = static_cast<std::uint64_t>(num("seed", 1));
    const long min_plies = num("min-plies", 6), max_plies = num("max-plies", 80);
    alpha_beta::SearchOptions options;
    options.max_depth = static_cast<int>(num("depth", 3));
    options.node_limit = 2000000;
    const alpha_beta::MaterialEvaluator material;
    const alpha_beta::KingSafetyEvaluator king_safety;
    const alpha_beta::AlphaBetaSearch teacher_a(material), teacher_b(king_safety);
    long written = 0;
    while (written < count) {
        shogi::GameJudge game;
        const long target =
            min_plies + static_cast<long>(rnd(seed) % static_cast<std::uint64_t>(max_plies - min_plies + 1));
        for (long i = 0; i < target; ++i) {
            const auto moves = game.legal_moves();
            if (moves.empty() || game.judge().status != shogi::JudgeStatus::Ongoing)
                break;
            // 取る手をやや優先して、駒の損得のある局面を増やす。
            std::vector<shogi::Move> caps;
            for (const auto& m : moves)
                if (!game.current().at(m.to).empty())
                    caps.push_back(m);
            const auto& pool = (!caps.empty() && rnd(seed) % 3 == 0) ? caps : moves;
            game.apply(pool[rnd(seed) % pool.size()]);
        }
        if (game.judge().status != shogi::JudgeStatus::Ongoing || game.legal_moves().empty())
            continue;
        const auto& pos = game.current();
        const int sa = teacher_a.search(pos, options).score;
        const int sb = teacher_b.search(pos, options).score;
        // 詰み点に近い値は教師にしない。
        if (std::abs(sa) > 100000 || std::abs(sb) > 100000)
            continue;
        std::cout << "{\"sfen\":\"" << pos.to_sfen() << "\",\"targets\":{\"search_result\":" << sb
                  << ",\"teacher_committee\":" << (sa + sb) / 2 << "}}\n";
        ++written;
    }
    return 0;
}
