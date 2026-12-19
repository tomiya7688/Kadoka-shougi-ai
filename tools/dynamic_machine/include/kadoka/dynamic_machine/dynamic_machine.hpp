#pragma once

/*
{
  "責務": { "dynamic_machine": "合法手の中から着手前後の盤面変化量（BoardDelta）が最大の手を1手先読みで選ぶ公式AIと、その強さガード変種を提供する" },
  "補足": ["依存: kadoka_shogi_core（Engine・合法手）、kadoka_shogi_dynamic_machine（BoardDelta）"]
}
*/

#include "kadoka/dynamic_machine/board_delta.hpp"
#include "kadoka/engine.hpp"

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::dynamic_machine {

// 公式Pure（強さガードなし）の識別名。
inline constexpr std::string_view kPureName = "pure_dynamic_position_v1";

// 強さガード変種の識別名。公式Pureと別の識別子として扱う。
inline constexpr std::string_view kStrengthGuardName = "pure_dynamic_position_guard_v1";

// Pure/Reference の識別名（設計書 doc/ai/tree/DYNAMIC_MACHINE_V1.md の対応表と一致させる）。
// 公式Pure以外は識別名のみを予約し、対応する Engine は後続単位（#359）。
inline constexpr std::string_view kPureBoardStateDeltaName = "pure_board_state_delta_v1";
inline constexpr std::string_view kPureControlMapDeltaName = "pure_control_map_delta_v1";
inline constexpr std::string_view kPureContactGraphDeltaName = "pure_contact_graph_delta_v1";
inline constexpr std::string_view kPureLatentStateDeltaName = "pure_latent_state_delta_v1";
inline constexpr std::string_view kPureDynamicCascadeName = "pure_dynamic_cascade_v1";

// Issue #359 の Pure/Reference の6識別名。順序は Issue の列挙順。
inline constexpr std::array<std::string_view, 6> kReferenceNames{
    kPureBoardStateDeltaName,  kPureControlMapDeltaName, kPureContactGraphDeltaName, kPureName,
    kPureLatentStateDeltaName, kPureDynamicCascadeName,
};

/*
{
  "責務": { "DynamicMachineOptions": "公式AIの設定（強さガードの有無と評価器）をまとめる" },
  "フィールド": {
    "strength_guard_epsilon": "空なら Pure。値があれば最良材料差から epsilon 以内の手だけを候補にする（0以上の有限値）",
    "evaluator": "BoardDelta の評価器（既定は全成分の重み1.0）"
  }
}
*/
struct DynamicMachineOptions {
    std::optional<double> strength_guard_epsilon{};
    BoardDeltaEvaluator evaluator{};
};

/*
{
  "責務": { "DynamicChoice": "1手の選択結果と、その根拠（内訳と候補数）を保存する（トレース用）" },
  "フィールド": {
    "move": "選んだ手",
    "signature": "選んだ手の BoardDelta 内訳",
    "material_after": "着手した側（mover）から見た着手後の材料差（駒価値）",
    "candidates": "合法手の数",
    "guarded": "強さガードを通過した候補数（Pure では候補数と同じ）"
  }
}
*/
struct DynamicChoice {
    shogi::Move move{};
    DynamicSignature signature{};
    int material_after{0};
    std::size_t candidates{0};
    std::size_t guarded{0};
};

/*
{
  "責務": { "DynamicMachine": "合法手ごとに BoardDelta を計算し、最大の手を選ぶ Engine の実装" },
  "処理": [
    "合法手を生成する",
    "各手の着手後局面の BoardDelta を計算する",
    "強さガードがあれば最良材料差から epsilon 以内の手に絞る",
    "BoardDelta 最大の手を選ぶ（同点は手の鍵（移動元の有無・筋・段・行先・打つ駒・成り）が小さい方）"
  ],
  "フィールド": { "options_": "設定" },
  "補足": ["1手先読みのみで、探索時間・ノード数の制限は参照しない（探索木を作らないため取消点は無い）"]
}
*/
class DynamicMachine final : public shogi::Engine {
  public:
    /*
    {
      "責務": { "DynamicMachine": "設定を検証して公式AIを作る" },
      "処理": ["強さガードの epsilon が有限で0以上かを確かめる", "設定を保存する"],
      "引数": { "options": "設定（既定は公式Pure）" },
      "エラー": { "std::invalid_argument": "epsilon が負または非有限のとき" }
    }
    */
    explicit DynamicMachine(DynamicMachineOptions options = {});

    /*
    {
      "責務": { "name": "公式Pureまたは強さガード変種の識別名を返す" },
      "引数": {},
      "戻り値": { "name": "設定に応じた識別名" }
    }
    */
    [[nodiscard]] std::string name() const override;

    using shogi::Engine::search;

    /*
    {
      "責務": { "search": "局面から1手を選び、Engine の結果として返す" },
      "処理": [
        "合法手が無ければ最善手を空にし、投了（EngineAction::Resign）として返す",
        "合法手は1回だけ生成し、choose_among で手を選ぶ",
        "手・材料差のcp換算（探索の評価値ではない）・評価した局面数を結果に詰める"
      ],
      "引数": {
        "position": "探索する局面",
        "limits": "探索制限（1手先読みでは参照しない）"
      },
      "戻り値": { "result": "選んだ手と内訳の要約（合法手が無いときは空の手と投了）" },
      "エラー": { "std::invalid_argument": "送出しない（合法手が無い局面も例外にしない）" }
    }
    */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    /*
    {
      "責務": { "choose": "局面から1手を選び、その根拠（内訳・候補数・ガード通過数）を返す" },
      "処理": [
        "合法手を生成する",
        "各手の BoardDelta と材料差を求める",
        "強さガードで候補を絞る",
        "BoardDelta 最大の手を選ぶ（同点は手の鍵（移動元の有無・筋・段・行先・打つ駒・成り）が小さい方）"
      ],
      "引数": { "position": "手を選ぶ局面" },
      "戻り値": { "choice": "選んだ手と根拠" },
      "エラー": { "std::invalid_argument": "合法手が無いとき" }
    }
    */
    [[nodiscard]] DynamicChoice choose(const shogi::Position& position) const;

  private:
    /*
    {
      "責務": { "choose_among": "渡された合法手の一覧から1手を選び、その根拠を返す（合法手の生成を呼び出し側が1回だけ行えるようにする）" },
      "処理": [
        "各手の BoardDelta と材料差を求める",
        "強さガードで候補を絞る",
        "BoardDelta 最大の手を選ぶ（同点は手の鍵が小さい方）"
      ],
      "引数": {
        "position": "手を選ぶ局面",
        "moves": "position の合法手の一覧（空でないこと）"
      },
      "戻り値": { "choice": "選んだ手と根拠" },
      "エラー": { "std::invalid_argument": "moves が空のとき" }
    }
    */
    [[nodiscard]] DynamicChoice choose_among(const shogi::Position& position,
                                             const std::vector<shogi::Move>& moves) const;

    DynamicMachineOptions options_;
};

} // namespace kadoka::dynamic_machine
