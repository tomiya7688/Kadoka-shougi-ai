#pragma once

/*
{
  "責務": { "full_engine": "合法手生成・悪手評価・Score Fusion・安全集合・least-bad選択を1つの着手決定パイプラインへ接続する（Full Engine v1）" },
  "依存": ["kadoka_shogi_core（合法手生成・Position）", "kadoka_shogi_bad_move_evaluator", "kadoka_shogi_score_fusion"]
}
*/

#include "kadoka/bad_move/bad_move_evaluator.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace kadoka::full_engine {

using shogi::Move;

/*
{
  "責務": { "FullEngineConfig": "安全判定と Score Fusion の重み・閾値を保持する" },
  "処理": ["各重みは0以上の有限値で、badness_weight は正の値でなければならない", "閾値と信頼度の下限は [0, 1] の有限値でなければならない"],
  "フィールド": {
    "unsafe_threshold": "統合危険度がこれ未満の手を安全とする。既定 0.5 は bad_move の既定を流用した値。実測未了のため #200 で測定して決める",
    "min_confidence": "これ以上の confidence の評価だけを有効とする。既定 0.0 は bad_move の既定を流用した値。実測未了のため #200 で測定して決める",
    "badness_weight": "badness の重み。既定 1.0 は等重みの仮置きで、実測未了のため #200 で測定して決める",
    "risk_weight": "risk の重み（未計算の手では使われない）。既定 1.0 は仮置きで、実測未了のため #200 で測定して決める",
    "collapse_weight": "collapse の重み（未計算の手では使われない）。既定 1.0 は仮置きで、実測未了のため #200 で測定して決める"
  }
}
*/
struct FullEngineConfig {
    double unsafe_threshold = 0.5;
    double min_confidence = 0.0;
    double badness_weight = 1.0;
    double risk_weight = 1.0;
    double collapse_weight = 1.0;
};

/*
{
  "責務": { "SearchBudget": "1手の決定にかける評価数の上限と、中断の判定を保持する" },
  "処理": ["合法手を生成順に1手ずつ評価し、上限に達するか中断判定が真になったら以後の評価を打ち切る", "上限は呼び出し側が指定し、既定値は持たない"],
  "フィールド": {
    "max_evaluations": "評価する合法手の上限（0なら評価せず入力順の先頭手を返す）",
    "should_stop": "評価の前に毎回呼ぶ時間切れ・キャンセルの判定（空なら中断しない）"
  }
}
*/
class SearchBudget final {
  public:
    /*
    {
      "責務": { "SearchBudget": "評価数の上限と中断判定を指定して作る" },
      "引数": { "max_evaluations": "評価する合法手の上限", "should_stop": "中断判定（空なら中断しない）" },
      "戻り値": { "budget": "作った予算" },
      "副作用": ["なし"],
      "エラー": { "なし": "値の範囲は呼び出し時に検査しない" }
    }
    */
    explicit SearchBudget(std::size_t max_evaluations, std::function<bool()> should_stop = {});

    /*
    {
      "責務": { "max_evaluations": "評価する合法手の上限を返す" },
      "戻り値": { "max_evaluations": "評価数の上限" },
      "副作用": ["なし"],
      "エラー": { "なし": "例外を送出しない" }
    }
    */
    [[nodiscard]] std::size_t max_evaluations() const noexcept;

    /*
    {
      "責務": { "should_stop_requested": "中断判定を呼び、中断すべきかを返す" },
      "処理": ["中断判定が空なら偽を返す", "中断判定があれば結果をそのまま返す"],
      "戻り値": { "stop": "中断すべきならtrue" },
      "副作用": ["中断判定の関数を1回呼ぶ"],
      "エラー": { "なし": "中断判定が送出する例外はそのまま伝える" }
    }
    */
    [[nodiscard]] bool should_stop_requested() const;

  private:
    std::size_t max_evaluations_;
    std::function<bool()> should_stop_;
};

/*
{
  "責務": { "DecisionStatus": "着手決定の結果の種類を表す" },
  "処理": ["kOnlyMove: 合法手が1つだけで、評価せずに返す", "kSafe: 統合危険度が閾値未満の手を返す", "kLeastBad: 全ての有効手が危険で、最も危険度の低い手を返す", "kFallbackFirstLegal: 評価できた有効手が無く、入力順の先頭の合法手を返す", "kNoLegalMove: 合法手が無く、手を返せない"]
}
*/
enum class DecisionStatus {
    kOnlyMove,
    kSafe,
    kLeastBad,
    kFallbackFirstLegal,
    kNoLegalMove,
};

/*
{
  "責務": { "FullEngineDecision": "1手の決定結果と、その根拠になる件数を保持する" },
  "フィールド": {
    "move": "選んだ手（合法手が無ければ空）",
    "status": "決定の種類",
    "legal_count": "生成した合法手の件数",
    "evaluated_count": "評価した合法手の件数（予算で打ち切られた場合は legal_count より少ない）",
    "danger": "選んだ手の統合危険度（評価していない場合は空）",
    "budget_exhausted": "評価数の上限または中断判定で評価を打ち切ったか"
  }
}
*/
struct FullEngineDecision {
    std::optional<Move> move{};
    DecisionStatus status = DecisionStatus::kNoLegalMove;
    std::size_t legal_count = 0;
    std::size_t evaluated_count = 0;
    std::optional<double> danger{};
    bool budget_exhausted = false;
};

/*
{
  "責務": { "FullEngine": "合法手を生成し、悪手評価を統合して、安全な手か least-bad の手を1手返す" },
  "処理": [
    "合法手を生成し、0件なら手を返さない",
    "1件だけなら評価せずに返す（唯一応手）",
    "予算の範囲で各合法手を1手ずつ評価し、評価を検証する",
    "badness・risk・collapse を Score Fusion で1つの統合危険度にする（confidence は選択時の閾値に使い、融合の重みには掛けない）",
    "confidence が下限以上の評価だけで安全手を選ぶ（閾値未満の手の中で最小、無ければ最小の least-bad）",
    "有効な評価が無ければ入力順の先頭の合法手を返す"
  ],
  "フィールド": {
    "evaluator_": "悪手評価器（所有する）",
    "config_": "安全判定と統合の設定"
  },
  "補足": "手の決定は決定的で、乱数を使わない。同点は合法手の生成順で先の手を選ぶ。投了は行わない。詰みの判定は呼び出し側の責務"
}
*/
class FullEngine final {
  public:
    /*
    {
      "責務": { "FullEngine": "悪手評価器と設定を受け取り、エンジンを作る" },
      "処理": ["評価器が空でないことを確かめる", "設定の値の範囲を検査する"],
      "引数": { "evaluator": "悪手評価器（所有権を受け取る）", "config": "安全判定と統合の設定" },
      "戻り値": { "engine": "作ったエンジン" },
      "副作用": ["なし"],
      "エラー": { "std::invalid_argument": "評価器が空、または設定の値が範囲外・非有限の場合" }
    }
    */
    FullEngine(std::unique_ptr<bad_move::BadMoveEvaluator> evaluator, FullEngineConfig config);

    /*
    {
      "責務": { "name": "エンジンの表示名を返す（設定の記録に使う）" },
      "処理": ["full_engine_v1 と評価器の名前を組にして返す"],
      "戻り値": { "name": "表示名" },
      "副作用": ["なし"],
      "エラー": { "なし": "例外を送出しない" }
    }
    */
    [[nodiscard]] std::string name() const;

    /*
    {
      "責務": { "decide": "局面から予算の範囲で1手を決める" },
      "処理": [
        "合法手を生成する",
        "件数に応じて唯一応手・評価・安全手選択・先頭手の fallback に分ける",
        "評価の結果から選んだ手と状態を組にして返す"
      ],
      "引数": { "position": "手番側の局面（変更しない）", "budget": "評価数の上限と中断判定" },
      "戻り値": { "decision": "選んだ手と根拠の件数" },
      "副作用": ["悪手評価器を1手ずつ呼ぶ（評価器の副作用はその仕様に従う）"],
      "エラー": { "std::invalid_argument": "評価器が評価の契約に違反した場合（検証の失敗をそのまま伝える）" }
    }
    */
    [[nodiscard]] FullEngineDecision decide(const shogi::Position& position, const SearchBudget& budget) const;

  private:
    std::unique_ptr<bad_move::BadMoveEvaluator> evaluator_;
    FullEngineConfig config_;
};

} // namespace kadoka::full_engine
