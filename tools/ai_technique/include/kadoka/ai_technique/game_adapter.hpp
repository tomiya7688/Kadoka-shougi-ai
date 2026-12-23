#pragma once

// {
//   責務: [ゲーム固有部分（Game Adapter）が満たす必要条件を concept で表す。Strategy と Trainer は Adapter の外のゲームを知らない],
//   依存: [標準ライブラリ]
// }

#include <concepts>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::ai_technique {

/*
{
  "責務": { "FeatureSet": "学習用の固定長の特徴量と、その版（schema）を組にして渡す" },
  "フィールド": {
    "schema_version": "特徴量の版。学習データと checkpoint に記録し、版が違う checkpoint は読み込みを拒否する（#208 仮: 整数。確定は #211）",
    "values": "特徴量の値の列。長さは版ごとに固定する"
  },
  "補足": ["版の検査は Trainer::load_checkpoint 側で行う"]
}
*/
struct FeatureSet {
    std::uint32_t schema_version{0};
    std::vector<double> values{};
};

/*
{
  "責務": { "GameAdapter": "1つのゲームの合法手・手の適用・終局・手番・局面キー・特徴量を提供する Adapter が満たす必要条件を表す" },
  "処理": [
    "Adapter は型 State、Move、Side、Outcome を公開する",
    "legal_moves は局面から合法手の列を返す。合法性と終局判定は Adapter の責務",
    "apply は引数の局面を変えずに後継局面を返す",
    "outcome は終局なら結果を返し、未終局なら empty を返す",
    "side_to_move は手番（複数人のゲームでは席）を返す",
    "state_key は局面の同一性を表す文字列を返す（Transposition Table と経路履歴で使う）",
    "features は学習用の FeatureSet を返す"
  ],
  "補足": [
    "State、Move、Side、Outcome の具体型は各ゲームの Adapter に閉じ込める。共通層に将棋の型を置かない",
    "Outcome の具体形（勝敗、期待値、席ごとの値）は #208 仮。確定は各ゲームの Adapter 実装時に行う"
  ]
}
*/
template <typename Adapter>
concept GameAdapter =
    requires(const Adapter& adapter, const typename Adapter::State& state, const typename Adapter::Move& move) {
        typename Adapter::State;
        typename Adapter::Move;
        typename Adapter::Side;
        typename Adapter::Outcome;
        { adapter.legal_moves(state) } -> std::convertible_to<std::vector<typename Adapter::Move>>;
        { adapter.apply(state, move) } -> std::convertible_to<typename Adapter::State>;
        { adapter.outcome(state) } -> std::convertible_to<std::optional<typename Adapter::Outcome>>;
        { adapter.side_to_move(state) } -> std::convertible_to<typename Adapter::Side>;
        { adapter.state_key(state) } -> std::convertible_to<std::string>;
        { adapter.features(state) } -> std::convertible_to<FeatureSet>;
    };

} // namespace kadoka::ai_technique
