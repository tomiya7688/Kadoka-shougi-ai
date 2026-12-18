// 涙のハートゴーレム（#309）: DCFR の割引指数を複数のゲームで比較する計測ツール。
// 使い方: namida_golem_dcfr_sweep <反復数をカンマで区切った列> <game>...  （game: kuhn / leduc / kuhn4 / kuhn5 / goofspiel4 / liars_dice3 / liars_dice4）
// 出力: ゲームごとに「更新規則・割引指数・ノード訪問数・搾取可能性」を1行ずつ書く。

#include "kadoka/namida_golem/extensive_game.hpp"
#include "kadoka/namida_golem/extra_games.hpp"
#include "kadoka/namida_golem/generic_cfr.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

using namespace kadoka::namida_golem;

namespace {

// {
//   責務: [make_named: 名前からゲームの規則を作る],
//   引数: [name: ゲーム名]
//   戻り値: [規則。知らない名前は nullptr]
// }
std::unique_ptr<GameRules> make_named(const std::string& name) {
    if (name == "kuhn") {
        return make_kuhn_rules();
    }
    if (name == "leduc") {
        return make_leduc_rules();
    }
    if (name == "kuhn4") {
        return make_kuhn_n_rules(4);
    }
    if (name == "kuhn5") {
        return make_kuhn_n_rules(5);
    }
    if (name == "goofspiel4") {
        return make_goofspiel_rules(4);
    }
    if (name == "liars_dice3") {
        return make_liars_dice_rules(3);
    }
    if (name == "liars_dice4") {
        return make_liars_dice_rules(4);
    }
    return nullptr;
}

// {
//   責務: [report: 1つの設定を指定のノード訪問数まで走らせ、搾取可能性を1行で書く],
//   引数: [game: 対象の game tree] [variant: 更新規則] [params: 割引指数] [iterations: 反復数] [label: 表示名]
//   副作用: [標準出力へ書く]
// }
void report(const std::shared_ptr<const ExplicitGame>& game, CfrVariant variant, DiscountParams params,
            std::size_t iterations, const std::string& label) {
    GenericCfrSolver solver(game, variant, params);
    solver.run(iterations);
    std::printf("%s\t%s\t%.1f\t%.1f\t%.1f\t%zu\t%llu\t%.6e\n", game->name.c_str(), label.c_str(), params.alpha,
                params.beta, params.gamma, iterations, static_cast<unsigned long long>(solver.node_visits()),
                solver.exploitability());
}

} // namespace

// {
//   責務: [main: 引数のゲームごとに、vanilla・CFR+・DCFR の割引指数の格子を走らせて表にする],
//   引数: [argv[1]: 反復数の列（カンマ区切り）] [argv[2..]: ゲーム名]
//   戻り値: [0 は成功、1 は引数不正]
// }
int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s <budget> <game>...\n", argv[0]);
        return 1;
    }
    std::vector<std::size_t> budgets;
    {
        const std::string list = argv[1];
        std::size_t start = 0;
        while (start <= list.size()) {
            const std::size_t comma = list.find(',', start);
            const std::string item = list.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
            budgets.push_back(static_cast<std::size_t>(std::strtoull(item.c_str(), nullptr, 10)));
            if (comma == std::string::npos) {
                break;
            }
            start = comma + 1;
        }
    }
    for (int i = 2; i < argc; ++i) {
        auto rules = make_named(argv[i]);
        if (!rules) {
            std::fprintf(stderr, "unknown game: %s\n", argv[i]);
            return 1;
        }
        std::string error;
        auto built = build_explicit_game(*rules, &error);
        if (!built) {
            std::fprintf(stderr, "build failed: %s\n", error.c_str());
            return 1;
        }
        auto game = std::make_shared<const ExplicitGame>(std::move(*built));
        for (std::size_t budget : budgets) {
            report(game, CfrVariant::vanilla, {}, budget, "vanilla");
            report(game, CfrVariant::plus, {}, budget, "plus");
            for (double alpha : {1.5, 2.0, 3.0}) {
                for (double beta : {0.0, -0.5, -1.0}) {
                    for (double gamma : {1.0, 2.0, 3.0}) {
                        report(game, CfrVariant::discounted, {alpha, beta, gamma}, budget, "dcfr");
                    }
                }
            }
            for (double alpha : {4.0, 5.0}) {
                report(game, CfrVariant::discounted, {alpha, -0.5, 2.0}, budget, "dcfr");
            }
            // gamma の格子の端（3）が最良になるゲームがあったため、範囲を広げた設定（#309）。
            for (double gamma : {4.0, 5.0}) {
                report(game, CfrVariant::discounted, {3.0, -0.5, gamma}, budget, "dcfr");
                report(game, CfrVariant::discounted, {3.0, 0.0, gamma}, budget, "dcfr");
            }
        }
    }
    return 0;
}
