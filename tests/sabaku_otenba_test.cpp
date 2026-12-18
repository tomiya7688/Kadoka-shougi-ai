#include "kadoka/best/manifest.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/sabaku/sabaku_otenba.hpp"
#include "kadoka/training/checkpoint_manager.hpp"

#include <exception>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using kadoka::sabaku::choose_move;
using kadoka::sabaku::SabakuOtenbaConfig;
using kadoka::sabaku::SabakuOtenbaDecision;
using kadoka::sabaku::StopReason;
using kadoka::shogi::Position;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [test_startpos_completes_depth: 初期局面で合法手を選び、目標深さまで完了することを確かめる],
//   処理: [1: 深さ2で探索する] [2: 手が合法手に含まれることを確かめる] [3: trace を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [条件が崩れたらruntime_error]
// }
void test_startpos_completes_depth() {
    const Position position = Position::startpos();
    SabakuOtenbaConfig config;
    config.max_depth = 2;
    const SabakuOtenbaDecision decision = choose_move(position, config);

    require(decision.move.has_value(), "startpos must return a move");
    const auto legal = kadoka::shogi::generate_legal_moves(position);
    bool found = false;
    for (const auto& move : legal) {
        if (move.to == decision.move->to && move.from == decision.move->from && move.drop_piece == decision.move->drop_piece &&
            move.promote == decision.move->promote)
            found = true;
    }
    require(found, "returned move must be legal");
    require(decision.trace.depth_reached == 2, "depth must reach 2");
    require(decision.trace.stop_reason == StopReason::depth_completed, "stop reason must be depth_completed");
    require(decision.trace.nodes > 0, "trace must count nodes");
}

// {
//   責務: [test_mate_has_no_move: 合法手が無い局面で、手を返さずno_legal_moveにすることを確かめる],
//   処理: [1: 詰みの局面で探索する] [2: 手が空であることを確かめる] [3: 停止理由を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [条件が崩れたらruntime_error]
// }
void test_mate_has_no_move() {
    // 後手玉1一、先手金2二（王手）。後手には合法手が無い（alpha_beta_search_test と同じ局面）。
    const Position position = Position::from_sfen("8k/7G1/7L1/9/9/9/9/9/K8 w - 1");
    const SabakuOtenbaDecision decision = choose_move(position, SabakuOtenbaConfig{});
    require(!decision.move.has_value(), "mated position must not return a move");
    require(decision.trace.stop_reason == StopReason::no_legal_move, "stop reason must be no_legal_move");
}

// {
//   責務: [test_budget_exhausted: ノード上限で目標深さに届かない時、予算切れとして報告することを確かめる],
//   処理: [1: ノード上限1で探索する] [2: 停止理由がbudget_exhaustedであることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [条件が崩れたらruntime_error]
// }
void test_budget_exhausted() {
    SabakuOtenbaConfig config;
    config.node_limit = 1;
    const SabakuOtenbaDecision decision = choose_move(Position::startpos(), config);
    require(decision.trace.stop_reason == StopReason::budget_exhausted, "node limit 1 must report budget_exhausted");
    require(decision.trace.depth_reached < config.max_depth, "depth must be below target");
}

// {
//   責務: [test_deterministic_and_seed_recorded: 同じ設定で同じ手になり、seedがtraceに残ることを確かめる],
//   処理: [1: seedを変えて2回探索する] [2: 手と評価値が同じことを確かめる] [3: seedが記録されることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [条件が崩れたらruntime_error]
// }
void test_deterministic_and_seed_recorded() {
    SabakuOtenbaConfig first;
    first.max_depth = 2;
    first.seed = 7;
    SabakuOtenbaConfig second = first;
    second.seed = 99;
    const SabakuOtenbaDecision a = choose_move(Position::startpos(), first);
    const SabakuOtenbaDecision b = choose_move(Position::startpos(), second);
    require(a.move.has_value() && b.move.has_value(), "both searches must return a move");
    require(a.move->to == b.move->to && a.move->from == b.move->from, "same position must give the same move");
    require(a.trace.score == b.trace.score, "same position must give the same score");
    require(a.trace.seed == 7 && b.trace.seed == 99, "seed must be recorded in trace");
}

// {
//   責務: [test_invalid_config_rejected: 範囲外の探索予算を拒否することを確かめる],
//   処理: [1: 深さ0・ノード上限0・時間上限0を順に渡す] [2: いずれもinvalid_argumentになることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [条件が崩れたらruntime_error]
// }
void test_invalid_config_rejected() {
    SabakuOtenbaConfig depth;
    depth.max_depth = 0;
    SabakuOtenbaConfig nodes;
    nodes.node_limit = 0;
    SabakuOtenbaConfig time;
    time.time_limit_ms = 0;
    int rejected = 0;
    for (const auto* config : {&depth, &nodes, &time}) {
        try {
            static_cast<void>(choose_move(Position::startpos(), *config));
        } catch (const std::invalid_argument&) {
            ++rejected;
        }
    }
    require(rejected == 3, "all three invalid budgets must be rejected");
}

// {
//   責務: [test_manifest_is_valid_raw: 構成manifestが検証を通り、raw層で構成要素を持つことを確かめる],
//   処理: [1: manifestを作る] [2: 検証とシリアライズ往復を確かめる] [3: 層と構成要素数を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [条件が崩れたらruntime_error]
// }
void test_manifest_is_valid_raw() {
    const kadoka::best::KadokaBestManifest manifest = kadoka::sabaku::build_manifest(SabakuOtenbaConfig{});
    require(kadoka::best::validate_manifest(manifest).empty(), "manifest must pass validation");
    require(manifest.layer == kadoka::best::LayerType::raw, "layer must be raw");
    require(manifest.components.size() == 2, "manifest must list search and evaluation");
    require(manifest.package_version == "sabaku_otenba-v1", "package_version must be sabaku_otenba-v1");
    const std::string json = kadoka::best::serialize_manifest(manifest);
    const kadoka::best::KadokaBestManifest restored = kadoka::best::deserialize_manifest(json);
    require(restored.config_hash == manifest.config_hash, "round trip must keep config_hash");
}

// {
//   責務: [test_checkpoint_roundtrip: 重みを保存して読み直すと同じになり、構成違いの読込を拒否することを確かめる],
//   処理: [1: 一時directoryにlatestを保存する] [2: 同じ設定で重みが一致することを確かめる] [3: 探索予算を変えた設定とdataset版違いの読込が拒否されることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [一時directoryを作って消す],
//   エラー: [条件が崩れたらruntime_error]
// }
void test_checkpoint_roundtrip() {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "kadoka_sabaku_otenba_checkpoint_test";
    std::filesystem::remove_all(dir);
    {
        kadoka::training::CheckpointManager manager(dir, 2);
        const std::vector<std::uint8_t> weights{1, 2, 3, 250};
        const SabakuOtenbaConfig config;
        const std::filesystem::path saved = kadoka::sabaku::save_sabaku_checkpoint(manager, config, weights, 5, "league-v1");
        const auto latest = manager.latest_path();
        require(latest.has_value() && *latest == saved, "latest pointer must name the saved checkpoint");
        require(kadoka::sabaku::load_sabaku_weights(saved, config, "league-v1") == weights, "weights must round trip");

        SabakuOtenbaConfig other;
        other.max_depth = 4;
        bool rejected_config = false;
        try {
            static_cast<void>(kadoka::sabaku::load_sabaku_weights(saved, other, "league-v1"));
        } catch (const std::runtime_error&) {
            rejected_config = true;
        }
        require(rejected_config, "a different search budget must be rejected");

        bool rejected_dataset = false;
        try {
            static_cast<void>(kadoka::sabaku::load_sabaku_weights(saved, config, "league-v2"));
        } catch (const std::runtime_error&) {
            rejected_dataset = true;
        }
        require(rejected_dataset, "a different dataset version must be rejected");
    }
    std::filesystem::remove_all(dir);
}

// {
//   責務: [test_register_pool_participant: AI Poolへ登録でき、同じ設定の再登録は重複拒否され、探索予算の変更は別IDになることを確かめる],
//   処理: [1: 登録して個体が見つかることを確かめる] [2: 同じ設定の再登録が重複として拒否されることを確かめる] [3: 探索予算を変えるとIDが変わることを確かめる] [4: 直列化の往復を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [条件が崩れたらruntime_error]
// }
void test_register_pool_participant() {
    kadoka::best::ParticipantRegistry registry;
    const SabakuOtenbaConfig config;
    const kadoka::best::ParticipantId id = kadoka::sabaku::register_sabaku_otenba(registry, config);
    const kadoka::best::Participant* found = registry.find(id);
    require(found != nullptr, "registered participant must be found");
    require(found->family == "sabaku_otenba", "family must be sabaku_otenba");
    require(found->kind == kadoka::best::ParticipantKind::experimental, "kind must be experimental");

    // 同じ設定の再登録は、Registryの重複拒否により失敗しなければならない（個体IDは設定から決まる）。
    bool duplicate_rejected = false;
    try {
        static_cast<void>(kadoka::sabaku::register_sabaku_otenba(registry, config));
    } catch (const std::exception&) {
        duplicate_rejected = true;
    }
    require(duplicate_rejected, "same config must be rejected as a duplicate");
    require(registry.participants().size() == 1, "duplicate must not add a second participant");

    SabakuOtenbaConfig deeper;
    deeper.max_depth = 4;
    const kadoka::best::ParticipantId other = kadoka::sabaku::register_sabaku_otenba(registry, deeper);
    require(!(other == id), "different search budget must give a different participant id");

    const std::string serialized = kadoka::best::serialize_registry(registry);
    const kadoka::best::ParticipantRegistry restored = kadoka::best::deserialize_registry(serialized);
    require(restored.participants().size() == 2, "round trip must keep both participants");
}

// {
//   責務: [test_fixed_benchmark: 固定条件の対局が集計として矛盾せず、同じ条件で同じ結果になることを確かめる],
//   処理: [1: 手数上限の小さい固定条件で2局行う] [2: 勝敗・引分の合計と対局数を確かめる] [3: 得点率の範囲を確かめる] [4: 同じ条件で再実行して一致することを確かめる] [5: 範囲外の条件を拒否する],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [条件が崩れたらruntime_error]
// }
void test_fixed_benchmark() {
    kadoka::sabaku::BenchmarkConfig config;
    config.games = 2;
    config.max_plies = 6;
    config.sabaku.max_depth = 2;
    config.baseline_depth = 2;
    const kadoka::sabaku::BenchmarkResult first = kadoka::sabaku::run_fixed_benchmark(config);
    require(first.games == 2, "games must be 2");
    require(first.sabaku_wins + first.baseline_wins + first.draws == 2, "wins and draws must add up to games");
    require(first.score >= 0.0 && first.score <= 1.0, "score must be between 0 and 1");
    require(first.game_records.size() == 2, "each game must have a record");

    const kadoka::sabaku::BenchmarkResult second = kadoka::sabaku::run_fixed_benchmark(config);
    require(second.score == first.score && second.game_records == first.game_records,
            "same fixed condition must give the same result");

    kadoka::sabaku::BenchmarkConfig invalid = config;
    invalid.games = 0;
    bool rejected = false;
    try {
        static_cast<void>(kadoka::sabaku::run_fixed_benchmark(invalid));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "games 0 must be rejected");
}

} // namespace

int main() {
    try {
        test_startpos_completes_depth();
        test_mate_has_no_move();
        test_budget_exhausted();
        test_deterministic_and_seed_recorded();
        test_invalid_config_rejected();
        test_manifest_is_valid_raw();
        test_checkpoint_roundtrip();
        test_register_pool_participant();
        test_fixed_benchmark();
    } catch (const std::exception& error) {
        std::cerr << "sabaku_otenba_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "sabaku_otenba_test: 9 tests passed\n";
    return 0;
}
