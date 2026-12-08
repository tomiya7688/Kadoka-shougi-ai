# 着手選択器（Move Selector）の共通I/Fと2方式（v1）

- 目的: 学習出力のスコアから実際の着手を選ぶ部分を差し替え可能にする共通インターフェース `MoveSelector` と、その2つの実装（argmax、top-k 抽選）、代わりの選択器による fallback の仕様を定めます。
- 状態: 実装済み（テスト付き、CMake に登録済み）
- 最終確認日: 2026-12-08
- 親ページ: [学習器の共通I/Fと reference trainer（v1）](REFERENCE_TRAINER_V1.md)

> **この文書は日本語正本（canonical document）です。**

## 要約

学習モデルは、候補手ごとにスコアを出します。`MoveSelector` は、そのスコア付き候補から1手を選ぶ共通の入口です。方式は次の3つです。

- `ArgmaxSelector`: 最高点の手を選びます。同点は先に並んだ手を選びます。
- `TopKSelector`: 点数の高い上位 k 手の中から、seed で決まる乱数で1手を選びます。
- `FallbackSelector`: 主の選択器が手を返さないとき、代わりの選択器で指します。

## 範囲

- 対象: 選択器の共通I/F、argmax、top-k、fallback、非有限値の扱い、seed による再現性。
- 対象外: 閾値（threshold）方式、温度付きsoftmax、探索（UCT/PUCT）との統合。これらは後続の作業で扱います。

## インターフェース

| 名前                                    | 種類    | 役割                                                                  |
| ------------------------------------- | ----- | ------------------------------------------------------------------- |
| `ScoredMove`                          | 構造体   | 候補手 `move` と、有限の実数のスコア `score` の組です。                                |
| `MoveSelector`                        | 抽象クラス | `name()` で表示名を返し、`select(candidates)` で1手を返します。                     |
| `ArgmaxSelector`                      | 実装    | 状態を持ちません。                                                           |
| `TopKSelector(k, seed)`               | 実装    | `k` が 0 のときは `std::invalid_argument` になります。                         |
| `FallbackSelector(primary, fallback)` | 組み合わせ | どちらかが空のときは `std::invalid_argument` になります。表示名は `主+fallback(代わり)` です。 |

## 規則

- 非有限のスコア（NaN と無限大）は候補から外します。
- 有効な候補が無いときは `nullopt` を返します。例外は出しません。
- 同点の扱いは、argmax と top-k で同じです。候補の並び順を保ち、先に並んだ手を優先します。
- top-k は、スコア降順（同点は並び順）に並べた上位 `min(k, 有効な候補数)` 手を抽選の対象にします。

## 決定性

- top-k の抽選は、`std::mt19937_64` を seed で初期化して行います。
- 抽選の範囲への変換は `std::uniform_int_distribution` を使わず、乱数の剰余で行います。標準ライブラリの分布は処理系ごとに結果が変わるためです。剰余による偏りは、k が小さいとき無視できる程度です。
- 同じ候補・同じ seed・同じ呼び出し順なら、出力は一致します。

## 検査

`kadoka_move_selector_test`（CTest 登録）で次を確かめます。

- argmax が最高点を選ぶこと、同点で先頭を選ぶこと。
- NaN と無限大が選ばれないこと。
- 有効な候補が無いとき `nullopt` になること（空、全て非有限）。
- top-k が上位 k 手の外を選ばないこと、全対象に届くこと。
- 同じ seed で同じ列になること。
- k = 0 と、空の選択器による fallback の組み合わせが拒否されること。
