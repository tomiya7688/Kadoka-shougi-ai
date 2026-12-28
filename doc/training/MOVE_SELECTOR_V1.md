# 着手選択器（Move Selector）の共通I/Fと2方式（v1）

- 目的: 学習出力のスコアから実際の着手を選ぶ部分を差し替え可能にする共通インターフェース `MoveSelector` と、その2つの実装（argmax、top-k 抽選）、代わりの選択器による fallback の仕様を定めます。
- 状態: 実装済み（テスト付き、CMake に登録済み）
- 最終確認日: 2026-12-28
- 親ページ: [学習器の共通I/Fと reference trainer（v1）](REFERENCE_TRAINER_V1.md)

> **この文書は日本語正本（canonical document）です。**

## 要約

学習モデルは、候補手ごとにスコアを出します。`MoveSelector` は、そのスコア付き候補から1手を選ぶ共通の入口です。方式は次の3つです。

- `ArgmaxSelector`: 最高点の手を選びます。同点は先に並んだ手を選びます。
- `TopKSelector`: 点数の高い上位 k 手の中から、seed で決まる乱数で1手を選びます。
- `FallbackSelector`: 主の選択器が手を返さないとき、代わりの選択器で指します。
- `NearBestRandomizer`: 最高点から閾値以内の近似候補だけで、確率的に手を散らします。明確に差がある場合や確率が 0 の場合は、最高点を指します。

## 範囲

- 対象: 選択器の共通I/F、argmax、top-k、fallback、近似候補の散らし（randomizer）、非有限値の扱い、seed による再現性。
- 対象外: 温度付きsoftmax、探索（UCT/PUCT）との統合、定跡からの候補供給（#74）。これらは後続の作業で扱います。

## インターフェース

| 名前                                          | 種類                                                                                 | 役割                                                                  |
| ------------------------------------------- | ---------------------------------------------------------------------------------- | ------------------------------------------------------------------- |
| `ScoredMove`                                | 構造体                                                                                | 候補手 `move` と、有限の実数のスコア `score` の組です。                                |
| `MoveSelector`                              | 抽象クラス                                                                              | `name()` で表示名を返し、`select(candidates)` で1手を返します。                     |
| `ArgmaxSelector`                            | 実装                                                                                 | 状態を持ちません。                                                           |
| `TopKSelector(k, seed)`                     | 実装                                                                                 | `k` が 0 のときは `std::invalid_argument` になります。                         |
| `NearBestRandomizer(threshold, rate, seed)` | 閾値 `threshold` は 0 以上の有限値、確率 `rate` は 0 以上 1 以下です。範囲外は `std::invalid_argument` です。 |                                                                     |
| `FallbackSelector(primary, fallback)`       | 組み合わせ                                                                              | どちらかが空のときは `std::invalid_argument` になります。表示名は `主+fallback(代わり)` です。 |

## 規則

- 非有限のスコア（NaN と無限大）は候補から外します。
- 有効な候補が無いときは `nullopt` を返します。例外は出しません。
- randomizer の手順は次のとおりです。(1) 最高点 `best` を求めます。(2) `best - threshold` 以上の候補を元の順に集めます（近似候補）。(3) 近似候補が 1 手だけなら、乱数を使わずその手を返します。(4) 確率 `rate` が 0 なら、乱数を使わず最高点を返します（zero mode）。(5) 乱数で `rate` の判定を行い、外れたら最高点を返します。当たったら近似候補から一様に 1 手選びます。
- 同点の扱いは、argmax と top-k で同じです。候補の並び順を保ち、先に並んだ手を優先します。
- top-k は、スコア降順（同点は並び順）に並べた上位 `min(k, 有効な候補数)` 手を抽選の対象にします。

## 決定性

- top-k と randomizer の抽選は、`std::mt19937_64` を seed で初期化して行います。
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
- randomizer で、明確差では散らさず最高点を返すこと（不発）。
- 確率 0 の zero mode で、常に最高点を返すこと。
- 散らす場合も近似候補の中だけから選び、両方の近似候補が出ること。
- 同じ seed と同じ呼び出し順なら同じ列になること。
- 負の閾値、範囲外の確率、非有限の閾値が拒否されること。
- 非有限の確率（NaN）が拒否されること。
- 主の選択器が手を返すとき、代わりの選択器を使わないこと（#44）。
- 各方式の表示名（`argmax`、`top_k`、`near_best_randomizer`）が固定の名前であること（#44）。
- 接続の口 `make_scored_moves` が手とスコアを元の順で組にし、個数の違いを `invalid_argument` で拒否すること。非有限のスコアは値を変えずに通し、Selector が除くこと（#44）。

## Issue #44 の完了条件との対応

- Selector I/F: `MoveSelector` と `ScoredMove` を実装済みです（#44）。
- 2 実装: `ArgmaxSelector` と `TopKSelector` を実装済みです（#44）。`NearBestRandomizer` と `FallbackSelector` は追加の実装です（#44）。
- deterministic tests: `kadoka_move_selector_test` で、seed の再現性と非有限値の除外を検査します（#44）。

## 依存で未実施の部分

- 学習出力（学習器が出すスコア）から、この Selector へ接続する部分のうち、変換の口 `make_scored_moves` は実装済みです（#44）。学習器の実行と結果の取り込みは未実装です（#44）。依存先は学習の実行基盤 `tools/heavy_job/run_heavy_slot.sh` で、main に入っていません（#44）。依存先の Issue 番号は未確認です。open Issue の題名と本文を `run_heavy_slot` と `heavy_job` で検索しても該当が無いためです（#44）。
- そのため、学習を実行した結果を使う検査は行いません。学習を実行するのは runner が main に入った後です（#44）。
- 接続は、runner が main に入った後の別の作業で扱います（#44）。

## 接続規則（runner 着後に適用する案）

- 入力: 学習器が出した候補手の列と点数の列を、純粋関数 `make_scored_moves(moves, scores)` で `ScoredMove` の列にします。並び順は学習器の出力順のままにします（同点の扱いが並び順に依存するため）（#44）。個数が違えば `std::invalid_argument` になり、接続の不整合として扱います（#44）。
- 点数: NaN と無限大は Selector 側で除外されるため、接続側では変換のみ行い、補正しません（#44）。
- 方式の選択: 既定は `ArgmaxSelector` とします。根拠は、同じ入力で同じ手を返すため、評価の再現性が保たれることです（#44）。`TopKSelector` と `NearBestRandomizer` は設定で明示された場合だけ使います（#44）。退けた案は、既定を top-k にする案です。対局ごとに手が変わり、評価が揺れるため退けました（#44）。
- fallback: 既定では組みません。根拠は、`ArgmaxSelector` と `TopKSelector` はどちらも「有効な候補が無いときだけ nullopt」という同じ条件で空を返し、代わりにしても結果が変わらないことです（#44）。退けた案は、代わりを既定で `ArgmaxSelector` にする案です。主が argmax のときは無意味で、他の方式でも結果が変わらないため退けました（#44）。設定で代わりを明示した場合だけ `FallbackSelector` を組みます（#44）。
- 再現性: seed は接続側で設定値として受け取り、同じ入力・同じ seed で同じ手を返すことを接続後の検査で確かめます（#44）。
