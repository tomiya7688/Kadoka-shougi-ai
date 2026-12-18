# Core 判定部品（GameJudge）

- 目的: Core が提供する着手の適用・取り消し・終局判定・局面 ID の共通部品を定めます。
- 状態: 現行
- 最終確認日: 2026-12-18
- 関連: [対局結果契約](GAME_OUTCOME.md)、[千日手の裁定](REPETITION_ADJUDICATION.md)、[持将棋と入玉宣言の裁定](IMPASSE_ADJUDICATION.md)

## 要約

`engine/include/kadoka/judge.hpp` は、既存の合法手生成・詰み判定・千日手・持将棋の裁定を束ねます。多くの AI が共通で使えるよう、履歴付きの `GameJudge` を提供します。

## 内容

- 局面 ID: `position_id` は盤・持ち駒・手番を FNV-1a 64bit にします。手数は無視します。`position_key` は手数を除いた SFEN です。
- 適用と取り消し: `apply_legal_move` は合法手だけを適用し `UndoRecord`（着手前の局面）を返します。`unmake_move` で元の局面へ戻します。
- 終局判定: `judge_history` が、詰み・合法手なし・千日手・連続王手の反則・500 手持将棋（指し直し）の順に判定します。
- 投了と入玉宣言: `GameJudge::resign` と `declare_entering_king` が結果を記録し、`unmake` で解除します。

## 未対応

- 時間切れは対局時計の層で扱い、この部品では扱いません。
- 相互合意の持将棋の点数計算は `adjudicate_mutual_impasse_points` を直接使います。
