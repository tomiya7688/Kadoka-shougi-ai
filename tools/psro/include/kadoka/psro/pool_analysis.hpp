#pragma once

/* {
  "責務": "PSRO / Population exploitability（#220）の解析層を提供する。共通 AI Pool の総当たり勝率行列から、メタ戦略（混合戦略）、混合戦略の搾取されやすさ、苦手な相手、重複する AI、Hall of Fame 候補、特化候補を計算する。対局の実行と新しい応手の学習は含まない",
  "依存": [
    "標準ライブラリのみ"
  ]
} */

#include <cstddef>
#include <vector>

namespace kadoka::psro {

/* {
  "責務": {
    "WinRateMatrix": "Pool の総当たり勝率行列を保持する。rate(i, j) は i が j に勝つ割合（引き分けは0.5）。ゼロ和として扱うため、対角は0.5、rate(i, j) + rate(j, i) = 1 を満たす必要がある"
  },
  "処理": [
    "正方・非空・有限・0以上1以下を検証する",
    "対角が0.5、相補関係が成り立つかを検証する",
    "行列を行優先の1次元配列で保持する"
  ],
  "フィールド": {
    "size_": "Pool の AI の数",
    "values_": "勝率の行優先配列"
  },
  "エラー": [
    "条件を満たさない行列は std::invalid_argument"
  ]
} */
class WinRateMatrix {
  public:
    /* {
      "責務": {
        "WinRateMatrix": "勝率の二重配列から検証済みの行列を作る"
      },
      "処理": [
        "行数と各行の列数が一致するかを検証する",
        "各セルの有限性・範囲・対角・相補関係を検証する"
      ],
      "引数": {
        "rates": "勝率の二重配列（rates[i][j] は i が j に勝つ割合）"
      },
      "戻り値": [],
      "副作用": [],
      "エラー": [
        "非正方、空、範囲外、非有限、対角不正、相補不成立の場合は std::invalid_argument"
      ],
      "補足": "相補関係の許容誤差は 1e-9"
    } */
    explicit WinRateMatrix(const std::vector<std::vector<double>>& rates);

    /* {
      "責務": {
        "size": "Pool の AI の数を返す"
      },
      "処理": [
        "保持している行数を返す"
      ],
      "引数": [],
      "戻り値": {
        "count": "AI の数"
      },
      "副作用": [],
      "エラー": []
    } */
    std::size_t size() const;

    /* {
      "責務": {
        "at": "i が j に勝つ割合を返す"
      },
      "処理": [
        "行優先配列から該当セルを読む"
      ],
      "引数": {
        "row": "勝者側の AI の番号",
        "column": "相手側の AI の番号"
      },
      "戻り値": {
        "rate": "勝つ割合（0以上1以下）"
      },
      "副作用": [],
      "エラー": [
        "番号が範囲外なら std::out_of_range"
      ]
    } */
    double at(std::size_t row, std::size_t column) const;

  private:
    std::size_t size_;
    std::vector<double> values_;
};

/* {
  "責務": {
    "MetaSolution": "Pool 上のメタ戦略（ゼロ和ゲームの近似解）を保持する"
  },
  "処理": [
    "混合戦略の重みと、ゲーム値の下界・上界を保持する"
  ],
  "フィールド": {
    "weights": "Pool の AI ごとの混合比率（合計1）",
    "value_lower": "混合戦略が保証する値（勝率から0.5を引いた値）の下界",
    "value_upper": "相手側が保証できる値の上界（勝率から0.5を引いた値）",
    "gap": "上界と下界の差。小さいほど近似が良い"
  },
  "副作用": [],
  "エラー": []
} */
struct MetaSolution {
    std::vector<double> weights;
    double value_lower = 0.0;
    double value_upper = 0.0;
    double gap = 0.0;
};

/* {
  "責務": {
    "ResponseTarget": "メタ戦略が苦手とする相手と、その勝率を保持する"
  },
  "処理": [
    "相手の番号と、混合戦略がその相手に勝つ割合を保持する"
  ],
  "フィールド": {
    "opponent": "相手の AI の番号",
    "mixture_win_rate": "混合戦略がその相手に勝つ割合"
  },
  "副作用": [],
  "エラー": []
} */
struct ResponseTarget {
    std::size_t opponent = 0;
    double mixture_win_rate = 0.0;
};

/* {
  "責務": {
    "SpecialistCandidate": "苦手な相手の一部に強く、全体では弱い特化候補を保持する"
  },
  "処理": [
    "AI の番号、苦手な相手のうち強く勝てる数、全体の勝率を保持する"
  ],
  "フィールド": {
    "member": "候補 AI の番号",
    "niche_size": "苦手な相手のうち margin 以上の差で勝てる数",
    "hard_count": "混合戦略が勝ち越せない相手の総数",
    "overall_win_rate": "全相手に対する平均勝率"
  },
  "副作用": [],
  "エラー": []
} */
struct SpecialistCandidate {
    std::size_t member = 0;
    std::size_t niche_size = 0;
    std::size_t hard_count = 0;
    double overall_win_rate = 0.0;
};

/* {
  "責務": {
    "PairTally": "2つの AI の間の対局結果の集計（勝敗と引き分けの回数）を保持する"
  },
  "処理": [
    "first と second の対局の結果を、first 側の勝ち・引き分け・second 側の勝ちとして保持する"
  ],
  "フィールド": {
    "first": "1つ目の AI の番号",
    "second": "2つ目の AI の番号",
    "first_wins": "first が勝った回数",
    "draws": "引き分けの回数（0.5勝として数える）",
    "second_wins": "second が勝った回数"
  },
  "副作用": [],
  "エラー": [],
  "補足": "リーグの Rating Store からの取り出しは未接続（#220 の依存）。本構造体は対局結果の純粋な入力形式"
} */
struct PairTally {
    std::size_t first = 0;
    std::size_t second = 0;
    std::size_t first_wins = 0;
    std::size_t draws = 0;
    std::size_t second_wins = 0;
};

/* {
  "責務": {
    "build_win_rate_matrix": "AI 同士の対局集計から総当たり勝率行列を作る"
  },
  "処理": [
    "各組（無順序）がちょうど1回だけ集計されているかを検証する",
    "各組の対局数（勝ち・引き分け・負け の合計）が1以上かを検証する",
    "first が second に勝つ割合を (first_wins + 0.5 * draws) / 合計 とし、逆側は (second_wins + 0.5 * draws) / 合計 とする",
    "対角は0.5とし、WinRateMatrix の検証を通して行列を作る"
  ],
  "引数": {
    "size": "Pool の AI の数（1以上）",
    "tallies": "組ごとの対局集計"
  },
  "戻り値": {
    "matrix": "作成した総当たり勝率行列"
  },
  "副作用": [],
  "エラー": [
    "size が0、組の番号が範囲外または同一AI同士、同じ組の重複、組の欠落、対局数0の組がある場合は std::invalid_argument"
  ],
  "補足": "対局数0の組（未対局）の扱いは仕様未定のため拒否する（仕様不足）。最小対局数の閾値は持たない（仕様不足）"
} */
WinRateMatrix build_win_rate_matrix(std::size_t size, const std::vector<PairTally>& tallies);

/* {
  "責務": {
    "solve_meta_strategy": "Pool のゼロ和ゲームを反復（fictitious play）で解き、メタ戦略と近似の幅を返す"
  },
  "処理": [
    "両者の初期手を0番とする",
    "各反復で、相手の経験分布に対する最善応手をそれぞれ選び、回数を増やす",
    "経験分布を正規化して混合戦略とし、下界と上界から幅を計算する"
  ],
  "引数": {
    "matrix": "総当たり勝率行列",
    "iterations": "反復回数（1以上）"
  },
  "戻り値": {
    "solution": "メタ戦略と近似の幅"
  },
  "副作用": [],
  "エラー": [
    "反復回数が0なら std::invalid_argument"
  ],
  "補足": "同点は番号が小さい方を選ぶ。結果は決定的"
} */
MetaSolution solve_meta_strategy(const WinRateMatrix& matrix, std::size_t iterations);

/* {
  "責務": {
    "normalize_weights": "AI ごとの重みを検証し、合計1に正規化する"
  },
  "処理": [
    "要素数が Pool の数と一致するかを検証する",
    "各重みが0以上の有限値かを検証する",
    "合計で割って正規化する"
  ],
  "引数": {
    "matrix": "総当たり勝率行列",
    "weights": "AI ごとの重み"
  },
  "戻り値": {
    "normalized": "合計1の重み"
  },
  "副作用": [],
  "エラー": [
    "要素数不一致、負・非有限、合計0の場合は std::invalid_argument"
  ]
} */
std::vector<double> normalize_weights(const WinRateMatrix& matrix, const std::vector<double>& weights);

/* {
  "責務": {
    "exploitability": "混合戦略が最も搾取される相手に、どれだけ負け越すかを返す（exploitability）"
  },
  "処理": [
    "重みを正規化する",
    "各相手に対する混合戦略の勝率を求め、0.5からの不足分の最大を取る"
  ],
  "引数": {
    "matrix": "総当たり勝率行列",
    "weights": "混合戦略の重み"
  },
  "戻り値": {
    "value": "0.5からの不足分の最大。0以下なら搾取されない（0.5を下回る相手がいない）"
  },
  "副作用": [],
  "エラー": [
    "normalize_weights と同じ"
  ]
} */
double exploitability(const WinRateMatrix& matrix, const std::vector<double>& weights);

/* {
  "責務": {
    "response_targets": "混合戦略が苦手な相手を、勝率の低い順に並べて上位を返す。次の応手を学習する対象の候補になる"
  },
  "処理": [
    "各相手に対する混合戦略の勝率を求める",
    "勝率の昇順、同点は番号の昇順で並べる",
    "上位 count 件を返す"
  ],
  "引数": {
    "matrix": "総当たり勝率行列",
    "weights": "混合戦略の重み",
    "count": "返す件数（1以上、Pool の数を超える分は切り詰める）"
  },
  "戻り値": {
    "targets": "苦手な相手の一覧"
  },
  "副作用": [],
  "エラー": [
    "count が0なら std::invalid_argument、重みの検証は normalize_weights と同じ"
  ]
} */
std::vector<ResponseTarget> response_targets(const WinRateMatrix& matrix, const std::vector<double>& weights,
                                             std::size_t count);

/* {
  "責務": {
    "redundancy_representatives": "勝率のプロファイルが近い AI をまとめ、各 AI の代表番号を返す（重複の整理）"
  },
  "処理": [
    "番号の小さい順に各 AI を見る",
    "既に代表である AI のうち、他の相手に対する勝率の最大差が threshold 以下のものがあれば、その代表の下に入れる",
    "どれにも入らなければ自分が代表になる"
  ],
  "引数": {
    "matrix": "総当たり勝率行列",
    "threshold": "同一とみなす勝率差の上限（0以上1以下）"
  },
  "戻り値": {
    "representatives": "AI ごとの代表の番号（自分が代表なら自分の番号）"
  },
  "副作用": [],
  "エラー": [
    "threshold が範囲外なら std::invalid_argument"
  ],
  "補足": "比較する相手は2者を除いた全 AI。比較する相手が無い場合は重複と見なさない"
} */
std::vector<std::size_t> redundancy_representatives(const WinRateMatrix& matrix, double threshold);

/* {
  "責務": {
    "hall_of_fame": "まだ負かせていない相手を最も多く負かせる AI を順に選び、Hall of Fame の候補を返す（greedy 被覆）"
  },
  "処理": [
    "負かした相手の集合を空にする",
    "未被覆の相手のうち、勝ち越している相手が最も多い AI を選ぶ（同点は番号の小さい方）",
    "選んだ AI が勝ち越す相手を被覆済みにし、size 件に達するか新たに被覆できなくなるまで繰り返す"
  ],
  "引数": {
    "matrix": "総当たり勝率行列",
    "size": "選ぶ件数（1以上、Pool の数を超える分は切り詰める）"
  },
  "戻り値": {
    "members": "選んだ AI の番号（選ばれた順）"
  },
  "副作用": [],
  "エラー": [
    "size が0なら std::invalid_argument"
  ]
} */
std::vector<std::size_t> hall_of_fame(const WinRateMatrix& matrix, std::size_t size);

/* {
  "責務": {
    "specialist_candidates": "混合戦略が勝ち越せない相手のうち、margin 以上の差で勝てる AI を、全体では勝ち越せない特化候補として返す"
  },
  "処理": [
    "混合戦略の勝率が0.5未満の相手を苦手な相手とする",
    "各 AI について、苦手な相手のうち勝率が 0.5 + margin 以上の数を数える",
    "全体の平均勝率が0.5未満で、苦手な相手に1件以上勝てる AI を選ぶ",
    "特化数の多い順、同点は全体勝率の低い順、番号の小さい順に並べる"
  ],
  "引数": {
    "matrix": "総当たり勝率行列",
    "weights": "混合戦略の重み",
    "margin": "強く勝つとみなす勝率の上乗せ（0以上0.5以下）"
  },
  "戻り値": {
    "candidates": "特化候補の一覧"
  },
  "副作用": [],
  "エラー": [
    "margin が範囲外なら std::invalid_argument、重みの検証は normalize_weights と同じ"
  ]
} */
std::vector<SpecialistCandidate> specialist_candidates(const WinRateMatrix& matrix, const std::vector<double>& weights,
                                                       double margin);

/* {
  "責務": {
    "MatchAssignment": "次に対局させる組と、その優先度を保持する"
  },
  "処理": [
    "first と second は first < second の無順序の組を表す",
    "priority は組の優先度（大きいほど先に対局させる）"
  ],
  "フィールド": {
    "first": "1つ目の AI の番号（second より小さい）",
    "second": "2つ目の AI の番号",
    "priority": "優先度（0以上の有限値）"
  },
  "副作用": [],
  "エラー": [],
  "補足": "リーグの対局スケジューラへの接続は未実装（#220 の依存）。本構造体は割当の純粋な出力形式"
} */
struct MatchAssignment {
    std::size_t first = 0;
    std::size_t second = 0;
    double priority = 0.0;
};

/* {
  "責務": {
    "assign_match_pairs": "混合戦略の重みと対局数から、次に対局させる組の優先順位を決める（exploitability と diversity の割当の純粋計算）"
  },
  "処理": [
    "重みを normalize_weights で検証し、合計1に正規化する",
    "tallies を組（無順序）ごとの対局数に写す。載っていない組は対局数0とする",
    "全ての組 (i, j)（i < j）について 優先度 = w_i × w_j ÷ (対局数 + 1) を計算する",
    "優先度の大きい順、同点は first の小さい順、second の小さい順に並べ、先頭 count 件を返す"
  ],
  "引数": {
    "matrix": "総当たり勝率行列（AI の数を決める）",
    "weights": "混合戦略の重み（AI ごと、Pool の数と同じ長さ）",
    "tallies": "対局済みの組の集計（組ごとに最大1件。未対局の組は省略してよい）",
    "count": "返す件数（1以上。組の総数を超える分は切り詰める）"
  },
  "戻り値": {
    "assignments": "優先順位の高い順に並んだ組の一覧"
  },
  "副作用": [],
  "エラー": [
    "count が0なら std::invalid_argument",
    "tallies の番号が範囲外、同一AI同士、同じ組の重複があれば std::invalid_argument",
    "重みの検証は normalize_weights と同じ"
  ],
  "補足": "重みの積は、搾取されやすさへの寄与が大きい組を優先する近似。対局数の逆数は、データの少ない組（多様性の不足）を優先する。勝率そのものは使わない（未対局の組は勝率を持たないため）。対局数の +1 は未対局の組（0件）でも優先度を有限に保つための値。比較対象の代案は本文書の設計に記す"
} */
std::vector<MatchAssignment> assign_match_pairs(const WinRateMatrix& matrix, const std::vector<double>& weights,
                                                const std::vector<PairTally>& tallies, std::size_t count);

} /* namespace kadoka::psro */
