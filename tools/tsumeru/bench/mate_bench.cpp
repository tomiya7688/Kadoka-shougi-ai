/* {
  "責務": { "kadoka_tsumeru_mate_bench（#191・#195）": "固定 SFEN 集合の各局面で、prove_mate_in（本番）と prove_mate_dfpn（比較）を同じ N と予算で走らせ、結果・展開数・時間を表にする" },
  "依存": ["kadoka/tsumeru/mate_proof.hpp", "kadoka/tsumeru/df_pn.hpp"],
  "使い方": ["kadoka_tsumeru_mate_bench <固定SFEN集合> <N> <ノード上限>"],
  "入力": "1行に 名前 SFEN（手数の欄まで）。# で始まる行と空行は読まない",
  "出力": "局面ごとの表と、一致数・展開数の合計。時間は std::chrono::steady_clock の実測で、環境に依存する",
  "補足": ["展開数は、prove_mate_in は関数の呼び出し回数、df-pn は探索関数の呼び出し回数。定義が違うため、数の大小の比較は目安"]
} */

#include "kadoka/position.hpp"
#include "kadoka/tsumeru/df_pn.hpp"
#include "kadoka/tsumeru/mate_proof.hpp"

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

namespace {

using kadoka::tsumeru::ProofBudget;
using kadoka::tsumeru::ProofStatus;

/* {
  "責務": { "status_name": "証明の状態を表の文字にする" },
  "引数": { "status": "状態" },
  "戻り値": { "name": "表示名" },
  "副作用": "なし",
  "エラー": "なし"
} */
std::string status_name(const ProofStatus status) {
    switch (status) {
    case ProofStatus::Proved:
        return "Proved";
    case ProofStatus::NoMateWithinDepth:
        return "NoMate";
    case ProofStatus::Unknown:
        return "Unknown";
    case ProofStatus::BudgetExhausted:
        return "Budget";
    }
    return "?";
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 4) {
        std::cerr << "usage: kadoka_tsumeru_mate_bench <固定SFEN集合> <N> <ノード上限>\n";
        return 2;
    }
    std::ifstream input(argv[1]);
    if (!input) {
        std::cerr << "cannot open fixed set\n";
        return 2;
    }
    const auto mate_moves = static_cast<unsigned>(std::atoi(argv[2]));
    const ProofBudget budget{static_cast<std::uint64_t>(std::atoll(argv[3]))};

    std::cout << "| 名前 | 本番 状態 | 本番 展開 | 本番 us | df-pn 状態 | df-pn 展開 | df-pn us | 一致 |\n";
    std::cout << "| --- | --- | --- | --- | --- | --- | --- | --- |\n";
    std::string line;
    std::size_t total = 0;
    std::size_t agree = 0;
    std::uint64_t dfs_nodes = 0;
    std::uint64_t dfpn_nodes = 0;
    while (std::getline(input, line)) {
        if (line.empty() || line[0] == '#') {
            continue;
        }
        std::istringstream fields(line);
        std::string name;
        fields >> name;
        std::string rest;
        std::getline(fields, rest);
        if (!rest.empty() && rest[0] == ' ') {
            rest.erase(0, 1);
        }
        const kadoka::shogi::Position root = kadoka::shogi::Position::from_sfen(rest);

        const auto dfs_start = std::chrono::steady_clock::now();
        const auto dfs = kadoka::tsumeru::prove_mate_in(root, mate_moves, budget);
        const auto dfs_us =
            std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - dfs_start).count();

        const auto dfpn_start = std::chrono::steady_clock::now();
        const auto dfpn = kadoka::tsumeru::prove_mate_dfpn(root, mate_moves, budget);
        const auto dfpn_us =
            std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - dfpn_start)
                .count();

        // 一致は「証明できた」と「不詰」が同じ結論になるかで判定する（未確定や予算切れは別扱い）
        const bool same = dfs.status == dfpn.status;
        ++total;
        agree += same ? 1 : 0;
        dfs_nodes += dfs.nodes;
        dfpn_nodes += dfpn.nodes;
        std::cout << "| " << name << " | " << status_name(dfs.status) << " | " << dfs.nodes << " | " << dfs_us << " | "
                  << status_name(dfpn.status) << " | " << dfpn.nodes << " | " << dfpn_us << " | "
                  << (same ? "yes" : "no") << " |\n";
    }
    std::cout << "\n局面 " << total << " 件、結論が一致 " << agree << " 件、展開の合計 本番 " << dfs_nodes
              << " / df-pn " << dfpn_nodes << "\n";
    return 0;
}
