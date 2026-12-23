#pragma once

// {
//   責務: [Decision Transformer の純粋部分（return-to-go の計算、目標 return の条件付け入力の作成、条件つき方策の選択）を提供する（Issue #246）],
//   依存: [標準ライブラリのみ],
//   未実装: [Transformer の学習本体と Core 接続は未実装（依存: 学習基盤 / Core）]
// }

#include <cstddef>
#include <vector>

namespace kadoka::pure_decision_transformer {

// 指し手が未確定（推論時の現在手など）であることを表す action 値。
inline constexpr int kUnknownAction = -1;

/* {
  "責務": { "GameResult": "終局結果を、手番 0 の勝ち・手番 1 の勝ち・引き分けの3種で表す" },
  "補足": ["報酬は終局の1手目（最後の手）だけに与える。勝ち +1、負け -1、引き分け 0 とする（手番の視点）"]
} */
enum class GameResult { kSide0Win, kSide1Win, kDraw };

/* {
  "責務": { "DecisionStep": "過去の対局の1手分（手番・局面の特徴量・指された手）を保持する" },
  "フィールド": {
    "side": "手番（0 か 1）",
    "state": "局面の特徴量（同じ対局の全手で次元を揃える）",
    "action": "指された手の ID（0以上）。現在手など未確定なら kUnknownAction"
  }
} */
struct DecisionStep {
    int side = 0;
    std::vector<double> state{};
    int action = kUnknownAction;
};

/* {
  "責務": { "DecisionTransformerConfig": "割引率・目標 return・文脈長の設定を保持する" },
  "フィールド": {
    "discount": "割引率 γ（0以上1以下）。既定 0.9（seesaw_policy の割引率と同じ桁。Issue #246 の「割引つき」指定に従う）",
    "target_return": "推論時に固定する目標 return（有限値）。既定 1.0（勝ちの報酬と一致）",
    "context_length": "条件付け入力に使う token 数（1以上）。既定 20（既存の類似実装の桁に合わせた値）"
  },
  "補足": ["既定値の桁は既存の類似実装に合わせた。学習で調整する値は Issue #246 の学習基盤の実装時に決める"]
} */
struct DecisionTransformerConfig {
    double discount = 0.9;
    double target_return = 1.0;
    std::size_t context_length = 20;
};

/* {
  "責務": { "ContextToken": "条件付け入力の1 token（return-to-go・局面の特徴量・指し手）を保持する" },
  "フィールド": {
    "return_to_go": "その時点から終局までの目標 return（推論時は目標値）",
    "state": "局面の特徴量",
    "action": "指し手の ID。未確定の現在手は kUnknownAction"
  }
} */
struct ContextToken {
    double return_to_go = 0.0;
    std::vector<double> state{};
    int action = kUnknownAction;
};

/* {
  "責務": { "ActionCandidate": "合法性と方策の評価値を持つ候補手1件を表す" },
  "フィールド": {
    "action": "指し手の ID（0以上）",
    "score": "条件つき方策の評価値（有限値。大きいほど良い）",
    "legal": "合法手なら true。非合法手は選択対象から除く"
  }
} */
struct ActionCandidate {
    int action = 0;
    double score = 0.0;
    bool legal = false;
};

/* {
  "責務": { "compute_return_to_go": "対局の手列と終局結果から、各手の return-to-go を終局から逆向きに累積して計算する" },
  "処理": [
    "入力を検証する（空でない・手番が 0 か 1・割引率が 0 以上 1 以下で有限）",
    "最後の手に終局の報酬 z（その手番の視点で +1、-1、0）を置く",
    "t を後ろから前へ進め、G_t = γ * s * G_(t+1) を計算する。s は手番が同じなら +1、異なれば -1"
  ],
  "引数": {
    "steps": "対局の手列（手番と指し手を使う）",
    "result": "終局結果",
    "discount": "割引率 γ"
  },
  "戻り値": { "returns": "各手の return-to-go（steps と同じ長さ、手番の視点）" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "手列が空、手番が 0 か 1 以外、割引率が範囲外または非有限" },
  "補足": ["報酬は終局の手だけに与えるため、途中の手の G は割引された終局値になる"]
} */
std::vector<double> compute_return_to_go(const std::vector<DecisionStep>& steps, GameResult result, double discount);

/* {
  "責務": { "build_conditioned_context": "目標 return を条件とする入力列（過去の手と現在の局面）を作る" },
  "処理": [
    "設定を検証する（文脈長 1 以上、目標 return が有限）",
    "現在の局面の特徴量と次元を、過去の手の特徴量と揃えて確かめる",
    "過去の手のうち末尾の context_length - 1 個を、return-to-go を目標値にした token とする",
    "末尾に、目標値と現在の局面を持ち指し手が未確定の token を追加する"
  ],
  "引数": {
    "history": "過去の手列（古い順）",
    "current_state": "現在の局面の特徴量",
    "config": "目標 return と文脈長の設定"
  },
  "戻り値": { "tokens": "古い順の条件付け入力（長さは最大 context_length）" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "文脈長が 0、目標 return が非有限、特徴量の次元が一致しない" },
  "補足": ["終局前は報酬が 0 のため、過去の token の return-to-go も目標値のまま保つ。途中の報酬を扱う場合は別途引き算する"]
} */
std::vector<ContextToken> build_conditioned_context(const std::vector<DecisionStep>& history,
                                                    const std::vector<double>& current_state,
                                                    const DecisionTransformerConfig& config);

/* {
  "責務": { "select_conditioned_action": "合法な候補のうち評価値が最大の指し手を、決定的に選ぶ" },
  "処理": [
    "候補の評価値が有限であり、合法な候補の指し手 ID が 0 以上であることを確かめる",
    "合法な候補の中で評価値が最大のものを選ぶ",
    "同点は候補の並びで先のものを選ぶ（決定的）"
  ],
  "引数": { "candidates": "候補手の一覧（合法性と評価値を含む）" },
  "戻り値": { "action": "選んだ指し手の ID" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "合法な候補がない、評価値が非有限、合法な候補の指し手 ID が負" },
  "補足": ["合法手のマスクは legal で表す。評価値の計算（学習済み Transformer）は呼び出し側の責務"]
} */
int select_conditioned_action(const std::vector<ActionCandidate>& candidates);

} // namespace kadoka::pure_decision_transformer
