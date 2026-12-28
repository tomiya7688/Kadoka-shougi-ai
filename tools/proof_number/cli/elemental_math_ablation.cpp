/* {"責務": "固定した駒割り評価器と固定回数で、将棋の詰み局面と通常局面の方式差を測る（Issue #436）"} */
#include "kadoka/proof_number/shogi.hpp"

#include <chrono>
#include <cmath>
#include <iostream>

namespace {

using namespace kadoka::proof_number;

/* {"責務": "MaterialEvaluator: 盤上と持駒の駒割りだけの固定評価器。方策は一様"} */
class MaterialEvaluator final : public Evaluator {
  public:
    /* {"責務": "value: 先手視点の駒割りをシグモイドにする", "引数": {"state": "履歴"}, "戻り値": {"value": "0以上1以下"}} */
    [[nodiscard]] double value(const std::string& state) const override {
        const std::string sfen = state.substr(state.rfind(';') + 1);
        double score = 0.0;
        double count = 1.0;
        for (const char c : sfen.substr(0, sfen.find(' '))) {
            const double v = piece(c);
            score += c >= 'a' ? -v : v;
        }
        const std::size_t hand = sfen.find(' ', sfen.find(' ') + 1) + 1;
        for (const char c : sfen.substr(hand, sfen.find(' ', hand) - hand)) {
            if (c >= '0' && c <= '9') {
                count = c - '0';
                continue;
            }
            score += (c >= 'a' ? -count : count) * piece(c);
            count = 1.0;
        }
        return 1.0 / (1.0 + std::exp(-score / 8.0)); // #436 仮の尺度
    }
    /* {"責務": "prior: 一様な事前確率を返す", "引数": {"state": "状態", "move": "手"}, "戻り値": {"prior": "1"}} */
    [[nodiscard]] double prior(const std::string&, const std::string&) const override {
        return 1.0;
    }

  private:
    /* {"責務": "piece: 駒の価値を返す", "引数": {"c": "SFENの駒文字"}, "戻り値": {"value": "価値。#436 仮の値"}} */
    static double piece(const char c) {
        switch (c | 0x20) {
        case 'p':
            return 1.0; // #436 仮の値
        case 'l':
            return 3.0; // #436 仮の値
        case 'n':
            return 3.0; // #436 仮の値
        case 's':
            return 5.0; // #436 仮の値
        case 'g':
            return 6.0; // #436 仮の値
        case 'b':
            return 8.0; // #436 仮の値
        case 'r':
            return 10.0; // #436 仮の値
        default:
            return 0.0;
        }
    }
};

} // namespace

/* {"責務": "main: 方式ごとの証明到達、ノード数、時間、選んだ手を出力する", "引数": {}, "戻り値": {"exit_code": "検証に失敗する証明があれば1"}, "副作用": "標準出力へ表を書く"} */
int main() {
    const ShogiProofGame game;
    const MaterialEvaluator evaluator;
    const std::pair<const char*, const char*> positions[] = {
        {"mate1", "4k4/9/4P4/9/9/9/9/9/4K4 b G 1"},
        {"mate1_pawn", "7nk/9/7P1/9/9/9/9/9/4K4 b 2G 1"},
        {"startpos", "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"},
    };
    const char* names[] = {"uct", "mcts_solver", "pn_mcts", "pn_budget", "pn_budget_dynamic"};
    int exit_code = 0;
    std::cout << "position\tvariant\tstatus\tsimulations\tnodes\tmilliseconds\tmove\n";
    for (const auto& [label, sfen] : positions) {
        for (int variant = 0; variant < 5; ++variant) {
            SearchConfig config;
            config.variant = static_cast<Variant>(variant == 4 ? 3 : variant);
            config.dynamic_budget = variant == 4;
            config.simulations = 500; // #436 比較用の仮の値
            config.evaluator = &evaluator;
            const PropositionSpec spec{Predicate::ForcedWin, Side::First, std::nullopt, game.rule_version(), sfen};
            const auto start = std::chrono::steady_clock::now();
            const SearchReport report = search(game, spec, config);
            const auto elapsed =
                std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);
            if (report.certificate && !verify_certificate(game, *report.certificate))
                exit_code = 1;
            std::cout << label << '\t' << names[variant] << '\t'
                      << (report.status == ProofStatus::Proven      ? "proven"
                          : report.status == ProofStatus::Disproven ? "disproven"
                                                                    : "unknown")
                      << '\t' << report.simulations << '\t' << report.nodes << '\t' << elapsed.count() << '\t'
                      << report.move << '\n';
        }
    }
    return exit_code;
}
