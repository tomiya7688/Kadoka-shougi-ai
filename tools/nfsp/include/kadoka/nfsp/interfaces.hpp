#pragma once

/* {
  "責務": "NFSP の学習系を接続するための口（抽象インターフェース）だけを定める。ゲーム環境・強化学習器・教師あり学習器の実体は持たない。実体は後続の実装で与える。#231",
  "依存": [
    "標準ライブラリのみ"
  ],
  "状態": "口のみ。実装は未了（将棋 Core への環境接続、学習バックエンドは後続）"
} */

#include <cstddef>
#include <string>
#include <vector>

namespace kadoka::nfsp {

/* {
  "責務": {
    "GameEnvironment": "NFSP が対局を進めるための環境の口（手番、合法手、情報集合、遷移、終局の報酬）を定める"
  },
  "処理": [
    "実装側が局面を保持し、合法手の番号で行動を受け取って遷移させる"
  ],
  "フィールド": [],
  "副作用": "apply_action は環境の内部状態を変える",
  "エラー": [
    "実装は範囲外の行動に対して std::invalid_argument を送出する（未実装。#231 の後続）"
  ]
} */
class GameEnvironment {
  public:
    virtual ~GameEnvironment() = default;

    /* {
      "責務": {
        "reset": "対局を初期局面へ戻す"
      },
      "処理": [
        "実装側が内部状態を初期化する（未実装。#231 の後続）"
      ],
      "引数": [],
      "戻り値": [],
      "副作用": "内部状態を初期化する",
      "エラー": []
    } */
    virtual void reset() = 0;

    /* {
      "責務": {
        "is_terminal": "終局しているかを返す"
      },
      "処理": [
        "実装側が終局判定を返す（未実装。#231 の後続）"
      ],
      "引数": [],
      "戻り値": {
        "terminal": "終局なら true"
      },
      "副作用": [],
      "エラー": []
    } */
    virtual bool is_terminal() const = 0;

    /* {
      "責務": {
        "current_player": "手番のプレイヤー番号を返す"
      },
      "処理": [
        "実装側が手番を返す（未実装。#231 の後続）"
      ],
      "引数": [],
      "戻り値": {
        "player": "手番のプレイヤー番号（0 始まり）"
      },
      "副作用": [],
      "エラー": []
    } */
    virtual std::size_t current_player() const = 0;

    /* {
      "責務": {
        "legal_action_count": "現在の局面の合法手数を返す"
      },
      "処理": [
        "実装側が合法手数を返す（未実装。#231 の後続）"
      ],
      "引数": [],
      "戻り値": {
        "count": "合法手数"
      },
      "副作用": [],
      "エラー": []
    } */
    virtual std::size_t legal_action_count() const = 0;

    /* {
      "責務": {
        "information_state": "手番側から見た情報集合のキーを返す"
      },
      "処理": [
        "実装側が局面の観測からキーを作る（未実装。#231 の後続）"
      ],
      "引数": [],
      "戻り値": {
        "key": "情報集合のキー"
      },
      "副作用": [],
      "エラー": []
    } */
    virtual std::string information_state() const = 0;

    /* {
      "責務": {
        "apply_action": "合法手の番号で行動を適用して局面を進める"
      },
      "処理": [
        "実装側が行動を適用する（未実装。#231 の後続）"
      ],
      "引数": {
        "action": "合法手の番号（0 以上 legal_action_count 未満）"
      },
      "戻り値": [],
      "副作用": "内部状態が進む",
      "エラー": [
        "範囲外の番号は std::invalid_argument（実装側で検査）"
      ]
    } */
    virtual void apply_action(std::size_t action) = 0;

    /* {
      "責務": {
        "returns": "終局時の各プレイヤーの報酬を返す"
      },
      "処理": [
        "実装側が報酬を返す（未実装。#231 の後続）"
      ],
      "引数": [],
      "戻り値": {
        "returns": "プレイヤー番号順の報酬"
      },
      "副作用": [],
      "エラー": []
    } */
    virtual std::vector<double> returns() const = 0;
};

/* {
  "責務": {
    "BestResponseLearner": "強化学習側（最良応答に近い方策）の口。行動選択と経験の受け渡しを定める"
  },
  "処理": [
    "行動選択は合法手の確率分布から、経験の蓄積は reservoir 等の補助記憶を経て行う（実装は未了。#231 の後続）"
  ],
  "フィールド": [],
  "副作用": "observe_transition は学習器の内部状態を変える",
  "エラー": []
} */
class BestResponseLearner {
  public:
    virtual ~BestResponseLearner() = default;

    /* {
      "責務": {
        "policy": "情報集合での合法手の確率分布を返す"
      },
      "処理": [
        "実装側が方策を返す（未実装。#231 の後続）"
      ],
      "引数": {
        "info_state": "情報集合のキー",
        "legal_count": "合法手数"
      },
      "戻り値": {
        "probabilities": "合法手数の長さの確率分布"
      },
      "副作用": [],
      "エラー": []
    } */
    virtual std::vector<double> policy(const std::string& info_state, std::size_t legal_count) const = 0;

    /* {
      "責務": {
        "observe_transition": "1遷移ぶんの経験を学習器へ渡す"
      },
      "処理": [
        "実装側が経験を補助記憶へ入れ、必要なら更新する（未実装。#231 の後続）"
      ],
      "引数": {
        "info_state": "遷移前の情報集合",
        "legal_count": "遷移前の合法手数",
        "action": "選ばれた行動",
        "reward": "遷移で得た報酬"
      },
      "戻り値": [],
      "副作用": "学習器の内部状態が変わる",
      "エラー": []
    } */
    virtual void observe_transition(const std::string& info_state, std::size_t legal_count, std::size_t action,
                                    double reward) = 0;
};

/* {
  "責務": {
    "AveragePolicyLearner": "教師あり側（平均戦略を近似する学習器）の口。最良応答側の行動の履歴から平均戦略を学ぶ"
  },
  "処理": [
    "実装は未了（#231 の後続。学習バックエンドに依存する）"
  ],
  "フィールド": [],
  "副作用": "train は学習器の内部状態を変える",
  "エラー": []
} */
class AveragePolicyLearner {
  public:
    virtual ~AveragePolicyLearner() = default;

    /* {
      "責務": {
        "train": "補助記憶から抽出した（情報集合, 行動）の組で平均戦略を1回更新する"
      },
      "処理": [
        "実装側が損失を計算して更新する（未実装。#231 の後続）"
      ],
      "引数": {
        "info_states": "情報集合の一覧",
        "legal_counts": "各情報集合の合法手数",
        "actions": "各情報集合で選ばれた行動"
      },
      "戻り値": [],
      "副作用": "学習器の重みが変わる",
      "エラー": []
    } */
    virtual void train(const std::vector<std::string>& info_states, const std::vector<std::size_t>& legal_counts,
                       const std::vector<std::size_t>& actions) = 0;

    /* {
      "責務": {
        "policy": "学習済みの平均戦略の確率分布を返す"
      },
      "処理": [
        "実装側が推論して返す（未実装。#231 の後続）"
      ],
      "引数": {
        "info_state": "情報集合のキー",
        "legal_count": "合法手数"
      },
      "戻り値": {
        "probabilities": "合法手数の長さの確率分布"
      },
      "副作用": [],
      "エラー": []
    } */
    virtual std::vector<double> policy(const std::string& info_state, std::size_t legal_count) const = 0;
};

} /* namespace kadoka::nfsp */
