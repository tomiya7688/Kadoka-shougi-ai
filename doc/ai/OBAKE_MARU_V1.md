# おばけ まる（obake-maru）v1 の設計と実装範囲

- 目的: 公式 Obake AI「まる」の1手の決定（局所評価・Fruit Thought・Core 拒否後の再試行・発話の分離）の仕様と、実装した範囲を定めます。
- 状態: 下書き（draft-1）。Issue #203 の完了条件のうち、Python の純粋ロジック部分だけを実装済み。
- 最終確認日: 2026-12-18

## 要約

まるは、観測局面から自前の不完全な知識で候補を作り、局所的な評価（駒種の価値表なし）で選び、判定（Core の代わり）に提出します。拒否されたら同じ決定サイクル中はその候補を避けて再試行します。Fruit Thought は予算を実際に消費し、発話は理由符号を文言へ変える presentation 側に置きます。すべての値は版・設定・局面・seed から再現できます。

## 責務と境界（完了条件 1）

| モジュール | 責務 | 公開する関数・クラス |
| --- | --- | --- |
| `tools/obake_maru/maru_model.py` | 局面、手、まるの不完全な移動知識、候補生成、設定 | `MaruPosition`、`Move`、`MaruConfig`、`generate_candidates`、`apply_move` |
| `tools/obake_maru/maru_brain.py` | 特徴の寄与、合計点、理由符号（Maru Brain） | `score_candidate`、`noise_for` |
| `tools/obake_maru/maru_decision.py` | 予算、Fruit Thought、提出と再試行、停止理由 | `decide`、`MaruRetryState`、`validate_config` |
| `tools/obake_maru/maru_presentation.py` | 理由符号・イベント符号から発話への変換 | `MaruPresentation` |

- 内部: 移動知識の表 `MARU_KNOWLEDGE`、特徴の計算。
- 境界: 判定（合法性）は `decide` の引数 `judge` が担う。まるは Core の合法手生成器を呼ばない（Issue #203 の非目標）。
- 境界: 発話の文言は決定に入らない。`decide` は `presentation` を読まない。

## 候補生成と局所評価（完了条件 2〜5）

- まるの移動知識は不完全に作る。桂馬は真っすぐ2マス跳ぶと誤って持つため、意図的な違法手が出る。
- 持ち駒は空いている全マスへの打ちを作る（打ち歩の制限は知らない）。
- 特徴: `capture_bonus`、`promotion_bonus`、`attack_bonus`、`forward_bonus`、`abundance_bias`、`scarcity_bias`、`king_pressure_bonus`、`self_loss_penalty`、`maru_intuition`（seed 付きの揺らぎ）。
- 駒種の価値表は持たない。取る手は駒種に依らず `capture_bonus` を得る。
- 盤上の同種の駒の個数が「歩はたくさんいるのだ」などの理由になる（個数は価値ではない）。

## Thought Trace と理由符号（完了条件 6・11）

`decide` の結果の `traces` に、候補ごとの `move`、`features`、`total`、`reason`、`order` を入れます。理由符号は `capture`、`promotion`、`attack`、`forward`、`abundance.駒種`、`scarcity.駒種`、`king_pressure`、`self_loss`、`intuition`、`fallback` のいずれかです。

## Fruit Thought と予算（完了条件 7〜9）

- 1手の予算は `budget_steps`（単位は step）。単位と既定値は Issue #203 の未確定事項のため、仮値として `MaruConfig` に置いた。
- seed と局面から、発火するかを決める。発火すれば、りんご、なし、比較の順に予算から消費する。
- 予算の残りで候補を生成順に評価する。途中で切れれば `decision_status` は `partial` になる。
- 同じ版・設定・局面・seed なら、発火・消費・結果が同じになる。

## 再試行と拒否（完了条件 13〜16）

- 評価の高い順（同点は生成順）に `judge` へ提出する。拒否された手は `MaruRetryState` に入り、同じ局面・手番の間は再び提出しない。
- 再試行の上限は `max_retries`。上限に達すると `retry_limit` で止まる。
- 判定が拒否しても局面は変わらない。合法と判定された手だけを複製した局面へ適用する（`apply_move`）。
- 上限到達時の扱い（違法手だけで負けにするか）は、match/runtime 共通方針が未確定のため、本体は `move` を `None` にして理由を返すだけです（Issue #203 の未確定事項）。

## 停止理由

`stop_reason` は `accepted`、`terminal`、`no_candidate`、`cancelled`、`budget_exhausted`、`retry_limit`、`no_legal_proposal` のいずれかです。

## 発話（完了条件 17〜19）

- `MaruPresentation` が理由符号と、`win`・`loss`・`own_piece_captured` のイベント符号を文言へ変換する。
- `enabled` が False なら発話は出ない。決定の結果は発話の有無や文言に依らない（テストで確認）。

## 由来の記録（完了条件 20 の一部）

`provenance` に、エンジン名、アルゴリズムの版、設定の版、seed、局面 key を入れます。`rejected_records` に、拒否された提案（`accepted` が偽、`category` が `illegal`）を入れます。共通の TrainingRecord（Issue #6）への統合は未実装です。

## 未実装の項目（Issue #203 の完了条件）

- 完了条件 12（strong-engine relabel 後の gap 分析）: Issue #8 の関連作業に依存するため未実装。
- 完了条件 14・15 の C++ Core との結合: Core の `IllegalMove` 経路への実接続（Python 側の判定関数の代わりに Core を呼ぶ adapter）は未実装。テストは検査用の判定関数で代用した。
- 完了条件 17 の character event の実接続（ゲーム進行からの呼び出し）: 未実装。イベント符号と文言の変換だけを実装した。
- 完了条件 20 の TrainingRecord（Issue #6）への統合: 未実装。
- 完了条件 21・22 の docs と tests: 本ページと `tests/obake_maru/obake_maru_test.py` で、本実装の範囲だけを満たす。

## 仮値（Issue #203）

`MaruConfig` の数値（予算、消費、発火の千分率、揺らぎの振れ幅、加点、再試行上限）はすべて仮値で、Issue #203 の「初期値は設定化」に従って置いた。実測後に定める。
