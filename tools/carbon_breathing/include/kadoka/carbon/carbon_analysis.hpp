#pragma once

// {
//   責務: [炭素呼吸の解析（形の変形と発展距離・辺の種類・再結晶化の配置・崩れの走査・完成の時期・反撃への転換・bucket・履歴追跡・GUI向け詳細）を提供する],
//   依存: [kadoka_shogi_carbon_breathing の守備構造モデル]
// }

#include "kadoka/carbon/carbon_model.hpp"

#include <optional>
#include <string>
#include <vector>

namespace kadoka::carbon {

// {
//   責務: [TemplateMatch: 1つの囲いの型に対する一致数と発展距離を保持する],
//   フィールド: [name: 型の名前] [matched: 一致した枚数] [total: 型の枚数] [distance: 完成までの推定手数（駒が足りなければ -1）]
// }
struct TemplateMatch {
    std::string name;
    int matched = 0;
    int total = 0;
    int distance = -1;
};

// {
//   責務: [territory_templates: ダイヤモンド・本美濃・左右反転形のそれぞれの一致数と発展距離を求める（手順違いの合流は駒の割り当てで扱う）],
//   引数: [position: 局面] [side: 評価する側],
//   戻り値: [matches: diamond, hon_mino, mirrored_diamond の順]
// }
[[nodiscard]] std::vector<TemplateMatch> territory_templates(const shogi::Position& position, shogi::Color side);

// {
//   責務: [BondKind: 守備結合の辺の種類],
//   値: [Recapture: 駒を取り返せる支持] [Escape: 玉の退路の確保] [Reinforcement: 持ち駒の金銀を打てる補強点]
// }
enum class BondKind : std::uint8_t { Recapture, Escape, Reinforcement };

// {
//   責務: [TacticalBond: 隣接以外の守備結合の辺1本を保持する],
//   フィールド: [kind: 辺の種類] [square: 対象の升]
// }
struct TacticalBond {
    BondKind kind = BondKind::Recapture;
    shogi::Square square{};
};

// {
//   責務: [tactical_bonds: 取り返し・退路・打ち込み補強の辺を列挙する],
//   引数: [position: 局面] [side: 守る側] [graph: 守備結合グラフ],
//   戻り値: [bonds: 辺の列]
// }
[[nodiscard]] std::vector<TacticalBond> tactical_bonds(const shogi::Position& position, shogi::Color side,
                                                       const BondGraph& graph);

// {
//   責務: [RebuildPlan: 再結晶化の型1件の具体的な配置と費用を保持する],
//   フィールド: [name: 型の名前] [targets: 目標の升] [feasible: 盤内に置けて駒が足りるか] [cost: 推定手数] [survival_value: 目標の升同士と玉の隣接の辺の数]
// }
struct RebuildPlan {
    std::string name;
    std::vector<shogi::Square> targets;
    bool feasible = false;
    int cost = 0;
    int survival_value = 0;
};

// {
//   責務: [plan_recrystallization: 残った金銀（盤上と持ち駒）から4つの型の配置と費用を求める],
//   引数: [position: 局面] [side: 守る側],
//   戻り値: [plans: smaller_cluster, alternate_mino, emergency_shelter, upper_structure の順（玉が無ければ空）]
// }
[[nodiscard]] std::vector<RebuildPlan> plan_recrystallization(const shogi::Position& position, shogi::Color side);

// {
//   責務: [FractureStage: 崩れの進み方の段階（攻撃→最初の弱点→過負荷→結合切断→玉の露出→崩壊）]
// }
enum class FractureStage : std::uint8_t { Intact, FirstDefect, Overload, BondCut, KingExposure, Collapse };

// {
//   責務: [FractureScan: 相手の1手で最も崩れる変化を保持する],
//   フィールド: [stage: 到達する段階] [move: その手（無ければ空）] [bonds_cut: 失う辺の数] [heat: 守備駒の升ごとの危険点]
// }
struct FractureScan {
    FractureStage stage = FractureStage::Intact;
    std::optional<shogi::Move> move{};
    int bonds_cut = 0;
    std::vector<std::pair<shogi::Square, int>> heat{};
};

// {
//   責務: [scan_fracture: 相手の合法手を1手読み、最も崩れる段階と手を求める（玉を取る手は崩壊とする）],
//   引数: [position: 局面] [side: 守る側],
//   戻り値: [scan: 走査の結果]
// }
[[nodiscard]] FractureScan scan_fracture(const shogi::Position& position, shogi::Color side);

// {
//   責務: [TimingDecision: 結合を続ける時期の判断]
// }
enum class TimingDecision : std::uint8_t { Completed, Continue, Pause, Abort };

// {
//   責務: [TimingAdvice: 完成の時期の判断と根拠を保持する],
//   フィールド: [decision: 判断] [completion_distance: 完成までの推定手数] [attack_distance: 相手の攻めが届くまでの推定手数]
// }
struct TimingAdvice {
    TimingDecision decision = TimingDecision::Abort;
    int completion_distance = -1;
    int attack_distance = 0;
};

// {
//   責務: [advise_timing: 発展距離と相手の攻めの距離を比べて、結合の継続・中断・中止を決める（規則による基準。学習は未接続 #339）],
//   引数: [position: 局面] [side: 守る側] [bond_moves_used: 使った結合手数],
//   戻り値: [advice: 判断]
// }
[[nodiscard]] TimingAdvice advise_timing(const shogi::Position& position, shogi::Color side, int bond_moves_used);

// {
//   責務: [attack_resources: 守備に固定していない金銀（盤上と持ち駒）の数を返す],
//   引数: [position: 局面] [side: 評価する側],
//   戻り値: [count: 枚数]
// }
[[nodiscard]] int attack_resources(const shogi::Position& position, shogi::Color side);

// {
//   責務: [is_sublimation_move: 安全な時に、守備駒が相手玉の2升以内へ出る手かを判定する（攻撃への転換）],
//   引数: [position: 着手前の局面] [move: 手番側の手],
//   戻り値: [converted: 転換なら true]
// }
[[nodiscard]] bool is_sublimation_move(const shogi::Position& position, const shogi::Move& move);

// {
//   責務: [classify_buckets: 局面が属するデータセットの bucket 名を列挙する],
//   引数: [position: 局面] [side: 守る側],
//   戻り値: [buckets: 本文13節の名前。該当が無ければ OUTSIDE_CONTROL]
// }
[[nodiscard]] std::vector<std::string> classify_buckets(const shogi::Position& position, shogi::Color side);

// {
//   責務: [CarbonTracker: 局面の列から破壊・再構築・放出・由来のフラグと Carbon State の時系列を作る],
//   フィールド: [side_: 追跡する側] [states_: 状態の時系列] [flags_: 直近のフラグ] [previous_matched_ / previous_defenders_: 直前の値] [bond_moves_: 一致が増えた回数] [ever_complete_ / broken_: 完成・破壊の経験]
// }
class CarbonTracker {
  public:
    // {
    //   責務: [CarbonTracker: 追跡する側を指定して作る],
    //   引数: [side: 追跡する側]
    // }
    explicit CarbonTracker(shogi::Color side) : side_(side) {}

    // {
    //   責務: [observe: 次の局面を取り込み、その時点の Carbon State を返す],
    //   引数: [position: 局面],
    //   戻り値: [state: 状態],
    //   副作用: [時系列と内部状態を更新する]
    // }
    CarbonState observe(const shogi::Position& position);

    // {
    //   責務: [states: 状態の時系列を返す]
    // }
    [[nodiscard]] const std::vector<CarbonState>& states() const {
        return states_;
    }

    // {
    //   責務: [bond_moves: 結合の一致が増えた回数を返す]
    // }
    [[nodiscard]] int bond_moves() const {
        return bond_moves_;
    }

  private:
    shogi::Color side_;
    std::vector<CarbonState> states_{};
    CarbonFlags flags_{};
    int previous_matched_ = -1;
    int previous_defenders_ = 0;
    int bond_moves_ = 0;
    bool ever_complete_ = false;
    bool broken_ = false;
};

// {
//   責務: [carbon_detail_json: #323 の GUI が読む炭素呼吸の詳細（状態・一致度・辺・資源・崩れの危険点・再構築・時期）を JSON にする。GUI 側は未接続 #323],
//   引数: [position: 局面] [side: 守る側] [bond_moves_used: 使った結合手数],
//   戻り値: [json: 1個の JSON オブジェクト]
// }
[[nodiscard]] std::string carbon_detail_json(const shogi::Position& position, shogi::Color side, int bond_moves_used);

} // namespace kadoka::carbon
