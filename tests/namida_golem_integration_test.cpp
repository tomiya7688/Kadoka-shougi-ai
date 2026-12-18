// 涙のハートゴーレム（#309）の追加部品を検証する。
// 検証: 追加ゲーム（Kuhn 4/5 階級・Goofspiel 4・Liar's dice 3/4 面）の game tree と CFR+ の収束、
// AI Pool と League 登録（個体 Registry と Rating・対戦表）、Preset レジストリ、Expert 報告の直列化。

#include "kadoka/ai_package/preset_manifest.hpp"
#include "kadoka/namida_golem/expert_interface.hpp"
#include "kadoka/namida_golem/extensive_game.hpp"
#include "kadoka/namida_golem/extra_games.hpp"
#include "kadoka/namida_golem/generic_cfr.hpp"
#include "kadoka/namida_golem/league_pool.hpp"
#include "kadoka/namida_golem/regret_pipeline.hpp"
#include "kadoka/preset_checkpoint/preset_registry.hpp"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace {

using namespace kadoka::namida_golem;

int g_failures = 0;

// {
//   責務: [expect: 条件を検査し、失敗を標準エラーへ記録する],
//   引数: [condition: 期待する条件] [message: 失敗時の説明]
//   副作用: [失敗時は g_failures を増やす]
// }
void expect(bool condition, const std::string& message) {
    if (!condition) {
        ++g_failures;
        std::cerr << "FAILED: " << message << '\n';
    }
}

// {
//   責務: [build: 規則から game tree を作る],
//   引数: [rules: 規則]
//   戻り値: [game tree の共有ポインタ。失敗は検査の失敗にして空を返す]
// }
std::shared_ptr<const ExplicitGame> build(const GameRules& rules) {
    std::string error;
    auto game = build_explicit_game(rules, &error);
    expect(game.has_value(), "game tree の構築に失敗: " + error);
    return game ? std::make_shared<const ExplicitGame>(*game) : nullptr;
}

// {
//   責務: [check_extra_game: 追加ゲームの tree の整合（確率の和・零和・合法手）と CFR+ の収束を検査する],
//   引数: [rules: 規則] [nodes: 期待する節点数] [infosets: 期待する情報集合数] [iterations: CFR+ の反復数] [limit: 搾取可能性の上限]
// }
void check_extra_game(const GameRules& rules, std::size_t nodes, std::size_t infosets, std::size_t iterations,
                      double limit) {
    const auto game = build(rules);
    if (!game) {
        return;
    }
    const std::string name = game->name;
    expect(game->nodes.size() == nodes, name + " の節点数: " + std::to_string(game->nodes.size()));
    expect(game->infosets.size() == infosets, name + " の情報集合数: " + std::to_string(game->infosets.size()));
    for (const GameNode& node : game->nodes) {
        if (node.kind == GameNode::Kind::chance) {
            double total = 0.0;
            for (double p : node.probabilities) {
                total += p;
            }
            expect(std::abs(total - 1.0) < 1e-12, name + " の chance の確率の和が1でない");
        }
        if (node.kind == GameNode::Kind::terminal) {
            expect(std::abs(node.utility[0] + node.utility[1]) < 1e-12, name + " が零和でない");
        }
    }
    GenericCfrSolver solver(game, CfrVariant::plus);
    const double before = solver.exploitability();
    solver.run(iterations);
    const double after = solver.exploitability();
    expect(after < before, name + " の搾取可能性が下がらない");
    expect(after < limit,
           name + " の搾取可能性 " + std::to_string(after) + " が上限 " + std::to_string(limit) + " 以上");
    // 一様戦略より、収束した戦略のゲーム値は零和の両席平均で 0 に近い（先手後手の差があっても席平均で相殺）。
    const auto v = solver.values();
    expect(std::abs(v[0] + v[1]) < 1e-9, name + " の期待利得の和が0でない");
}

// {
//   責務: [check_extra_games: 追加ゲーム5種を検査する],
//   副作用: [検査の失敗を記録する]
// }
void check_extra_games() {
    expect(make_kuhn_n_rules(2) == nullptr && make_kuhn_n_rules(10) == nullptr, "範囲外の階級数は nullptr");
    expect(make_goofspiel_rules(1) == nullptr && make_goofspiel_rules(7) == nullptr, "範囲外の札数は nullptr");
    expect(make_liars_dice_rules(1) == nullptr && make_liars_dice_rules(7) == nullptr, "範囲外の目数は nullptr");
    check_extra_game(*make_kuhn_n_rules(4), 109, 16, 3000, 0.005);
    check_extra_game(*make_kuhn_n_rules(5), 181, 20, 3000, 0.005);
    check_extra_game(*make_goofspiel_rules(4), 2229, 1474, 600, 0.005);
    check_extra_game(*make_liars_dice_rules(3), 604, 96, 600, 0.005);
    check_extra_game(*make_liars_dice_rules(4), 4145, 512, 600, 0.005);
}

// {
//   責務: [check_league: Kuhn poker で AI Pool（学習した戦略・古い snapshot・固定方策3種）の総当たりと Registry・Rating を検査する],
//   副作用: [検査の失敗を記録する]
// }
void check_league() {
    const auto game = build(*make_kuhn_rules());
    if (!game) {
        return;
    }
    GenericCfrSolver early(game, CfrVariant::plus);
    early.run(3);
    GenericCfrSolver learner(game, CfrVariant::plus);
    learner.run(2000);
    std::vector<PoolEntry> entries;
    entries.push_back(make_solver_entry(learner, "learner", "plus"));
    entries.push_back(make_solver_entry(early, "snapshot", "plus"));
    for (const char* kind : {"uniform", "first", "last"}) {
        entries.push_back(make_fixed_entry(*game, kind));
    }
    const LeagueReport report = run_league(*game, entries, 3000, 20260101);
    expect(report.registry.participants().size() == 5, "Registry の登録数が5でない");
    expect(report.names.size() == 5 && report.matchup.size() == 5, "対戦表の大きさが違う");
    double learner_rating = 0.0;
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const auto* snap = report.ratings.find(entries[i].participant.id);
        expect(snap != nullptr && snap->games > 0, entries[i].name + " の Rating に対局が無い");
        if (i == 0 && snap != nullptr) {
            learner_rating = snap->rating;
        }
    }
    // Rating は勝敗の数だけで更新される。Kuhn poker は賭け金の差で勝敗が決まらないゲームのため、
    // チップの期待値を最大にする戦略は勝ち数の Rating で固定方策より高くならない（実測。順位は表示のみで検査しない）。
    for (std::size_t i = 0; i < entries.size(); ++i) {
        expect(report.ratings.find(entries[i].participant.id)->games == 2 * (entries.size() - 1) * 3000,
               entries[i].name + " の対局数が合わない");
    }
    for (std::size_t i = 2; i < entries.size(); ++i) {
        // 両席の厳密な期待利得の平均が正（学習した戦略が固定方策にチップで勝ち越す）。
        const double seat_average = (report.matchup[0][i] - report.matchup[i][0]) / 2.0;
        expect(seat_average > 0.0, "学習した戦略が " + entries[i].name + " に厳密な期待値で勝ち越さない");
    }
    // 厳密な対戦表では、均衡に近い戦略は誰にも席平均で（搾取可能性の2倍を超えて）負けない。
    for (std::size_t i = 1; i < entries.size(); ++i) {
        const double seat_average = (report.matchup[0][i] - report.matchup[i][0]) / 2.0;
        expect(seat_average > -2.0 * learner.exploitability(),
               "学習した戦略が " + entries[i].name + " に搾取可能性を超えて負ける");
    }
    // 保存して復元しても Rating が変わらない。
    const auto text = kadoka::league::serialize_rating_store(report.ratings);
    const auto restored = kadoka::league::deserialize_rating_store(text);
    expect(kadoka::league::serialize_rating_store(restored) == text, "Rating の保存と復元が一致しない");
    // 同じ設定の個体 ID は同じになり、反復数が違えば別になる。
    const PoolEntry again = make_solver_entry(learner, "learner", "plus");
    expect(again.participant.id == entries[0].participant.id, "同じ設定の個体 ID が一致しない");
    expect(entries[0].participant.id != entries[1].participant.id, "反復数の違う個体の ID が同じ");
    bool rejected = false;
    try {
        static_cast<void>(make_fixed_entry(*game, "unknown"));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "未知の固定方策が拒否されない");
    std::vector<PoolEntry> duplicate{entries[0], entries[0]};
    rejected = false;
    try {
        static_cast<void>(run_league(*game, duplicate, 1, 1));
    } catch (const std::exception&) {
        rejected = true;
    }
    expect(rejected, "個体 ID の重複が拒否されない");
    std::cout << "league: learner rating " << learner_rating;
    for (std::size_t i = 1; i < entries.size(); ++i) {
        std::cout << " / " << entries[i].name << " " << report.ratings.find(entries[i].participant.id)->rating;
    }
    std::cout << '\n';
}

// {
//   責務: [check_preset_registry: Preset レジストリの登録・検索・重複拒否・保存先の規則を検査する],
//   副作用: [一時 directory を作り、終了時に消す。検査の失敗を記録する]
// }
void check_preset_registry() {
    using kadoka::shogi::ai_package::deserialize_preset_manifest;
    using kadoka::shogi::preset_checkpoint::PresetCheckpointError;
    using kadoka::shogi::preset_checkpoint::PresetOrigin;
    using kadoka::shogi::preset_checkpoint::PresetRegistry;
    const auto manifest = deserialize_preset_manifest(R"JSON({
  "schema": "kadoka.preset_manifest",
  "schema_version": 1,
  "id": "cfr-generic",
  "version": "1.0.0",
  "kind": "technique",
  "compatible_games": ["kuhn_poker", "leduc_poker", "goofspiel_4"],
  "required_capabilities": ["game_tree_enumeration", "information_set_keys", "terminal_utility"],
  "learning": "trainable",
  "config": {"variant": "discounted", "alpha": 3.0, "beta": -0.5, "gamma": 2.0}
})JSON");
    PresetRegistry registry;
    registry.register_preset(manifest, "sha256:cfg-a");
    expect(registry.find("cfr-generic") != nullptr, "登録した Preset が見つからない");
    expect(registry.find("missing") == nullptr, "未登録の Preset が見つかる");
    expect(registry.ids_for_game("leduc_poker").size() == 1, "対応ゲームの検索に失敗");
    expect(registry.ids_for_game("shogi").empty(), "対応しないゲームに ID が返る");
    bool rejected = false;
    try {
        registry.register_preset(manifest, "sha256:cfg-a");
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "同じ ID の二重登録が拒否されない");
    auto bad = manifest;
    bad.id = "Bad ID";
    rejected = false;
    try {
        registry.register_preset(bad, "sha256:cfg-a");
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "不正な manifest が拒否されない");
    expect(registry.serialize().rfind("kadoka.preset_registry.v1\ncfr-generic\t1.0.0\ttechnique\ttrainable\t", 0) == 0,
           "直列化の形式が違う");

    const auto unique = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto root = std::filesystem::temp_directory_path() / ("namida-preset-registry-" + std::to_string(unique));
    std::filesystem::create_directories(root);
    auto store = registry.open_store("cfr-generic", root, PresetOrigin::user);
    expect(store.directory() == root / "users" / "cfr-generic" / "lineage-1", "利用者の保存先が users/ 配下でない");
    rejected = false;
    try {
        static_cast<void>(registry.open_store("cfr-generic", root, PresetOrigin::user, "official-ai"));
    } catch (const PresetCheckpointError&) {
        rejected = true;
    }
    expect(rejected, "利用者の Preset が公式の名前空間を指定しても拒否されない");
    rejected = false;
    try {
        static_cast<void>(registry.open_store("unknown", root, PresetOrigin::user));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "未登録の Preset の store が開ける");
    std::error_code ignored;
    std::filesystem::remove_all(root, ignored);
}

// {
//   責務: [check_expert_interface: Expert 抽象経由の報告取得と、直列化の往復・拒否を検査する],
//   副作用: [検査の失敗を記録する]
// }
void check_expert_interface() {
    const auto game = build(*make_kuhn_rules());
    if (!game) {
        return;
    }
    auto solver = std::make_shared<GenericCfrSolver>(game, CfrVariant::plus);
    solver->run(500);
    const RegretExpert expert(solver, 0.05);
    const Expert& base = expert;
    expect(base.expert_id() == "regret-counterfactual", "Expert の ID が違う");
    expect(!base.query("no-such-key").has_value(), "未知の局面に報告が返る");
    std::size_t checked = 0;
    for (const InfosetInfo& info : game->infosets) {
        const auto report = base.query(info.key);
        expect(report.has_value(), "情報集合 " + info.key + " の報告が無い");
        if (!report) {
            continue;
        }
        const std::string text = serialize_expert_report(*report);
        std::string error;
        const auto parsed = parse_expert_report(text, &error);
        expect(parsed.has_value(), "報告の読み戻しに失敗: " + error);
        if (parsed) {
            expect(serialize_expert_report(*parsed) == text, "報告の往復が一致しない");
            expect(parsed->candidates == report->candidates, "候補が往復で変わる");
        }
        ++checked;
    }
    expect(checked == game->infosets.size(), "全情報集合を確認できていない");
    std::string error;
    expect(!parse_expert_report("bad\n", &error).has_value(), "版の違う報告が受理される");
    auto report = *base.query(game->infosets[0].key);
    report.action_probability[0] += 0.5;
    bool rejected = false;
    try {
        static_cast<void>(serialize_expert_report(report));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "確率の和が1でない報告が直列化できる");
}

} // namespace

// {
//   責務: [check_learning_run: 学習の実行が自分のゲームで割引指数を選び、その記録を学習記録と個体の設定へ残すことを検査する],
//   副作用: [失敗を g_failures に数える]
// }
void check_learning_run() {
    const auto kuhn = build(*make_kuhn_rules());
    const auto goof = build(*make_goofspiel_rules(4));
    const LearningRun a = run_learning(kuhn, 200, 5000);
    const LearningRun b = run_learning(goof, 200, 5000);
    expect(a.selection_json.find("\"game\":\"" + kuhn->name + "\"") != std::string::npos, "選択の記録にゲーム名が入る");
    expect(a.selection.trials.size() == default_discount_candidates().size(), "全候補を計測する");
    expect(a.selection.chosen.alpha == a.solver.params().alpha && a.selection.chosen.gamma == a.solver.params().gamma,
           "学習に選んだ値を使う");
    expect(a.solver.variant() == CfrVariant::discounted, "選んだ値を使う更新規則は discounted");
    expect(a.solver.discount_selection() == a.selection_json, "ソルバーが選択の記録を持つ");
    expect(!a.records.empty(), "学習記録がある");
    for (const CounterfactualRecord& record : a.records) {
        expect(record.discount_selection == a.selection_json, "全ての学習記録に選択の記録が入る");
    }
    expect(b.selection_json.find("\"game\":\"" + goof->name + "\"") != std::string::npos,
           "別ゲームは自分の選択の記録を持つ");
    expect(a.selection_json != b.selection_json, "ゲームごとに別々に計測する");
    const PoolEntry entry = make_solver_entry(a.solver, "learner", "auto");
    GenericCfrSolver plain(kuhn, CfrVariant::discounted, a.selection.chosen);
    plain.run(200);
    const PoolEntry other = make_solver_entry(plain, "learner", "auto");
    expect(entry.participant.id != other.participant.id, "個体の設定に選択の記録が含まれる");
    bool threw = false;
    try {
        (void)run_learning(kuhn, 10, 0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "自己計測の budget が0なら拒否する");
}

// {
//   責務: [main: 追加部品の検査を順に実行する],
//   戻り値: [全検査成功なら 0、失敗があれば 1]
// }
int main() {
    check_extra_games();
    check_league();
    check_preset_registry();
    check_expert_interface();
    check_learning_run();
    if (g_failures != 0) {
        std::cerr << g_failures << " 件の検査が失敗しました\n";
        return 1;
    }
    std::cout << "namida_golem_integration_test: すべて成功\n";
    return 0;
}
