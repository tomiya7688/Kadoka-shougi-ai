#pragma once

// {
//   責務: [Anti-Diamond の攻撃方針の集団、Pure/Reference 個体、固定条件の対局ベンチマークを提供する],
//   依存: [kadoka_shogi_carbon_breathing の解析, Core の終局・千日手判定]
// }

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/carbon/carbon_analysis.hpp"
#include "kadoka/engine.hpp"

#include <array>
#include <functional>
#include <string>
#include <vector>

namespace kadoka::carbon {

// {
//   責務: [ExploiterKind: ダイヤモンド美濃を崩す方針の種類]
// }
enum class ExploiterKind : std::uint8_t {
    FastAttack,
    EdgeAttack,
    FrontAttack,
    OppositeSide,
    DefenderOverload,
    SacrificeBondCut,
    FakeAttack,
    LongSqueeze,
    ForcedSimplification,
};

// {
//   責務: [kExploiterKinds: 集団を構成する全方針]
// }
inline constexpr std::array<ExploiterKind, 9> kExploiterKinds{
    ExploiterKind::FastAttack,   ExploiterKind::EdgeAttack,       ExploiterKind::FrontAttack,
    ExploiterKind::OppositeSide, ExploiterKind::DefenderOverload, ExploiterKind::SacrificeBondCut,
    ExploiterKind::FakeAttack,   ExploiterKind::LongSqueeze,      ExploiterKind::ForcedSimplification};

// {
//   責務: [ReferenceKind: 能力を分離した参照個体の種類（形の暗記・連結評価・領域特化・資源配分）]
// }
enum class ReferenceKind : std::uint8_t { Book, BondGraphOnly, Territory, Allocation };

// {
//   責務: [exploiter_name: 攻撃方針の個体名を返す],
//   引数: [kind: 方針]
// }
[[nodiscard]] std::string exploiter_name(ExploiterKind kind);

// {
//   責務: [reference_name: 参照個体の名前（pure_..._v1）を返す],
//   引数: [kind: 種類]
// }
[[nodiscard]] std::string reference_name(ReferenceKind kind);

// {
//   責務: [ExploiterEngine: 1手読みの方針点で相手の囲いを攻める。同点は seed で決定的に選ぶ],
//   フィールド: [kind_: 方針] [seed_: 同点の選択に使う値]
// }
class ExploiterEngine final : public shogi::Engine {
  public:
    using shogi::Engine::search;

    // {
    //   責務: [ExploiterEngine: 方針と seed を指定して作る]
    // }
    explicit ExploiterEngine(ExploiterKind kind, std::uint64_t seed = 0) : kind_(kind), seed_(seed) {}

    // {
    //   責務: [name: 個体名を返す]
    // }
    [[nodiscard]] std::string name() const override {
        return exploiter_name(kind_);
    }

    // {
    //   責務: [search: 詰みを優先し、方針点が最大の合法手を返す],
    //   引数: [position: 局面] [limits: node_limit があれば評価する手の数の上限]
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

  private:
    ExploiterKind kind_;
    std::uint64_t seed_;
};

// {
//   責務: [ReferenceEngine: 1つの能力だけで手を選ぶ参照個体],
//   フィールド: [kind_: 種類]
// }
class ReferenceEngine final : public shogi::Engine {
  public:
    using shogi::Engine::search;

    // {
    //   責務: [ReferenceEngine: 種類を指定して作る]
    // }
    explicit ReferenceEngine(ReferenceKind kind) : kind_(kind) {}

    // {
    //   責務: [name: 個体名を返す]
    // }
    [[nodiscard]] std::string name() const override {
        return reference_name(kind_);
    }

    // {
    //   責務: [search: 詰みを優先し、担当する能力の値が最大の合法手を返す（学習なし）],
    //   引数: [position: 局面] [limits: node_limit があれば評価する手の数の上限]
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

  private:
    ReferenceKind kind_;
};

// {
//   責務: [make_reference_participant: 参照個体の Registry 登録用の情報を作る],
//   引数: [kind: 種類]
// }
[[nodiscard]] kadoka::best::Participant make_reference_participant(ReferenceKind kind);

// {
//   責務: [GameOutcome: 対局を炭素呼吸側から見た結果]
// }
enum class GameOutcome : std::uint8_t { Win, Loss, Draw, Unfinished };

// {
//   責務: [BenchmarkMetrics: 1局の指標（本文19節のうち局面から測れるもの）を保持する],
//   フィールド: [outcome: 結果] [plies: 手数] [adopted: 一致3枚以上に達した] [completion_ply: 完成した手数（無ければ0）]
//   [fracture_count: 破壊の回数] [first_fracture_ply: 最初の破壊（無ければ0）] [min_cut_at_end: 終了時の最小カット] [attack_resources_at_end: 終了時の攻撃資源]
//   [defect_predictions / defect_hits: 崩れ予測の回数と的中] [rebuild_count: 再構築の回数] [sublimation_count: 転換の手数]
//   [unnecessary_fortifications: 完成済みで攻めが無い時の補強] [missed_mates: 1手詰みの見逃し] [hard_positions: 破壊直後の SFEN]
// }
struct BenchmarkMetrics {
    GameOutcome outcome = GameOutcome::Unfinished;
    int plies = 0;
    bool adopted = false;
    int completion_ply = 0;
    int fracture_count = 0;
    int first_fracture_ply = 0;
    int min_cut_at_end = 0;
    int attack_resources_at_end = 0;
    int defect_predictions = 0;
    int defect_hits = 0;
    int rebuild_count = 0;
    int sublimation_count = 0;
    int unnecessary_fortifications = 0;
    int missed_mates = 0;
    std::vector<std::string> hard_positions{};
};

// {
//   責務: [BenchmarkConfig: 固定条件を保持する],
//   フィールド: [start_sfen: 開始局面（空なら平手）] [max_plies: 打ち切り手数（初期値 #339）] [limits: 両者の探索制限] [cancelled: 中断の判定（空なら中断しない）]
// }
struct BenchmarkConfig {
    std::string start_sfen{};
    int max_plies = 256; // 初期値 #339
    shogi::SearchLimits limits{};
    std::function<bool()> cancelled{};
};

// {
//   責務: [run_benchmark_game: 対象と相手を1局対局させて指標を測る。#337・#338・かたいやつは相手の Engine を渡して接続する],
//   引数: [subject: 対象] [opponent: 相手] [subject_side: 対象の手番] [config: 固定条件],
//   戻り値: [metrics: 指標],
//   エラー: [開始局面が不正なら例外。非合法手を指した側は負け]
// }
[[nodiscard]] BenchmarkMetrics run_benchmark_game(shogi::Engine& subject, shogi::Engine& opponent,
                                                  shogi::Color subject_side, const BenchmarkConfig& config);

// {
//   責務: [run_anti_diamond_population: 全攻撃方針と先後を入れ替えて対局させる],
//   引数: [subject: 対象] [config: 固定条件] [seed: 相手の seed],
//   戻り値: [results: 方針の順に先手・後手の2局ずつ]
// }
[[nodiscard]] std::vector<BenchmarkMetrics>
run_anti_diamond_population(shogi::Engine& subject, const BenchmarkConfig& config, std::uint64_t seed);

} // namespace kadoka::carbon
