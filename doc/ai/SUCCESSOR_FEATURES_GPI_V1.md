# Successor Features / GPI v1

- 目的: Issue #552 の第2回リーグ候補（成功特徴量と Generalized Policy Improvement で候補手を選ぶ Core 向け Engine）の仕様と、完了条件ごとの達成状況を定めます。
- 状態: v1 実装（未達あり。達成状況は後述）
- 最終確認日: 2026-12-24

## 要約

成功特徴量（Successor Features）型の AI は、根の手番から見た局面特徴量 φ の将来の占有量を、policy ごとの行列 M_i で予測し、報酬の重み w との内積で価値を得ます。候補手ごとに φ を作り、policy の max を取る GPI（Generalized Policy Improvement）で最大の手を選びます。

v1 の特徴量は、駒得・相手の王手・相手の合法手数の 3 次元です。既定の policy 集合と重みは暫定 preset で、学習はまだ行いません。Registry 登録と先後交換を含むリーグ対局の接続は実装済みです（単体試験の範囲）。未達は、未見相手、同予算の WDL 比較、メモリ計測、学習の 4 点です。このうち未見相手・WDL・メモリ・学習は仕様不足のため未着手で、理由は「完了条件の達成状況」に書きます。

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
| 先後交換対局 | 一部 | `run_gpi_league`（sf_gpi_league.hpp）で Registry 登録と ai_league の総当たりを接続し、先後交換の 2 局を headless で試験。強い相手との実対局による比較は未実施 |
| 未見相手での検証 | 仕様不足 | 未見相手の集合（どの個体・どの局数か）が #552 の本文に無い。決まり次第、`run_gpi_league` に相手を渡して行う |
| 棋力・速度・メモリ・停止遵守の測定 | 一部 | 停止遵守（node 上限・時間上限・中断）は試験済み。棋力は未測定。メモリは計測方法と上限値が #552 の本文に無いため仕様不足 |
| 同予算の WDL 基準 | 仕様不足 | 「同予算」の定義（node・時間・手数のどれを揃えるか）と比較する相手が #552 の本文に無い |
| 合法 fallback | 達成 | 評価 0 件でも先頭の合法手を返す。node_limit = 0 の試験あり |
| 期限内の完了結果・固定 seed | 達成 | 乱数を使わず、同じ入力で同じ結果。seed は持たない |
| 学習 recipe と provenance | 一部 | w と M_i の学習は未実装で、学習の目的関数・データ・recipe の形式が #552 の本文に無い（仕様不足）。由来の接続点 `make_gpi_provenance` は実装済みで、学習 recipe の hash が無い間は `preset` と記録する（試験済み） |

## 学習 provenance の接続規則（#552）

- 由来は `make_gpi_provenance(config, recipe_config_hash)` で作ります。`gpi_config_hash` は個体の `search_config_hash` と同じ値です。
- 学習 recipe の `config_hash`（`OfficialTrainingRecipe`、`tools/training_recipe`）を `recipe_config_hash` に渡します。空なら `source` は `preset`、空でなければ `trained` です。
- 学習の目的関数・データ・recipe の中身（どの dataset を使うか、どの重みを学習するか）は #552 の本文に無いため決めていません。決まった時に、学習側がこの接続点へ hash を渡します。
- 学習で得た w と M_i は、`SuccessorFeatureGpiConfig` に入れて個体を作り直します。値が変われば `search_config_hash` と個体 ID が変わります。

## 暫定値（#552）

- 駒の価値表、φ2 の正規化（100 で割る）、既定の 2 つの policy と重み `{1.0, 0.5, -0.5}` は暫定です。学習や対局で決め直します。
- 値の尺度を決めるまで `score_cp` は 0 を返します。

## 検証

- `pure_successor_features_gpi_test`（CTest 登録）で、特徴量・GPI・アブレーション・固定局面・予算と中断を検査します。
- 対局ハーネス: `pure_successor_features_gpi_test` に、Registry 登録と先後交換を含む 2 局の headless 対局の試験を含みます。
- 検査は `python3 tools/check_json_comments.py origin/main HEAD`、`python3 tools/check_shortcuts.py --base origin/main --head HEAD`、`python3 tools/check_docs.py doc`、`python3 tools/check_links.py doc/README.md` で行います。

## 関連

- 実装: `tools/pure_successor_features_gpi/`（Engine と Core 向けの関数、Registry・リーグ接続は sf_gpi_league）
- 個体の一覧: [第1回リーグ参加者](../development/FIRST_LEAGUE_ROSTER.md)、[純粋手法 AI の候補](../development/PURE_TECHNIQUE_AI_QUEUE.md)
