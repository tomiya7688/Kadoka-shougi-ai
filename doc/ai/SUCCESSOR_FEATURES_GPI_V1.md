# Successor Features / GPI v1

- 目的: Issue #552 の第2回リーグ候補（成功特徴量と Generalized Policy Improvement で候補手を選ぶ Core 向け Engine）の仕様と、完了条件ごとの達成状況を定めます。
- 状態: v1 実装（未達あり。達成状況は後述）
- 最終確認日: 2026-12-24

## 要約

成功特徴量（Successor Features）型の AI は、根の手番から見た局面特徴量 φ の将来の占有量を、policy ごとの行列 M_i で予測し、報酬の重み w との内積で価値を得ます。候補手ごとに φ を作り、policy の max を取る GPI（Generalized Policy Improvement）で最大の手を選びます。

v1 の特徴量は、駒得・相手の王手・相手の合法手数の 3 次元です。既定の policy 集合と重みは暫定 preset で、学習はまだ行いません。未達は、リーグの先後交換対局、未見相手、同予算の WDL 比較、メモリ計測、Registry 登録、学習の 6 点です。理由は「完了条件の達成状況」に書きます。

## 目的と非目標

- 目的: 報酬の重みを変えた方策を GPI で再利用し、勝敗報酬を主軸に補助報酬の代理目的化を防ぐこと（Issue #552 の固有設計）。
- 非目標: 現時点で棋力の優位を主張すること。原論文・実装・性能は未検証です。
- 相手方策依存: 本 Engine は相手の応手を探索しません。minimax との差は、相手の最善応手を読まない点にあります。

## 特徴量 φ（feature_vector）

| 次元 | 内容 | 正規化 |
| --- | --- | --- |
| φ0 | 駒得（盤上と持ち駒の価値の差。根の手番側が正） | 駒の価値表（暫定、#552） |
| φ1 | 相手が王手されていれば 1、なければ 0 | なし |
| φ2 | 相手の合法手数 | 100 で割る（暫定、#552） |

合法手の列挙と王手判定は Core の関数だけを使います。

## GPI の値と着手選択

- policy i ごとに ψ_i = M_i φ を作り、重み w との内積 w · ψ_i を取ります。価値は内積の max です。policy が空なら 0 を返します。
- 合法手を Core で列挙し、先頭を fallback として確保します。候補を列挙順に評価し、価値が最大の手を返します。同点は先に列挙された手です。
- 中断旗・時間上限・node 上限は、各候補の前に確かめます。node 上限は評価する候補数の上限です。途中で止めても、評価済みの候補から選んだ手を返します。評価が 1 件も無ければ fallback の先頭手を返します。
- 乱数を使わないため、同じ局面と同じ予算なら同じ結果になります。履歴は使いません（千日手の扱いは後続で決めます）。

## 完了条件の達成状況（Issue #552）

| 条件 | 状況 | 根拠・理由 |
| --- | --- | --- |
| 固有アルゴリズムの fixture | 達成 | 駒得・王手・GPI の値・固定局面の選択を `tests/pure_successor_features_gpi_test.cpp` で検査 |
| 既存手法とのアブレーション | 一部 | policy を外した値の差を単体試験で検査。対局による比較は未実施 |
| 先後交換対局 | 未達 | リーグのハーネスへの接続が必要。Registry 登録の後に行う |
| 未見相手での検証 | 未達 | 対局基盤が必要 |
| 棋力・速度・メモリ・停止遵守の測定 | 一部 | 停止遵守（node 上限・時間上限・中断）は試験済み。棋力・メモリは未測定 |
| 同予算の WDL 基準 | 未達 | 対局基盤が必要 |
| 合法 fallback | 達成 | 評価 0 件でも先頭の合法手を返す。node_limit = 0 の試験あり |
| 期限内の完了結果・固定 seed | 達成 | 乱数を使わず、同じ入力で同じ結果。seed は持たない |
| 学習 recipe と provenance | 未達 | w と M_i の学習は未実装（#552） |

## 暫定値（#552）

- 駒の価値表、φ2 の正規化（100 で割る）、既定の 2 つの policy と重み `{1.0, 0.5, -0.5}` は暫定です。学習や対局で決め直します。
- 値の尺度を決めるまで `score_cp` は 0 を返します。

## 検証

- `pure_successor_features_gpi_test`（CTest 登録）で、特徴量・GPI・アブレーション・固定局面・予算と中断を検査します。
- 検査は `python3 tools/check_json_comments.py origin/main HEAD`、`python3 tools/check_shortcuts.py --base origin/main --head HEAD`、`python3 tools/check_docs.py doc`、`python3 tools/check_links.py doc/README.md` で行います。

## 関連

- 実装: `tools/pure_successor_features_gpi/`（Engine と Core 向けの関数）
- 個体の一覧: [第1回リーグ参加者](../development/FIRST_LEAGUE_ROSTER.md)、[純粋手法 AI の候補](../development/PURE_TECHNIQUE_AI_QUEUE.md)
