#pragma once

#include "kadoka/reevaluation/reevaluation.hpp"

#include <cstddef>
#include <optional>
#include <vector>

namespace kadoka::reevaluation {

/* {
  "責務": "探索深さの根拠を保持する",
  "フィールド": {
    "depth": "到達した探索深さ",
    "reference_depth": "十分とみなす深さ（1以上）。ゲームと評価器ごとに呼び出し側が指定する"
  }
} */
struct DepthEvidence {
    std::size_t depth = 0;
    std::size_t reference_depth = 0;
};

/* {
  "責務": "完全情報ゲーム（chess・othello）の信頼度入力を保持する",
  "フィールド": {
    "proven": "結果が証明済みか（chessは詰み・終盤表、othelloは終盤完全読み）",
    "top_move_margin": "最善手と次善手の勝率差（0から1）。合法手が1つなら1",
    "search": "探索深さの根拠",
    "engine_disagreement": "評価器間の不一致（0から1）"
  },
  "補足": "未提供の根拠はnulloptとし、平均に含めない"
} */
struct PerfectInformationInputs {
    bool proven = false;
    std::optional<double> top_move_margin;
    std::optional<DepthEvidence> search;
    std::optional<double> engine_disagreement;
};

/* {
  "責務": "勝敗でなく得点を持つTetrisの信頼度入力を保持する",
  "フィールド": {
    "rollout_scores": "選んだ配置の得点見積り（rollout・seedごと）。空か2件以上",
    "placement_margin": "最善配置と次善配置の得点差（0以上）",
    "score_scale": "得点差を無次元にする尺度（正）。得点の単位に合わせて呼び出し側が指定する",
    "engine_disagreement": "評価器間の不一致（0から1）"
  }
} */
struct TetrisConfidenceInputs {
    std::vector<double> rollout_scores;
    std::optional<double> placement_margin;
    double score_scale = 0.0;
    std::optional<double> engine_disagreement;
};

/* {
  "責務": "隠れ情報の推定サンプルで、選んだ行動が最善のままだった件数を保持する",
  "フィールド": {
    "agreeing": "選んだ行動が最善だったサンプル数",
    "total": "評価した隠れ情報のサンプル数（1以上）"
  }
} */
struct BeliefStability {
    std::size_t agreeing = 0;
    std::size_t total = 0;
};

/* {
  "責務": "確率と隠れ情報を持つMahjongの信頼度入力を保持する",
  "フィールド": {
    "action_probabilities": "合法行動の確率分布（和は1に対して1e-6以内）。空は未提供",
    "belief_stability": "隠れ情報のサンプルに対する行動の安定性",
    "engine_disagreement": "評価器間の不一致（0から1）"
  },
  "補足": "和了率などの結果の確率は信頼度に含めない"
} */
struct MahjongConfidenceInputs {
    std::vector<double> action_probabilities;
    std::optional<BeliefStability> belief_stability;
    std::optional<double> engine_disagreement;
};

/* {
  "責務": "完全情報ゲームの入力を共通の信頼度根拠へ変換する",
  "処理": ["1: 提供された根拠を0から1へ正規化する", "2: 等重みで平均する。証明済みなら信頼度1とする"],
  "フィールド": {}
} */
class PerfectInformationConfidenceAdapter final : public ConfidenceAdapter<PerfectInformationInputs> {
  public:
    /* {
      "責務": "完全情報ゲームの入力を共通の信頼度根拠へ変換する",
      "処理": ["1: 入力を検証する", "2: 根拠を平均する", "3: 証明済みなら信頼度1・根拠数1にする"],
      "引数": {"inputs": "chessまたはothelloの信頼度入力"},
      "戻り値": "共通の信頼度根拠",
      "副作用": "なし",
      "エラー": "範囲外の値、または根拠がない場合はstd::invalid_argument"
    } */
    [[nodiscard]] ReevaluationEvidence adapt(const PerfectInformationInputs& inputs) const override;
};

/* {
  "責務": "chessの信頼度adapterの名前を提供する",
  "補足": "計算はPerfectInformationConfidenceAdapterと同じ"
} */
using ChessConfidenceAdapter = PerfectInformationConfidenceAdapter;

/* {
  "責務": "othelloの信頼度adapterの名前を提供する",
  "補足": "計算はPerfectInformationConfidenceAdapterと同じ"
} */
using OthelloConfidenceAdapter = PerfectInformationConfidenceAdapter;

/* {
  "責務": "Tetrisの得点の入力を共通の信頼度根拠へ変換する",
  "処理": ["1: 得点のばらつきと配置の得点差をscore_scaleで正規化する", "2: 等重みで平均する"],
  "フィールド": {}
} */
class TetrisConfidenceAdapter final : public ConfidenceAdapter<TetrisConfidenceInputs> {
  public:
    /* {
      "責務": "Tetrisの入力を共通の信頼度根拠へ変換する",
      "処理": [
        "1: 入力を検証する",
        "2: 1-min(1, 母標準偏差/score_scale)、min(1, 得点差/score_scale)、1-不一致を平均する"
      ],
      "引数": {"inputs": "Tetrisの信頼度入力"},
      "戻り値": "共通の信頼度根拠",
      "副作用": "なし",
      "エラー": "無効な値、または根拠がない場合はstd::invalid_argument"
    } */
    [[nodiscard]] ReevaluationEvidence adapt(const TetrisConfidenceInputs& inputs) const override;
};

/* {
  "責務": "Mahjongの確率と隠れ情報の入力を共通の信頼度根拠へ変換する",
  "処理": ["1: 行動分布の集中度と隠れ情報への安定性を求める", "2: 等重みで平均する"],
  "フィールド": {}
} */
class MahjongConfidenceAdapter final : public ConfidenceAdapter<MahjongConfidenceInputs> {
  public:
    /* {
      "責務": "Mahjongの入力を共通の信頼度根拠へ変換する",
      "処理": [
        "1: 入力を検証する",
        "2: 1-正規化エントロピー、agreeing/total、1-不一致を平均する"
      ],
      "引数": {"inputs": "Mahjongの信頼度入力"},
      "戻り値": "共通の信頼度根拠",
      "副作用": "なし",
      "エラー": "無効な値、または根拠がない場合はstd::invalid_argument"
    } */
    [[nodiscard]] ReevaluationEvidence adapt(const MahjongConfidenceInputs& inputs) const override;
};

} /* namespace kadoka::reevaluation */
