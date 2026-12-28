#include "kadoka/datagen/game_restore.hpp"
#include "kadoka/datagen/generation_game.hpp"
#include "kadoka/datagen/source_recipe.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::shogi::Position;
using namespace kadoka::datagen;

/* {
  "責務": "expect: 条件が偽なら失敗にする",
  "引数": "condition: 期待する条件 / message: 失敗理由",
  "戻り値": "なし"
} */
void expect(bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "fixtures: 序盤・中盤・持駒あり・終盤の固定局面を返す",
  "引数": "なし",
  "戻り値": "局面の列"
} */
std::vector<Position> fixtures() {
    return {
        Position::startpos(),
        Position::from_sfen("lnsgk1snl/1r4gb1/p1pppp1pp/6p2/1p5P1/2P6/PP1PPPP1P/1BG4R1/LNS1KGSNL b - 11"),
        Position::from_sfen("ln1gk2nl/1r1s2g2/p1pppp1pp/6p2/9/2P4P1/PP1PPPP1P/2G4R1/LNS1KGSNL b BSPbp 31"),
        Position::from_sfen("ln5nl/5kg2/3p1p1pp/p1p1p1p2/9/2P3P2/PP1PP1N1P/2G3SG1/LN2K3L b RBGSPbs2p 91"),
    };
}

/* {
  "責務": "config_named: 名前から参加者設定を返す",
  "引数": "name: 参加者名",
  "戻り値": "設定。無ければ失敗"
} */
LeagueParticipantConfig config_named(const std::string& name) {
    for (const auto& config : league_configs())
        if (config.name == name)
            return config;
    throw std::runtime_error("unknown config " + name);
}

/* {
  "責務": "test_all_configs: 60設定が合法手を返し、同じ seed で再現し、確率の総和が1になることを確かめる",
  "引数": "なし",
  "戻り値": "なし"
} */
void test_all_configs() {
    const DecisionContext context;
    const auto position = fixtures()[2];
    const auto legal = kadoka::shogi::generate_legal_moves(position);
    std::set<std::string> usi;
    for (const auto& move : legal)
        usi.insert(kadoka::shogi::move_to_usi(move));
    std::size_t count = 0;
    for (const auto& config : league_configs()) {
        const auto first = decide_move(position, config, context, 7);
        const auto second = decide_move(position, config, context, 7);
        expect(first && second, config.name + ": no decision");
        expect(usi.count(first->record.chosen_move) == 1, config.name + ": illegal move");
        expect(first->record.chosen_move == second->record.chosen_move, config.name + ": not reproducible");
        double total = 0.0;
        for (const auto& candidate : first->candidates)
            total += candidate.selection_probability;
        expect(std::abs(total - 1.0) < 1e-9, config.name + ": probability sum");
        expect(first->record.selection_probability > 0.0, config.name + ": chosen probability");
        ++count;
    }
    expect(count == 60, "60 configs");
}

/* {
  "責務": "test_family_features: 各 family の対象特徴が、balanced より着手分布に多く現れることを確かめる",
  "引数": "なし",
  "戻り値": "なし",
  "処理": "固定局面の全合法手の softmax 分布で対象特徴の期待値を比べる。全局面で非減少、1局面以上で増加を要求する"
} */
void test_family_features() {
    const auto& scales = default_scales();
    expect(scales.calibrated, "calibrated");
    const auto balanced = family_weights("dg_balanced");
    for (const auto& config : league_configs()) {
        if (config.special || config.selector != SelectorLevel::r0 || config.family == "dg_balanced" ||
            config.family == "dg_defense")
            continue;
        const auto weights = family_weights(config.family);
        std::size_t target = 0;
        for (std::size_t i = 0; i < kEvalFeatureCount; ++i)
            if (weights[i] > 1.0)
                target = i;
        bool increased = false;
        for (const auto& position : fixtures()) {
            std::vector<FeatureVector> features;
            for (const auto& move : kadoka::shogi::generate_legal_moves(position))
                features.push_back(move_features(position, move, scales));
            const auto expectation = [&](const auto& w) {
                double top = -1e300;
                for (const auto& f : features)
                    top = std::max(top, weighted_score(f, w));
                double total = 0.0;
                double sum = 0.0;
                for (const auto& f : features) {
                    const double p = std::exp(weighted_score(f, w) - top);
                    total += p;
                    sum += p * f[target];
                }
                return sum / total;
            };
            const double difference = expectation(weights) - expectation(balanced);
            expect(difference > -1e-9, config.family + ": target feature decreased");
            increased = increased || difference > 1e-6;
        }
        expect(increased, config.family + ": target feature never increased");
    }
    // 守備 family は玉安全 family と脅威の減少の項で区別される
    const DecisionContext context;
    bool differs = false;
    for (const auto& position : fixtures()) {
        const auto defense = decide_move(position, config_named("dg_defense_r0"), context, 1);
        const auto safety = decide_move(position, config_named("dg_king_safety_r0"), context, 1);
        for (std::size_t i = 0; i < defense->candidates.size(); ++i)
            differs =
                differs || std::abs(defense->candidates[i].static_score - safety->candidates[i].static_score) > 1e-9;
    }
    expect(differs, "dg_defense must differ from dg_king_safety");
}

/* {
  "責務": "test_specials: 頻度・cell・重み・定跡の固有規則が固定 snapshot に従うことを確かめる",
  "引数": "なし",
  "戻り値": "なし"
} */
void test_specials() {
    const auto start = Position::startpos();
    DecisionContext context;
    const auto base = decide_move(start, config_named("dg_rare_move"), context, 3);
    context.move_frequency[frequency_key(start, base->record.chosen_move)] = 1000000;
    const auto rare = decide_move(start, config_named("dg_rare_move"), context, 3);
    expect(rare->candidates[base->chosen_index].selection_probability < 0.01, "rare move weight");

    expect(mixed_weights(5) == mixed_weights(5), "weight mix reproducible");
    expect(mixed_weights(5) != mixed_weights(6), "weight mix varies");
    expect(mixed_weights(5)[0] >= 1.0 && mixed_weights(5)[1] >= 1.0, "weight mix floor");

    context.openings = {{"static_rook", "external-1", {"2g2f", "8c8d", "2f2e"}}};
    const auto book = decide_move(start, config_named("dg_opening_mix"), context, 0);
    expect(book->record.chosen_move == "2g2f" && book->opening_source_id == "external-1", "book move");
    bool broke = false;
    for (std::uint64_t seed = 0; seed < 32 && !broke; ++seed) {
        const auto other = decide_move(start, config_named("dg_opening_break"), context, seed);
        broke = other->record.chosen_move != "2g2f";
    }
    expect(broke, "opening break deviates");

    // 詰みがある局面では、全設定系の代表が勝ちの手を選ぶ
    const auto mate = Position::from_sfen("4k4/9/4P4/9/9/9/9/9/4K4 b G 1");
    for (const char* name : {"dg_balanced_r0", "dg_balanced_r3", "dg_frontier", "dg_disagreement"}) {
        const auto decision = decide_move(mate, config_named(name), context, 9);
        expect(decision->record.chosen_risk == RiskStatus::proven_win, std::string(name) + ": mate");
    }
}

/* {
  "責務": "test_games: 全参加者の対局が合法に再生でき、再現し、品質集計と出所別選択に通ることを確かめる",
  "引数": "なし",
  "戻り値": "なし"
} */
void test_games() {
    kadoka::best::ParticipantRegistry registry;
    register_league(registry);
    const auto jobs = plan_game_jobs(registry, 42, "test-v1");
    const auto configs = league_configs();
    const auto find = [&](const std::string& id) {
        for (const auto& config : configs)
            if (to_participant(config).id.value == id)
                return config;
        throw std::runtime_error("unknown participant");
    };
    const DecisionContext context;
    std::set<std::string> covered;
    std::vector<GameRecord> records;
    for (const auto& job : jobs) {
        if (covered.count(job.black_id) != 0 || covered.count(job.white_id) != 0)
            continue;
        covered.insert(job.black_id);
        covered.insert(job.white_id);
        const auto game = play_generation_game(job, find(job.black_id), find(job.white_id), context, 6);
        const auto restored = restore_history(Position::startpos().to_sfen(), game.usi_moves);
        expect(restored.sfen_by_ply.size() == game.record.moves.size() + 1, "history restore");
        expect(game.record.termination == Termination::budget_cutoff && game.record.result == GameResult::unobserved,
               "cutoff is not a draw");
        const auto again = play_generation_game(job, find(job.black_id), find(job.white_id), context, 6);
        expect(again.usi_moves == game.usi_moves, "game reproducible");
        records.push_back(game.record);
    }
    expect(!records.empty(), "games played");

    for (std::size_t i = 0; i < records.size(); ++i)
        if (i % 2 == 0) {
            records[i].source = SourceKind::external_kifu;
            records[i].usage_scope = "local";
        }
    SourceRecipe recipe;
    recipe.target_games = 10;
    const auto selected = select_training_games(records, recipe);
    std::size_t external = 0;
    for (const auto index : selected)
        external += records[index].source == SourceKind::external_kifu ? 1 : 0;
    expect(external <= 2, "external cap");
    expect(selected.size() <= 5, "no backfill beyond caps");
    expect(selected == select_training_games(records, recipe), "selection reproducible");
    recipe.max_share[3] = 0.9;
    bool rejected = false;
    try {
        static_cast<void>(select_training_games(records, recipe));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "external teacher cannot dominate");
}

} // namespace

/* {
  "責務": "main: 軽量評価・着手判断・固有規則・対局生成・出所別選択の試験を実行する",
  "引数": "なし",
  "戻り値": "成功は0、失敗は1"
} */
int main() {
    try {
        test_all_configs();
        test_family_features();
        test_specials();
        test_games();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "data_generation_agent_test passed\n";
    return 0;
}
