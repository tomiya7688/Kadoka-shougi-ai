# 定跡の候補供給（Opening Provider）と探索候補への戻し（v1）

- 目的: 定跡データを候補手の供給源として扱う `OpeningProvider` の共通インターフェースと、定跡が無い局面で探索側の候補へ戻す接続の仕様を定めます。
- 状態: 基幹部品を実装済み（テスト付き、CMake に登録済み）。候補生成への接続点（`decide_with_opening`）は作成済みです。完了条件の provider I/F と tests は満たしています。integration（賢者メリースライムの候補生成本体への接続）は未実装（依存: #16）です。
- 最終確認日: 2026-12-24
- 親ページ: [着手選択器（Move Selector）の共通I/Fと2方式（v1）](MOVE_SELECTOR_V1.md)

> **この文書は日本語正本（canonical document）です。**

## 要約

局面の識別子から、定跡の候補手（指し手・信頼度・重み）を返すのが `OpeningProvider` です。定跡の候補は、着手選択器（`MoveSelector`）で選びます。スコアは信頼度と重みの積です。定跡の手が得られないときは、探索側の候補を同じ選択器で選びます。どちらの出所かは `OpeningSource` で返します。

## 範囲

- 対象: `OpeningProvider` の共通I/F、メモリ上の供給源（`InMemoryOpeningProvider`）、候補の検証、定跡から探索側への戻し（`choose_with_opening`）。
- 対象: 候補生成への接続点（`OpeningSettings`、`OpeningDecisionRecord`、`EngineCandidateGenerator`、`decide_with_opening`）。既定は無効で、無効時は定跡の供給源を参照しません。決定の記録に供給源・選択器の名前と seed を残します。
- 対象外: 定跡ファイルの読み込み形式、定跡データの作り方。賢者メリースライムの候補生成本体（#16）への組み込みは、その実装後に行います（現時点では呼び出し側が `EngineCandidateGenerator` を差し込みます）。

## インターフェース

| 名前                                                  | 役割                                                        |
| --------------------------------------------------- | --------------------------------------------------------- |
| `OpeningCandidate`                                  | 指し手 `move`、信頼度 `confidence`（0 以上 1 以下）、重み `weight`（0 以上）。 |
| `OpeningProvider`                                   | `candidates(局面の識別子)` で定跡の候補を返す抽象クラスです。                    |
| `InMemoryOpeningProvider`                           | `add(局面の識別子, 候補)` で登録します。同じ局面は後の登録で置き換えます。                |
| `choose_with_opening(provider, 局面, selector, 探索候補)` | 定跡から選び、無ければ探索候補から選びます。                                    |
| `OpeningSettings`                                   | `enabled`（既定 `false`）と `seed`（再現用の記録）を持ちます。                       |
| `EngineCandidateGenerator`                          | 局面から探索側の候補を作る差し込み口です。賢者メリースライムの生成器は未接続です（#16）。 |
| `decide_with_opening(設定, provider, 局面, selector, 生成器)` | 設定に従って1手を決め、`OpeningDecisionRecord`（有効フラグ・名前・seed・選んだ手と出所）を返します。 |

## 規則

- 局面の識別子は空にできません。空のときは `invalid_argument` です。
- 信頼度が 0 以上 1 以下の有限値でないとき、または重みが 0 以上の有限値でないときは、登録できません。
- 定跡の候補のスコアは、信頼度と重みの積です。
- 定跡の候補があり、選択器が手を返せばその手を `opening` として返します。
- 定跡が無い、または選択器が手を返さなかったときは、探索側の候補を同じ選択器で選び、`engine_fallback` として返します。
- どちらからも手が無ければ `nullopt` を返します。
- 定跡接続の既定は無効です。無効のときは定跡の供給源を参照せず、探索側の候補だけを選択器で選び、出所は `engine_fallback` です。
- 生成器が空のときは `invalid_argument` です。有効なときに局面の識別子が空でも `invalid_argument` です。
- seed は `OpeningSettings` に記録する値です。乱数源は選択器が持つため、同じ seed で作った選択器は同じ候補・同じ順序で同じ手を返します（再現の条件）。

## 検査

`kadoka_opening_provider_test`（CTest 登録）で次を確かめます。

- 登録と検索、未登録の局面が空になること、再登録で置き換わること。
- 空の識別子、範囲外の信頼度、非有限の信頼度、負の重みが拒否されること。
- 定跡があれば定跡の手（信頼度×重みが最大）が選ばれ、出所が `opening` になること。
- 定跡が無い局面では探索候補へ戻り、出所が `engine_fallback` になること。
- 定跡側で選択器が手を返さなければ探索側へ戻ること。
- どちらも無ければ `nullopt` になること。
- 既定の設定では定跡を使わず、有効時は定跡の手が出所 `opening` で返ること。
- 決定の記録に有効フラグ・名前・seed が残ること。同じ seed の選択器で同じ手が返ること。
- 空の生成器と、有効時の空の局面識別子が拒否されること。
