#pragma once

// {
//   "責務": "公式AIが共有する候補選択の境界（候補の供給・遅延評価・乱数・上限を受ける）を提供する",
//   "補足": ["依存: kadoka_shogi_core、kadoka_shogi_move_selector", "Issue #382"]
// }

#include "kadoka/move_selector/move_selector.hpp"
#include "kadoka/position.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace kadoka::ai_contracts {

// {
//   "責務": "CandidateProvider: 局面の候補手を供給する境界",
//   "補足": ["供給する手は合法手であること"]
// }
class CandidateProvider {
  public:
    // {"責務": "~CandidateProvider: 基底ポインタ経由で安全に破棄する"}
    virtual ~CandidateProvider() = default;

    // {
    //   "責務": "candidates: 局面の候補手を返す",
    //   "引数": {"position": "局面"},
    //   "戻り値": "候補手の列（順序は決定的であること）"
    // }
    [[nodiscard]] virtual std::vector<shogi::Move> candidates(const shogi::Position& position) const = 0;
};

// {"責務": "LegalMoveProvider: Core の合法手生成をそのまま候補にする"}
class LegalMoveProvider final : public CandidateProvider {
  public:
    // {
    //   "責務": "candidates: 全合法手を返す",
    //   "引数": {"position": "局面"},
    //   "戻り値": "Core の生成順の合法手"
    // }
    [[nodiscard]] std::vector<shogi::Move> candidates(const shogi::Position& position) const override;
};

// {
//   "責務": "EvaluationProvider: 候補1手を必要になった時だけ評価する境界",
//   "補足": ["全候補の事前評価を強制しないため、手単位で呼ぶ"]
// }
class EvaluationProvider {
  public:
    // {"責務": "~EvaluationProvider: 基底ポインタ経由で安全に破棄する"}
    virtual ~EvaluationProvider() = default;

    // {
    //   "責務": "evaluate: 候補1手を手番側の視点で評価する",
    //   "引数": {"position": "指す前の局面", "move": "候補手"},
    //   "戻り値": "スコア（大きいほど良い。非有限は候補から外れる）"
    // }
    [[nodiscard]] virtual double evaluate(const shogi::Position& position, const shogi::Move& move) = 0;
};

// {
//   "責務": "SelectionLimits: 選択の上限を持つ",
//   "フィールド": {"max_evaluations": "評価する候補数の上限（空なら無制限、指定は1以上）"}
// }
struct SelectionLimits {
    std::optional<std::size_t> max_evaluations{};
};

// {
//   "責務": "Selection: 選択の結果を持つ",
//   "フィールド": {"move": "選んだ手（無ければ空）", "evaluations": "評価した候補の数"}
// }
struct Selection {
    std::optional<shogi::Move> move{};
    std::size_t evaluations{0};
};

// {
//   "責務": "CandidateSelector: 選択規則そのものが identity の AI が実装する共通 I/F",
//   "補足": ["どの候補をいつ評価するかは実装が決める"]
// }
class CandidateSelector {
  public:
    // {"責務": "~CandidateSelector: 基底ポインタ経由で安全に破棄する"}
    virtual ~CandidateSelector() = default;

    // {"責務": "name: 方式名を返す", "戻り値": "方式名"}
    [[nodiscard]] virtual std::string name() const = 0;

    // {
    //   "責務": "select: 候補から1手を選ぶ",
    //   "引数": {"position": "局面", "candidates": "候補の供給", "evaluation": "評価の供給", "rng": "呼び出し側が seed を持つ乱数", "limits": "上限"},
    //   "戻り値": "選んだ手と評価回数"
    // }
    [[nodiscard]] virtual Selection select(const shogi::Position& position, const CandidateProvider& candidates,
                                           EvaluationProvider& evaluation, std::mt19937_64& rng,
                                           const SelectionLimits& limits) = 0;
};

// {
//   "責務": "ScoredSelectorAdapter: 既存の MoveSelector（全候補採点型）を CandidateSelector として使う",
//   "フィールド": {"selector_": "所有する MoveSelector（乱数は自身の seed を使う）"}
// }
class ScoredSelectorAdapter final : public CandidateSelector {
  public:
    // {
    //   "責務": "ScoredSelectorAdapter: MoveSelector を受け取る",
    //   "引数": {"selector": "空でない MoveSelector"},
    //   "エラー": {"std::invalid_argument": "selector が空"}
    // }
    explicit ScoredSelectorAdapter(std::unique_ptr<move_selector::MoveSelector> selector);

    // {"責務": "name: 内側の方式名を返す", "戻り値": "方式名"}
    [[nodiscard]] std::string name() const override;

    // {
    //   "責務": "select: 上限までの候補を順に評価して MoveSelector に渡す",
    //   "引数": {"position": "局面", "candidates": "候補の供給", "evaluation": "評価の供給", "rng": "使わない", "limits": "上限"},
    //   "戻り値": "選んだ手と評価回数",
    //   "エラー": {"std::invalid_argument": "max_evaluations が0"}
    // }
    [[nodiscard]] Selection select(const shogi::Position& position, const CandidateProvider& candidates,
                                   EvaluationProvider& evaluation, std::mt19937_64& rng,
                                   const SelectionLimits& limits) override;

  private:
    std::unique_ptr<move_selector::MoveSelector> selector_;
};

} // namespace kadoka::ai_contracts
