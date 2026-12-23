#include "kadoka/best/participant_registry.hpp"
#include "kadoka/position.hpp"
#include "kadoka/tsumeru/league.hpp"
#include "kadoka/tsumeru/mate_proof.hpp"
#include "kadoka/tsumeru/mate_search.hpp"
#include "kadoka/tsumeru/participant.hpp"
#include "kadoka/tsumeru/tuning.hpp"

#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <vector>

using kadoka::tsumeru::attacker_node;
using kadoka::tsumeru::budget_stop;
using kadoka::tsumeru::collect_league_stats;
using kadoka::tsumeru::defender_node;
using kadoka::tsumeru::LeagueStats;
using kadoka::tsumeru::MateProof;
using kadoka::tsumeru::ProofStatus;
using kadoka::tsumeru::prove_mate;
using kadoka::tsumeru::SearchBudget;
using kadoka::tsumeru::StopReason;
using kadoka::tsumeru::tune_after_league;
using kadoka::tsumeru::TuningConfig;
using kadoka::tsumeru::TuningPolicy;
using kadoka::tsumeru::update_tuning;

// {
//   責務: [check: 条件がfalseならテストを失敗させる],
//   処理: [1: 失敗理由を例外で通知する],
//   引数: [condition: 検証条件] [message: 失敗理由],
//   戻り値: []
// }
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [proven: 証明済みの MateProof を作る],
//   処理: [1: 指定の手数とノード数で Proven を組み立てる],
//   引数: [length: 詰みまでの手数] [nodes: 使用ノード数],
//   戻り値: [Proven の MateProof]
// }
MateProof proven(const int length, const std::uint64_t nodes = 1) {
    return MateProof{ProofStatus::Proven, length, StopReason::None, nodes};
}

// {
//   責務: [disproven: 不詰の MateProof を作る],
//   処理: [1: Disproven を組み立てる],
//   引数: [nodes: 使用ノード数],
//   戻り値: [Disproven の MateProof]
// }
MateProof disproven(const std::uint64_t nodes = 1) {
    return MateProof{ProofStatus::Disproven, 0, StopReason::None, nodes};
}

// {
//   責務: [unknown: 結論不明の MateProof を作る],
//   処理: [1: 指定の理由で Unknown を組み立てる],
//   引数: [stop: 不明の理由] [nodes: 使用ノード数],
//   戻り値: [Unknown の MateProof]
// }
MateProof unknown(const StopReason stop, const std::uint64_t nodes = 1) {
    return MateProof{ProofStatus::Unknown, 0, stop, nodes};
}

// {
//   責務: [test_attacker_node: 攻め側節点の証明・不詰・不明の合成を検査する],
//   処理: [
//     1: 候補なしが NoCandidate の不詰になることを確認する,
//     2: 証明済みの子から最短手数+1の証明になることを確認する,
//     3: 全子が不詰なら不詰、不明が混じれば不明になることを確認する,
//     4: 証明と不明が混じれば証明を優先することを確認する,
//     5: ノード数が子の合計になることを確認する
//   ],
//   引数: [],
//   戻り値: []
// }
void test_attacker_node() {
    const MateProof none = attacker_node({});
    check(none.status == ProofStatus::Disproven, "no candidate must be disproven");
    check(none.stop == StopReason::NoCandidate, "no candidate must report NoCandidate");

    const MateProof mate = attacker_node({proven(3, 10), proven(1, 4), disproven(2)});
    check(mate.status == ProofStatus::Proven, "one proven child must prove");
    check(mate.mate_length == 2, "attacker must add one ply to the shortest proven child");
    check(mate.nodes == 16, "nodes must be the sum of children");

    const MateProof all_no = attacker_node({disproven(), disproven()});
    check(all_no.status == ProofStatus::Disproven && all_no.stop == StopReason::None,
          "all disproven children must disprove without a stop reason");

    const MateProof budget = attacker_node({disproven(), unknown(StopReason::NodeBudget)});
    check(budget.status == ProofStatus::Unknown, "unknown child must not become disproven");
    check(budget.stop == StopReason::NodeBudget, "unknown must keep the child stop reason");

    const MateProof mixed = attacker_node({unknown(StopReason::DepthLimit), proven(5)});
    check(mixed.status == ProofStatus::Proven && mixed.mate_length == 6,
          "a proven child must win over unknown children");
}

// {
//   責務: [test_defender_node: 受け側節点の全応手検査と不明の伝播を検査する],
//   処理: [
//     1: 全応手が証明済みなら最長手数+1の証明になることを確認する,
//     2: 応手が0件で列挙完了なら手数0の詰みになることを確認する,
//     3: 不詰の応手があれば、他が不明でも不詰になることを確認する,
//     4: 列挙が不完全なら、全応手が証明済みでも不明になることを確認する,
//     5: 不明の応手が残れば不明の理由を引き継ぐことを確認する
//   ],
//   引数: [],
//   戻り値: []
// }
void test_defender_node() {
    const MateProof mated = defender_node({}, true);
    check(mated.status == ProofStatus::Proven && mated.mate_length == 0,
          "no legal reply with complete enumeration must be an immediate mate");

    const MateProof all_mate = defender_node({proven(2), proven(4), proven(2)}, true);
    check(all_mate.status == ProofStatus::Proven && all_mate.mate_length == 5,
          "defender must take the longest reply plus one ply");

    const MateProof refuted = defender_node({unknown(StopReason::NodeBudget), disproven()}, true);
    check(refuted.status == ProofStatus::Disproven, "a refuting reply must disprove the node");

    const MateProof refuted_incomplete = defender_node({disproven()}, false);
    check(refuted_incomplete.status == ProofStatus::Disproven,
          "a refuting reply stays valid even when enumeration is incomplete");

    const MateProof incomplete = defender_node({proven(2), proven(2)}, false);
    check(incomplete.status == ProofStatus::Unknown, "incomplete replies must be unknown");
    check(incomplete.stop == StopReason::IncompleteReplies, "incomplete replies must report IncompleteReplies");

    const MateProof empty_incomplete = defender_node({}, false);
    check(empty_incomplete.status == ProofStatus::Unknown,
          "empty replies without complete enumeration must not be a mate");

    const MateProof depth = defender_node({proven(1), unknown(StopReason::DepthLimit)}, true);
    check(depth.status == ProofStatus::Unknown && depth.stop == StopReason::DepthLimit,
          "unknown reply must propagate its stop reason");
}

// {
//   責務: [test_budget_stop: 予算の超過判定を検査する],
//   処理: [1: 境界値で None と各超過理由が返ることを確認する],
//   引数: [],
//   戻り値: []
// }
void test_budget_stop() {
    const SearchBudget budget{100, 5};
    check(budget_stop(100, 5, budget) == StopReason::None, "limits themselves are within budget");
    check(budget_stop(101, 5, budget) == StopReason::NodeBudget, "node overflow must be NodeBudget");
    check(budget_stop(100, 6, budget) == StopReason::DepthLimit, "depth overflow must be DepthLimit");
}

// {
//   責務: [expect_throw: 関数が invalid_argument を投げることを検証する],
//   処理: [1: 関数を実行し、invalid_argument を確認する],
//   引数: [action: 検証対象の処理],
//   戻り値: []
// }
template <typename Action> void expect_throw(Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("invalid input should be rejected");
}

// {
//   責務: [test_update_tuning: リーグ結果による予算の決定的な調整を検査する],
//   処理: [
//     1: 証明件数0で設定が変わらないことを確認する,
//     2: 未確定率が高ければ予算が増え版番号が上がることを確認する,
//     3: 未確定率が低ければ予算が減ることを確認する,
//     4: 中間の未確定率では設定が変わらないことを確認する,
//     5: 上限・下限で止まり、版番号が上がらないことを確認する,
//     6: 繰り返すと上限へ収束することを確認する,
//     7: 矛盾する入力と方針を拒否することを確認する
//   ],
//   引数: [],
//   戻り値: []
// }
void test_update_tuning() {
    const TuningConfig base;
    check(base.node_budget == 200000 && base.depth_limit == 15 && base.version == 1,
          "default tuning values changed unexpectedly");

    const TuningConfig none = update_tuning(base, LeagueStats{0, 0});
    check(none.node_budget == base.node_budget && none.version == base.version,
          "no proof attempts must keep the config");

    const TuningConfig raised = update_tuning(base, LeagueStats{100, 75});
    check(raised.node_budget == 250000 && raised.version == 2, "high unknown rate must raise budget");

    const TuningConfig lowered = update_tuning(base, LeagueStats{100, 0});
    check(lowered.node_budget == 180000 && lowered.version == 2, "low unknown rate must lower budget");

    const TuningConfig steady = update_tuning(base, LeagueStats{100, 10});
    check(steady.node_budget == base.node_budget && steady.version == base.version,
          "middle unknown rate must keep budget");

    const TuningPolicy policy;
    const TuningConfig at_max{policy.max_node_budget, 15, 3};
    const TuningConfig capped = update_tuning(at_max, LeagueStats{10, 10}, policy);
    check(capped.node_budget == policy.max_node_budget && capped.version == 3,
          "raise must stop at the maximum without bumping version");

    const TuningConfig at_min{policy.min_node_budget, 15, 3};
    const TuningConfig floored = update_tuning(at_min, LeagueStats{10, 0}, policy);
    check(floored.node_budget == policy.min_node_budget && floored.version == 3,
          "lower must stop at the minimum without bumping version");

    TuningConfig loop = base;
    for (int i = 0; i < 60; ++i)
        loop = update_tuning(loop, LeagueStats{10, 10}, policy);
    check(loop.node_budget == policy.max_node_budget, "repeated high unknown rate must reach the maximum");

    expect_throw([&] { (void)update_tuning(base, LeagueStats{5, 6}); });
    expect_throw([&] { (void)update_tuning(TuningConfig{1, 15, 1}, LeagueStats{1, 0}); });
    TuningPolicy bad_policy;
    bad_policy.raise_numerator = 1;
    expect_throw([&] { (void)update_tuning(base, LeagueStats{1, 0}, bad_policy); });
    TuningPolicy bad_thresholds;
    bad_thresholds.lower_unknown_rate = 0.5;
    expect_throw([&] { (void)update_tuning(base, LeagueStats{1, 0}, bad_thresholds); });
}

// {
//   責務: [test_prove_mate: Core 局面に対する詰み証明の結論・理由・予算判定を検査する],
//   処理: [
//     1: 1手詰めは先後反転を含めて Proven と手数1を返す,
//     2: 王手が無い局面は NoCandidate の Disproven を返す,
//     3: 深さ上限・ノード予算の超過は Unknown と理由を返す,
//     4: 負の深さ上限は例外にする
//   ],
//   引数: [], 戻り値: []
// }
void test_prove_mate() {
    // 先手が持ち駒の金を2bへ打つと1aの玉が詰む（後手玉1a、先手歩2c、先手玉5i）。
    const auto mate_in_one = kadoka::shogi::Position::from_sfen("8k/9/7P1/9/9/9/9/9/4K4 b G 1");
    const SearchBudget wide{1000, 1};
    const MateProof proven = prove_mate(mate_in_one, wide);
    check(proven.status == ProofStatus::Proven, "mate-in-1 must be proven");
    check(proven.mate_length == 1, "mate-in-1 must have length 1");
    check(proven.stop == StopReason::None, "proven result must not carry a stop reason");

    // 同じ詰みを先後反転（180度回転と色の交換）した局面でも同じ結論になる。
    const auto mirrored = kadoka::shogi::Position::from_sfen("4k4/9/9/9/9/9/1p7/9/K8 w g 1");
    const MateProof mirrored_proof = prove_mate(mirrored, wide);
    check(mirrored_proof.status == ProofStatus::Proven, "mirrored mate-in-1 must be proven");
    check(mirrored_proof.mate_length == 1, "mirrored mate-in-1 must have length 1");

    // 玉だけの局面（後手玉1a、先手玉9i）は王手の候補が無く、不詰として NoCandidate になる（不明とは区別する）。
    // 歩を残すと2bへの成りがと金の王手になるため、王手の無い局面として使わない。
    const auto no_check = kadoka::shogi::Position::from_sfen("8k/9/9/9/9/9/9/9/K8 b - 1");
    const MateProof disproven = prove_mate(no_check, wide);
    check(disproven.status == ProofStatus::Disproven, "no-check position must be disproven");
    check(disproven.stop == StopReason::NoCandidate, "no-check position must report NoCandidate");

    // 深さ上限0では1手詰めの王手まで届かず、Unknown（DepthLimit）になる。
    const MateProof depth_limited = prove_mate(mate_in_one, SearchBudget{1000, 0});
    check(depth_limited.status == ProofStatus::Unknown, "depth limit must give unknown");
    check(depth_limited.stop == StopReason::DepthLimit, "depth limit must report DepthLimit");

    // ノード予算1では、根の次の節点で予算を超えて Unknown（NodeBudget）になる。
    const MateProof budget_limited = prove_mate(mate_in_one, SearchBudget{1, 1});
    check(budget_limited.status == ProofStatus::Unknown, "node budget must give unknown");
    check(budget_limited.stop == StopReason::NodeBudget, "node budget must report NodeBudget");

    bool threw = false;
    try {
        (void)prove_mate(mate_in_one, SearchBudget{1000, -1});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "negative depth limit must be rejected");
}

// {
//   責務: [test_participant_registry: 設定から作る参加者情報を共通 Registry に登録し、予算の変更で別個体になることを検査する],
//   処理: [
//     1: 既定設定の参加者情報を登録し、IDで取り出せることを確かめる,
//     2: 同じ設定の再登録は重複として拒否する,
//     3: 予算を変えた設定は別の ID になり、登録できることを確かめる
//   ],
//   引数: [], 戻り値: []
// }
void test_participant_registry() {
    const TuningConfig defaults;
    const kadoka::best::Participant participant = kadoka::tsumeru::make_tsumeru_participant(defaults);
    kadoka::best::ParticipantRegistry registry;
    registry.register_participant(participant);
    const kadoka::best::Participant* found = registry.find(participant.id);
    check(found != nullptr, "registered tsumeru participant must be found by id");
    check(found->family == "tsumeru_yatsu", "family must be tsumeru_yatsu");

    bool duplicate_rejected = false;
    try {
        registry.register_participant(participant);
    } catch (const std::invalid_argument&) {
        duplicate_rejected = true;
    }
    check(duplicate_rejected, "duplicate tsumeru participant must be rejected");

    TuningConfig changed = defaults;
    changed.node_budget = defaults.node_budget + 1;
    const kadoka::best::Participant other = kadoka::tsumeru::make_tsumeru_participant(changed);
    check(other.id.value != participant.id.value, "budget change must change the participant id");
    registry.register_participant(other);
    check(registry.participants().size() == 2, "registry must hold both participants");
}

// {
//   責務: [test_league_stats: リーグ集計の件数と、集計から作る調整の決定性を検査する],
//   処理: [
//     1: 空の集計が件数0になることを確認する,
//     2: Unknown だけを未確定として数え、Proven と Disproven は数えないことを確認する,
//     3: 試みが0件なら設定が変わらないことを確認する,
//     4: 未確定率が閾値を超える集計で予算が増え、版番号が1増えることを確認する,
//     5: 同じ入力で同じ結果になることを確認する
//   ],
//   引数: [],
//   戻り値: []
// }
void test_league_stats() {
    const LeagueStats empty = collect_league_stats({});
    check(empty.proof_attempts == 0 && empty.unknown_results == 0, "empty league must have no attempts");

    const std::vector<MateProof> attempts = {proven(1, 1), unknown(StopReason::NodeBudget), disproven(),
                                             unknown(StopReason::DepthLimit), proven(3, 2)};
    const LeagueStats stats = collect_league_stats(attempts);
    check(stats.proof_attempts == 5, "attempt count must include every result");
    check(stats.unknown_results == 2, "only Unknown results must count as unknown");

    const TuningConfig base;
    const TuningConfig unchanged = tune_after_league(base, {});
    check(unchanged.node_budget == base.node_budget && unchanged.version == base.version,
          "no attempts must keep the tuning");

    const TuningConfig raised = tune_after_league(base, attempts);
    check(raised.node_budget == base.node_budget * 5 / 4, "high unknown rate must raise the budget");
    check(raised.version == base.version + 1, "changed budget must bump the version");

    const TuningConfig again = tune_after_league(base, attempts);
    check(again.node_budget == raised.node_budget && again.version == raised.version,
          "league tuning must be deterministic");
}

// {
//   責務: [main: 詰み証明の合成・予算判定・予算調整の境界を検査する],
//   処理: [
//     1: 攻め側・受け側・予算判定の合成規則を検査する,
//     2: リーグ調整の決定性と上下限を検査する
//   ],
//   引数: [],
//   戻り値: [0: 成功] [1: 検査失敗]
// }
int main() {
    try {
        test_attacker_node();
        test_defender_node();
        test_budget_stop();
        test_update_tuning();
        test_league_stats();
        test_prove_mate();
        test_participant_registry();
    } catch (const std::exception& error) {
        std::cerr << "tsumeru_yatsu_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "tsumeru_yatsu_test passed\n";
    return 0;
}
