#pragma once

/* {
  "責務": "DeepNash / Regularized Nash Dynamics型の純粋部分（Issue #225）を提供する。探索を使わず、2人零和行列ゲームに対して正則化された更新を反復し、平均方策と搾取可能性で収束を確認する",
  "依存": [
    "標準ライブラリのみ"
  ]
} */

#include <cstddef>
#include <span>
#include <vector>

namespace kadoka::regularized_nash {

/* {
  "責務": {
    "MatrixGame": "2人零和の行列ゲームを表す。行が最大化側（row）、列が最小化側（col）で、利得は row の手番から見た値"
  },
  "処理": [
    "行列の大きさと利得の有限性を検証して保持する",
    "利得を行優先で保持する"
  ],
  "フィールド": {
    "rows_": "row 側の手の数",
    "cols_": "col 側の手の数",
    "payoff_": "行優先の利得行列（payoff_[r * cols_ + c]）"
  },
  "補足": "利得は row が最大化し col が最小化する。Core（将棋）との接続は未実装（依存: Core 接続）"
} */
class MatrixGame {
  public:
    /* {
      "責務": {
        "MatrixGame": "利得行列から行列ゲームを作る"
      },
      "処理": [
        "行数と列数が正であることを検証する",
        "利得の要素数が行数と列数の積に一致することを検証する",
        "全ての利得が有限であることを検証する"
      ],
      "引数": {
        "rows": "row 側の手の数",
        "cols": "col 側の手の数",
        "payoff": "行優先の利得行列"
      },
      "戻り値": {
        "game": "作った行列ゲーム"
      },
      "副作用": [],
      "エラー": [
        "行数・列数が0、要素数不一致、または非有限な利得なら std::invalid_argument"
      ]
    } */
    MatrixGame(std::size_t rows, std::size_t cols, std::vector<double> payoff);

    /* {
      "責務": {
        "rows": "row 側の手の数を返す"
      },
      "処理": [
        "保持している行数を返す"
      ],
      "引数": {},
      "戻り値": {
        "rows": "row 側の手の数"
      },
      "副作用": [],
      "エラー": []
    } */
    std::size_t rows() const;

    /* {
      "責務": {
        "cols": "col 側の手の数を返す"
      },
      "処理": [
        "保持している列数を返す"
      ],
      "引数": {},
      "戻り値": {
        "cols": "col 側の手の数"
      },
      "副作用": [],
      "エラー": []
    } */
    std::size_t cols() const;

    /* {
      "責務": {
        "at": "row の手 r と col の手 c の組の利得を返す"
      },
      "処理": [
        "添字が範囲内かを検証する",
        "行優先の位置から利得を取り出す"
      ],
      "引数": {
        "row": "row 側の手の添字",
        "col": "col 側の手の添字"
      },
      "戻り値": {
        "payoff": "その組の利得"
      },
      "副作用": [],
      "エラー": [
        "添字が範囲外なら std::out_of_range"
      ]
    } */
    double at(std::size_t row, std::size_t col) const;

    /* {
      "責務": {
        "row_action_values": "col 方策 y に対する row 側の各手の期待利得（A y）を返す"
      },
      "処理": [
        "方策の長さと非負性を検証する",
        "各 row の手について col 方策との内積を計算する"
      ],
      "引数": {
        "col_policy": "col 側の混合方策"
      },
      "戻り値": {
        "values": "row 側の各手の期待利得"
      },
      "副作用": [],
      "エラー": [
        "長さ不一致、または負・非有限の要素があれば std::invalid_argument"
      ]
    } */
    std::vector<double> row_action_values(std::span<const double> col_policy) const;

    /* {
      "責務": {
        "col_action_values": "row 方策 x に対する col 側の各手の期待利得（x^T A）を返す。col はこの値を小さくしたい"
      },
      "処理": [
        "方策の長さと非負性を検証する",
        "各 col の手について row 方策との内積を計算する"
      ],
      "引数": {
        "row_policy": "row 側の混合方策"
      },
      "戻り値": {
        "values": "col 側の各手に対する row の期待利得"
      },
      "副作用": [],
      "エラー": [
        "長さ不一致、または負・非有限の要素があれば std::invalid_argument"
      ]
    } */
    std::vector<double> col_action_values(std::span<const double> row_policy) const;

  private:
    /* {
      "フィールド": {
        "rows_": "row 側の手の数",
        "cols_": "col 側の手の数",
        "payoff_": "行優先の利得行列"
      }
    } */
    std::size_t rows_;
    std::size_t cols_;
    std::vector<double> payoff_;
};

/* {
  "責務": {
    "RegularizedNashConfig": "正則化ナッシュ動力学の反復パラメータを保持する。値の根拠は設計書 REGULARIZED_NASH_V1.md の既定値の節に示す"
  },
  "処理": [
    "step_size（α）と regularization（η）は正で、α・η の積は1未満であることを検証する",
    "参照方策の更新間隔と反復上限は1以上であることを検証する"
  ],
  "フィールド": {
    "step_size": "更新の刻み α（正）",
    "regularization": "正則化の強さ η（正）。α・η < 1 が必要",
    "reference_reset_interval": "参照方策を現在の方策へ置き換える反復間隔",
    "max_iterations": "反復の上限",
    "tolerance": "搾取可能性がこの値以下なら収束とみなす（0以上）"
  },
  "補足": "既定値は α=0.1、η=0.1、参照更新間隔500、反復上限20000、許容1e-4。非自明な3x3の一般ゲームで収束を確認して決めた（Issue #225 の値は未確定のため、変更時は本ファイルと設計書を同時に更新する）"
} */
struct RegularizedNashConfig {
    double step_size = 0.1;
    double regularization = 0.1;
    std::size_t reference_reset_interval = 500;
    std::size_t max_iterations = 20000;
    double tolerance = 1e-4;
};

/* {
  "責務": {
    "RegularizedNashResult": "反復の結果（最終方策、平均方策、搾取可能性、収束の有無）を保持する"
  },
  "処理": [
    "最終方策と平均方策の両方を持つ",
    "搾取可能性を両方式について保持する"
  ],
  "フィールド": {
    "row_policy": "最終反復の row 方策",
    "col_policy": "最終反復の col 方策",
    "row_average": "訪れた方策の時間平均（row 側）",
    "col_average": "訪れた方策の時間平均（col 側）",
    "exploitability": "最終方策の搾取可能性",
    "average_exploitability": "平均方策の搾取可能性",
    "iterations": "実行した更新の回数",
    "converged": "最終方策の搾取可能性が tolerance 以下なら true"
  }
} */
struct RegularizedNashResult {
    std::vector<double> row_policy;
    std::vector<double> col_policy;
    std::vector<double> row_average;
    std::vector<double> col_average;
    double exploitability = 0.0;
    double average_exploitability = 0.0;
    std::size_t iterations = 0;
    bool converged = false;
};

/* {
  "責務": {
    "exploitability": "row 方策と col 方策の組の搾取可能性（最善応手との差の和）を返す。0に近いほど両側とも搾取されにくい（ナッシュに近い）"
  },
  "処理": [
    "row 側の最善応手の利得 max_a (A y)_a と col 側の最善応手の損失 min_b (x^T A)_b の差を計算する",
    "その差は両側の搾取量の和で、非負になる"
  ],
  "引数": {
    "game": "行列ゲーム",
    "row_policy": "row 側の混合方策",
    "col_policy": "col 側の混合方策"
  },
  "戻り値": {
    "exploitability": "搾取可能性（0以上）"
  },
  "副作用": [],
  "エラー": [
    "方策の長さ・非負性の違反は MatrixGame の検証に従い std::invalid_argument"
  ]
} */
double exploitability(const MatrixGame& game, std::span<const double> row_policy, std::span<const double> col_policy);

/* {
  "責務": {
    "softmax": "ロジット（対数の不定定数を含む値）から混合方策を作る"
  },
  "処理": [
    "最大値を引いてから指数を取る（オーバーフロー防止）",
    "総和で正規化する"
  ],
  "引数": {
    "logits": "ロジットの列"
  },
  "戻り値": {
    "policy": "総和1の方策"
  },
  "副作用": [],
  "エラー": [
    "空、または非有限のロジットなら std::invalid_argument"
  ]
} */
std::vector<double> softmax(std::span<const double> logits);

/* {
  "責務": {
    "regularized_logit_update": "正則化された1回の更新をロジットに対して行う。方策は softmax(next) で得る。更新式は π' ∝ π^(1-αη) ρ^(αη) exp(α q) の対数形"
  },
  "処理": [
    "next = (1-αη)·logits + αη·reference_logits + α·action_values を計算する",
    "ロジット空間で計算するため、方策が0になっても対数が発散しない"
  ],
  "引数": {
    "logits": "現在の方策のロジット",
    "reference_logits": "参照方策のロジット（正則化の中心）",
    "action_values": "各手の価値（その側から見て大きいほど良い）",
    "step_size": "刻み α（正）",
    "regularization": "正則化 η（正）。α・η < 1"
  },
  "戻り値": {
    "next": "更新後のロジット"
  },
  "副作用": [],
  "エラー": [
    "長さ不一致、非有限値、α・η が不正なら std::invalid_argument"
  ]
} */
std::vector<double> regularized_logit_update(std::span<const double> logits, std::span<const double> reference_logits,
                                             std::span<const double> action_values, double step_size,
                                             double regularization);

/* {
  "責務": {
    "solve_regularized_nash": "2人零和行列ゲームに対して正則化ナッシュ動力学を反復し、最終方策と平均方策、搾取可能性を返す。探索は使わない"
  },
  "処理": [
    "両側を一様方策で初期化する",
    "参照方策を一定間隔で現在の方策へ置き換える（外側の反復）",
    "各反復で方策から搾取可能性を求め、tolerance 以下なら収束として止める",
    "訪れた方策の時間平均を平均方策として保持する",
    "両側を同時に正則化更新する（row は A y を最大化、col は x^T A を最小化）"
  ],
  "引数": {
    "game": "行列ゲーム",
    "config": "反復パラメータ"
  },
  "戻り値": {
    "result": "最終方策、平均方策、搾取可能性、反復回数、収束の有無"
  },
  "副作用": [],
  "エラー": [
    "設定が不正（α・η の範囲外、反復上限0など）なら std::invalid_argument"
  ],
  "補足": "収束判定は最終方策の搾取可能性で行う。平均方策は収束保証の対象として別に報告する"
} */
RegularizedNashResult solve_regularized_nash(const MatrixGame& game, const RegularizedNashConfig& config);

} // namespace kadoka::regularized_nash
