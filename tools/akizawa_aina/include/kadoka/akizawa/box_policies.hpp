#pragma once

// {
//   責務: [同じ1手読みの予算で比べる Pure/Reference 4種と、箱を狙う Anti-Box 対抗個体群を Engine として提供する],
//   依存: [kadoka_shogi_core] [box_analysis] [kadoka_shogi_best_manifest],
//   補足: [学習を使わない決定的な方策。重みは仮の値 #340]
// }

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"

#include <array>
#include <string>

namespace kadoka::akizawa {

// {
//   責務: [BoxPolicy: 方策の種類を表す],
//   フィールド: [PureBook: 箱入り娘の手順だけ] [PureEscapeGraph: 逃走graphだけ] [PureTerritory: 箱の位置と守備駒だけ] [PureSafetyFreedom: BoxUtilityだけ]
//   [EscapeSealing: 逃げ道封鎖] [MateNet: 詰み網] [SacrificeOpen: 駒を捨てて箱を開ける] [SideAttack: 横攻め] [HeadAttack: 玉頭・斜め]
//   [DefenderFix: 守備銀の固定を利用] [FakeAttack: 箱と反対側を攻める] [PreCompletionRush: 完成前の急襲] [Congestion: 箱の渋滞を利用]
// }
enum class BoxPolicy : std::uint8_t {
    PureBook,
    PureEscapeGraph,
    PureTerritory,
    PureSafetyFreedom,
    EscapeSealing,
    MateNet,
    SacrificeOpen,
    SideAttack,
    HeadAttack,
    DefenderFix,
    FakeAttack,
    PreCompletionRush,
    Congestion,
};

// Pure/Reference の4方策
inline constexpr std::array<BoxPolicy, 4> kPurePolicies{BoxPolicy::PureBook, BoxPolicy::PureEscapeGraph,
                                                        BoxPolicy::PureTerritory, BoxPolicy::PureSafetyFreedom};

// Anti-Box 対抗個体群の9方策
inline constexpr std::array<BoxPolicy, 9> kAntiBoxPolicies{
    BoxPolicy::EscapeSealing, BoxPolicy::MateNet,           BoxPolicy::SacrificeOpen,
    BoxPolicy::SideAttack,    BoxPolicy::HeadAttack,        BoxPolicy::DefenderFix,
    BoxPolicy::FakeAttack,    BoxPolicy::PreCompletionRush, BoxPolicy::Congestion};

// {
//   責務: [box_policy_id: 方策の Registry ID を返す],
//   引数: [policy: 方策],
//   戻り値: [pure_..._v1 または anti_box_..._v1]
// }
[[nodiscard]] const char* box_policy_id(BoxPolicy policy) noexcept;

// {
//   責務: [BoxPolicyEngine: 1手読みで方策の点が最大の合法手を返す Engine],
//   処理: [1: 詰ます手があれば選ぶ] [2: 方策の点を各合法手に付ける] [3: 同点は生成順の先を採る],
//   フィールド: [policy_: 方策],
//   補足: [node_limit があれば、その数の手だけを評価する（最低1手）]
// }
class BoxPolicyEngine final : public shogi::Engine {
  public:
    using shogi::Engine::search;

    // { 責務: [BoxPolicyEngine: 方策を固定して作る], 引数: [policy: 方策] }
    explicit BoxPolicyEngine(BoxPolicy policy) : policy_(policy) {}

    // { 責務: [name: Registry ID を返す], 戻り値: [ID] }
    [[nodiscard]] std::string name() const override {
        return box_policy_id(policy_);
    }

    // {
    //   責務: [search: 方策の点が最大の手を返す],
    //   引数: [position: 局面] [limits: 制限（node_limit のみ使う）],
    //   戻り値: [合法手。合法手が無ければ詰み点だけ]
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

  private:
    BoxPolicy policy_;
};

// {
//   責務: [make_box_policy_participant: 方策の競技個体を作る],
//   引数: [policy: 方策],
//   戻り値: [ID を設定した個体]
// }
[[nodiscard]] kadoka::best::Participant make_box_policy_participant(BoxPolicy policy);

} // namespace kadoka::akizawa
