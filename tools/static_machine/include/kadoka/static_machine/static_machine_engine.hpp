#pragma once

/*
{
  "責務": { "static_machine_engine": "合法手の中から着手前後の盤面変化量（#359 の BoardDelta）が最小の手を1手先読みで選ぶ公式AI（スタティックマシン）と、その強さガード変種を提供する" },
  "補足": ["依存: kadoka_shogi_core（Engine・合法手）、kadoka_shogi_dynamic_machine（BoardDeltaEvaluator と extract_features。#359 の契約を共有する）", "選択だけを argmax から argmin に反転させ、変化量の定義は #359 と同じものを使う"]
}
*/

#include "kadoka/dynamic_machine/board_delta.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/static_machine/static_machine.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::static_machine {

// 強さガード変種の識別名。公式Pure（kPureName）と別の識別子として扱う。
inline constexpr std::string_view kStrengthGuardName = "pure_static_position_guard_v1";

/*
{
  "責務": { "StaticMachineOptions": "スタティックマシンの設定（強さガードの有無と BoardDelta の評価器）をまとめる" },
  "フィールド": {
    "strength_guard_epsilon": "空なら公式Pure。値があれば最良の材料差から epsilon 以内の手だけを候補にする（0以上の有限値）。値は持たず、既定は空とする",
    "evaluator": "BoardDelta の評価器（#359 と同じ型。既定は全成分の重み1.0）"
  },
  "補足": ["強さガードの既定は空（公式Pure）。epsilon の値は実測後に定義する（実測の Issue: #360）"]
}
*/
struct StaticMachineOptions {
    std::optional<double> strength_guard_epsilon{};
    dynamic_machine::BoardDeltaEvaluator evaluator{};
};

/*
{
  "責務": { "StaticChoice": "1手の選択結果と、その根拠（変化量の内訳と候補数）を保存する（トレース用）" },
  "フィールド": {
    "move": "選んだ手",
    "signature": "選んだ手の BoardDelta 内訳（StaticFootprint は signature.total）",
    "material_after": "着手した側から見た着手後の材料差（駒価値）",
    "candidates": "合法手の数",
    "guarded": "強さガードを通過した候補数（公式Pure では候補数と同じ）",
    "footprints": "全合法手の StaticFootprint（合法手の生成順。強さガードで絞る前）"
  },
  "副作用": "なし"
}
*/
struct StaticChoice {
    shogi::Move move{};
    dynamic_machine::DynamicSignature signature{};
    int material_after{0};
    std::size_t candidates{0};
    std::size_t guarded{0};
    std::vector<double> footprints{};
};

/*
{
  "責務": { "OpponentReplySummary": "ある手を指した後の、相手の全合法応手が起こす盤面変化量の集計を保持する（opponent-induced delta）" },
  "フィールド": {
    "replies": "相手の合法応手の数",
    "mean": "応手の BoardDelta の平均（OpponentInducedDelta の opponent_reply_delta に使う値）",
    "minimum": "応手の BoardDelta の最小",
    "maximum": "応手の BoardDelta の最大"
  },
  "補足": ["応手が無い場合はすべて0"],
  "副作用": "なし"
}
*/
struct OpponentReplySummary {
    std::size_t replies{0};
    double mean{0.0};
    double minimum{0.0};
    double maximum{0.0};
};

/*
{
  "責務": { "is_preferred_static_move": "公式の選択順で、左の手が右の手より先に選ばれるかを判定する" },
  "処理": ["BoardDelta の総量が小さい方を優先する", "同じなら駒配置の生の変化量が小さい方を優先する", "それも同じなら手の鍵（移動元の有無・筋・段・行先・打つ駒・成り）が小さい方を優先する"],
  "引数": {
    "left_signature": "左の手の変化量の内訳",
    "left": "左の手",
    "right_signature": "右の手の変化量の内訳",
    "right": "右の手"
  },
  "戻り値": { "preferred": "左の手が先なら true（同じ手同士は false）" },
  "副作用": "なし"
}
*/
[[nodiscard]] bool is_preferred_static_move(const dynamic_machine::DynamicSignature& left_signature,
                                            const shogi::Move& left,
                                            const dynamic_machine::DynamicSignature& right_signature,
                                            const shogi::Move& right);

/*
{
  "責務": { "count_low_delta_candidates": "選択結果の全合法手のうち、StaticFootprint が閾値以下の手を数える（StillnessBasin の特徴量の1つ）" },
  "処理": ["閾値が0以上の有限値かを確かめる", "footprints のうち閾値以下の件数を数える"],
  "引数": {
    "choice": "StaticMachine::choose の結果",
    "threshold": "低遷移とみなす上限（0以上。既定値は持たない。実測の Issue: #360）"
  },
  "戻り値": { "count": "閾値以下の合法手の数" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "閾値が負または非有限のとき" }
}
*/
[[nodiscard]] std::size_t count_low_delta_candidates(const StaticChoice& choice, double threshold);

/*
{
  "責務": { "is_reversible_move": "相手が何もしないと仮定して、次の1手で着手前の盤面と持駒へ戻せるかを判定する（reversibility telemetry）" },
  "処理": [
    "打つ手・成る手・駒を取る手は戻せないとする",
    "着手前に手番側が王手を受けていた場合は、戻すと王手放置になるため戻せないとする",
    "着手後の盤面で手番を戻し、逆向きの移動が擬似合法手にあるかを調べる"
  ],
  "引数": {
    "position": "着手前の局面",
    "move": "position の合法手"
  },
  "戻り値": { "reversible": "1手で戻せるなら true" },
  "副作用": "なし",
  "補足": ["選択規則には使わない（公式の目的は BoardDelta の最小化だけ）"]
}
*/
[[nodiscard]] bool is_reversible_move(const shogi::Position& position, const shogi::Move& move);

/*
{
  "責務": { "opponent_reply_delta": "手を指した後の相手の全合法応手について BoardDelta を計算し、平均・最小・最大を集計する" },
  "処理": ["手を適用する", "相手の合法手を生成する", "各応手の BoardDelta の総量を同じ評価器で求めて集計する"],
  "引数": {
    "position": "着手前の局面",
    "move": "position の合法手",
    "evaluator": "BoardDelta の評価器（選択に使うものと同じ）"
  },
  "戻り値": { "summary": "応手の変化量の集計" },
  "副作用": "なし"
}
*/
[[nodiscard]] OpponentReplySummary
opponent_reply_delta(const shogi::Position& position, const shogi::Move& move,
                     const dynamic_machine::BoardDeltaEvaluator& evaluator = dynamic_machine::BoardDeltaEvaluator{});

/*
{
  "責務": { "StaticMachine": "合法手ごとに BoardDelta（StaticFootprint）を計算し、最小の手を選ぶ Engine の実装" },
  "処理": [
    "合法手を生成する",
    "各手の着手後局面の BoardDelta を計算する",
    "強さガードがあれば最良材料差から epsilon 以内の手に絞る",
    "BoardDelta 最小の手を選ぶ（同点は is_preferred_static_move の順）"
  ],
  "フィールド": { "options_": "設定" },
  "補足": ["1手先読みのみで、探索時間・ノード数の制限は参照しない（探索木を作らないため取消点は無い）", "ForcedChange（候補の最小 StaticFootprint）は選ばれた手の signature.total と一致する"]
}
*/
class StaticMachine final : public shogi::Engine {
  public:
    /*
    {
      "責務": { "StaticMachine": "設定を検証してスタティックマシンを作る" },
      "処理": ["強さガードの epsilon が有限で0以上かを確かめる", "設定を保存する"],
      "引数": { "options": "設定（既定は公式Pure）" },
      "戻り値": [],
      "エラー": { "std::invalid_argument": "epsilon が負または非有限のとき" }
    }
    */
    explicit StaticMachine(StaticMachineOptions options = {});

    /*
    {
      "責務": { "name": "公式Pureまたは強さガード変種の識別名を返す" },
      "処理": ["強さガードの有無で識別名を選ぶ"],
      "引数": {},
      "戻り値": { "name": "設定に応じた識別名" },
      "副作用": "なし"
    }
    */
    [[nodiscard]] std::string name() const override;

    using shogi::Engine::search;

    /*
    {
      "責務": { "search": "局面から1手を選び、Engine の結果として返す（合法手が無い局面も例外にしない）" },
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
      "副作用": "なし",
      "エラー": { "std::invalid_argument": "送出しない" }
    }
    */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    /*
    {
      "責務": { "choose": "局面から1手を選び、その根拠（内訳・候補数・ガード通過数）を返す" },
      "処理": ["合法手を生成する", "合法手が無ければ例外にする", "choose_among で手を選ぶ"],
      "引数": { "position": "手を選ぶ局面" },
      "戻り値": { "choice": "選んだ手と根拠" },
      "副作用": "なし",
      "エラー": { "std::invalid_argument": "合法手が無いとき" }
    }
    */
    [[nodiscard]] StaticChoice choose(const shogi::Position& position) const;

  private:
    /*
    {
      "責務": { "choose_among": "渡された合法手の一覧から BoardDelta が最小の手を選び、その根拠を返す" },
      "処理": [
        "前局面の特徴量を1回だけ作る",
        "各手の着手後の特徴量・BoardDelta・材料差を求める",
        "強さガードがあれば最良材料差から epsilon 以内の手に絞る",
        "BoardDelta 最小の手を選ぶ（同点は is_preferred_static_move の順）"
      ],
      "引数": {
        "position": "手を選ぶ局面",
        "moves": "position の合法手の一覧（空でないこと）"
      },
      "戻り値": { "choice": "選んだ手と根拠" },
      "副作用": "なし",
      "エラー": { "std::invalid_argument": "moves が空のとき" }
    }
    */
    [[nodiscard]] StaticChoice choose_among(const shogi::Position& position,
                                            const std::vector<shogi::Move>& moves) const;

    StaticMachineOptions options_;
};

} // namespace kadoka::static_machine
