# 全公式AIの接続計画（共通の型・登録・学習・分離する共通機能）

- 目的: 全公式AI162体（名前付き103体、名前なし59体）を、既存の Engine・ParticipantRegistry・[AI 構築キュー](AI_BUILD_QUEUE.md) へ接続する実装計画を定めます。
- 状態: 下書き（全体未承認）
- 最終確認日: 2026-12-28

> **本ページは日本語正本（canonical document）です。** AI ごとの行は子ページにあります。承認は主担当が行います。本ページの作成は、実装や承認の完了を意味しません。

## 要約

AI ごとの行は [名前付き103体](AI_CONNECTION_PLAN_NAMED.md) と [名前なし59体](AI_CONNECTION_PLAN_PURE.md) にあります。各行は、family、型、履歴、学習器、固有 fixture、実装先、依存、照合を持ちます。型ごとに共通する項目は、本ページで定めます。

整合は `python3 tools/check_connection_plan.py` で検査します。背景の欠落一覧は [接続仕様と設計欠落レビュー](AI_IMPLEMENTATION_CONNECTION_REVIEW.md) です。

## 型（欠落表の共通項目）

| 型        | Engine 接続                                | 予算停止                                                                               | データ形式                      |
| -------- | ---------------------------------------- | ---------------------------------------------------------------------------------- | -------------------------- |
| SEARCH   | `Engine` 派生。Core の合法手と探索を使う              | node・depth・時間の上限で打ち切り、直前の最善手を返す                                                    | preset（JSON）               |
| NN       | `Engine` 派生。固定 checkpoint を読む            | 推論と探索を時間上限で打ち切る                                                                    | checkpoint と学習データ（対局単位で分割） |
| LEARN    | `Engine` 派生。固定した統計・木・DB・Genome を読む       | 検索と探索を時間上限で打ち切る                                                                    | 版と digest を持つ snapshot     |
| RANDOM   | `Engine` 派生。seed で再現する                   | 候補の計算を時間上限で打ち切り、fallback を返す                                                       | preset と seed              |
| RULE     | `Engine` 派生。観測から自分で候補を作る。Core の拒否後に再提案する | 再提案の回数の上限を持つ                                                                       | preset と seed              |
| EXTERNAL | 既存の外部エンジン adapter を使う（別の runtime）        | adapter の期限で止める（[#544](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/544)） | USI と版                     |

型は Issue 本文の主な仕組みから決めます。実装で違う型が必要になった時は、行と理由を直して主担当が承認します。

## 共通の接続規則

### 履歴（K-02、K-03）

- 履歴が「必須」の AI は、`search(const SearchRequest&)` を override し、`history_aware()` を `true` にします。
- 「必須」の AI の `search(position, limits)` は、`std::invalid_argument` を投げます。
  - 理由: 既定 adapter が空の履歴を拒否する動作と揃います。
  - 退けた案: 履歴なしの劣化動作は、呼び出し側が気づかずに固有の目的が失われるため採りません。
- 「任意」の AI は、千日手を探索内で扱う時だけ `history_aware()` を `true` にします。

### 評価値と固有の目的値（K-04）

- `SearchResult` は変えません。
- `score_cp` は、校正できる評価だけに入れます。校正できない時は 0 にし、`info` に `score=uncalibrated` を書きます。
- 固有の目的値は `info` に `key=value` の形で書きます。
  - 退けた案: フィールドの追加は、全 Engine に影響するため採りません。

### 合法な fallback（K-05）

- 予算の開始前に、Core の合法手生成で fallback を1手確保します。共通関数への切り出しは、下の分離案 A です。
- RULE の AI は対象外です。隠れた合法手選択でキャラクターを変えないためです。
- 合法手がない時は、既存の `EngineAction` と対局側の規約に従います。

### ParticipantRegistry への登録（K-07）

| 項目                         | 値                                                                            |
| -------------------------- | ---------------------------------------------------------------------------- |
| `family`                   | 子ページの family。実装済みの AI は、コードの値（`sakeyoi-ameba`、`seesaw`、`mei`、`pure_*`）に合わせます |
| `kind`                     | EXTERNAL は `external`。学習器がある AI は `experimental`。他は `classical`              |
| `layer`                    | 名前なしは `raw`。名前付きは `full`                                                     |
| `model_id`・`model_version` | 学習器がある AI は checkpoint または snapshot の ID と版。ない AI は `builtin` と `v1`         |
| `search_config_hash`       | 正規化した preset の SHA-256                                                       |
| `orchestrator_config_hash` | 単独の AI は文字列 `orchestrator=none` の SHA-256                                    |
| `time_control_config_hash` | 正規化した時間制御の SHA-256                                                           |

participant ID は、Registry が上の項目から作ります。`kind`・`layer`・空にできない `model_id` は、[43候補の仕様](PURE_43_CANDIDATE_SPEC.md) で未決定でした。本ページは上の値を採ります。

- 理由: Registry は空の `model_id` を拒否します。固定の文字列なら、再現できます。
- 退けた案: 非学習型だけ Registry の検査を緩める案は、共通仕様の変更になるため採りません。

## 学習プロファイル

学習器がある行は、[学習プロファイルの検査](AI_BUILD_QUEUE.md)（`tools/league_learning/learning_profile.py`）の形にします。`ai_id` は family、`purpose` は固有 fixture、`learner.kind` は学習器、`target_metric` と `adoption.metric` は目的指標です。残りの項目は次の共通値です。学習器がない行には、学習を強制しません。

| 項目                      | 値                                                                                   |
| ----------------------- | ----------------------------------------------------------------------------------- |
| `comparison.opponents`  | 同じ family の固定した直前の版                                                                 |
| `comparison.conditions` | 先後を入れ替えた同じ時間予算                                                                      |
| `adoption.min_gain`     | 0（暫定値。[#498](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/498) で実測後に見直し）   |
| `adoption.min_games`    | 200（暫定値。[#498](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/498) で実測後に見直し） |
| `data.source`           | 由来を記録した自己対局または棋譜（DB 型は固定 snapshot）                                                  |
| `data.holdout`          | 対局単位で分離した評価用の対局                                                                     |

目的指標が「未対応」の行は、固有の目的を `adoption_gate` の指標で表せません。分離案 B ができるまで、採用判定の対象にしません。固有の目的を勝率に置き換えないためです。

## 分離する共通機能（別 Issue の案）

次の案は、まだ Issue にしていません。起票は主担当が行います。

| 案   | 内容                                                      | 対象           | 関連   |
| --- | ------------------------------------------------------- | ------------ | ---- |
| A   | 予算の開始前に合法 fallback を確保する共通関数                            | RULE 以外の全 AI | #498 |
| B   | `adoption_gate` に固有の目的指標（合法率、模倣一致率、音楽・美術の得点など）を追加できる仕組み | 目的指標が未対応の行   | #428 |
| C   | `info` の `key=value` の書式と、評価値の校正の共通部品                   | 評価を持つ AI     | #498 |

既存の Issue がある共通機能は、新しく作りません。期限と中断は #544、物理の基盤は #383、乱数の基盤は #352、学習の基盤は #428 です。

## 照合の結果

- 名前の重複と family の重複はありません（検査で確かめます）。
- 対象外は、Negamax（Minimax と同じ）、PVS と NegaScout（Alpha-Beta の preset）です。162体には含めていません。
- 以前の「個別設計なし42件」は、[43候補の仕様](PURE_43_CANDIDATE_SPEC.md) で解消しました。
- 以前の「台帳に無い識別子18件」は、CMake の test や実行ファイルの名前で、別の候補ではありません。
- 名前なしと発展型の名前付き AI は、別個体にします。純粋な手法に余分な方式を混ぜないためです。

## 未完了

- 主担当の承認（全162行）。
- 分離案 A〜C の起票。
- 名前付き AI の Issue の完了条件ごとの照合（先頭10体は [欠落リスト](GAP_LISTS.md) があります。残りは、担当が実装前に行います）。
- 依存列の Issue の部品への接続。部品の完成後に行います。
