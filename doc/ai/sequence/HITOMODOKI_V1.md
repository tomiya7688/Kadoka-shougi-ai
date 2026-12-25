# ヒトモドキ v1

- 状態: v1 仕様（段階1: 因果的な履歴文脈と手動調整の入口まで。学習・Transformer は未実装）
- 最終確認日: 2026-12-25
- 関連: Issue [#315](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/315)、親 #205、関連 #16 #302

## 要約

ヒトモドキは、現在局面だけでなく「そこへ至った着手列」を因果的に読んで手を選ぶ名前付きの Engine です。本版は、学習を使わない固定の規則で次を実装します。

- 履歴から、着手ごとの記録（手番、材料差の増減、既出局面への回帰）を作る。未来の局面は使わない。
- 直近の文脈窓の中で既出の局面へ戻る手に減点を課す。窓が 0 なら現在局面のみ（position-only）になる。
- 文脈の評価推移を、局面評価（Value）へ加える。
- リーグ対局の得点から、設定を手動で選ぶ入口を用意する。エンジンからは呼ばず、自動では設定を変えない。

Transformer、事前学習、方策・価値の学習、探索との統合、KV cache は未実装です（後述「未完了」）。

## 目的と完了条件

Issue #315 の目的は、現在局面に加えて着手列・時間・探索の履歴を sequence として読み、その文脈を Policy / Value / Search に使う公式強豪 AI を作ることです。本版はその最初の段階で、完了条件のうち次を満たします。

| 完了条件（Issue #315）                                         | 本版の状態                                                     |
| -------------------------------------------------------- | --------------------------------------------------------- |
| sequence schema/tokenizer                                | 満たす（手番・材料差・既出回帰の 3 項目。`tokenize_history`）                 |
| position-only A/B                                        | 満たす（`context_length = 0` が現在局面のみの基準）                      |
| causal/future leakage test                               | 満たす（prefix の token 列が全体の先頭と一致する試験）                        |
| partial-history fallback                                 | 満たす（履歴が現在局面 1 つだけの判断と一致する試験）                              |
| history shuffle/truncation diagnostics                   | 一部（評価推移の重み付けの向きを試験。学習モデルの感度測定は未実装）                        |
| AI Pool / League登録                                       | 未（Registry 登録と league ハーネスは未作成）                           |
| 賢者メリースライムSequence Expert I/F                             | 未                                                         |
| Transformer baseline / Policy-Value の学習 / 事前学習           | 未（本版は固定規則）                                                |
| incremental inference / cache、search integration、latency | 未                                                         |
| hidden-information leakage test                          | 対象外（shogi は完全情報のため、推論入力に隠し情報が無い。token は Core の局面と着手だけを使う） |

## 入力と token

- 入力は `std::span<const Position>` の履歴です。末尾が探索対象の局面と一致する必要があります。
- token `i` は `history[i]` から `history[i + 1]` への 1 手だけで決まります。
- `mover`: その手を指した側。
- `gain_cp`: 着手側の視点で、着手後と着手前の Core 固定評価（`MaterialEvaluator`）の差。捕獲や成りで変わります。
- `returns_to_seen`: 着手後の局面が、その手より前の履歴に既にあるかどうか。

時計（clock）、探索の評価・深さ、手の種類の token は本版に入れていません。Issue の候補には挙がっていますが、Core の既存 API で安定して得られる範囲に絞りました。

## 文脈の読み方

- 文脈窓は末尾から `context_length` 個の token です（既定 8）。
- 新しい token の重みは 1、以前の token は `decay` の累乗で減らします（既定 0.5）。
- 根側の手は +、相手側の手は − の符号で `gain_cp` を重み付けし、重みの和で割ります。これが評価推移（`trend_cp`、根視点）です。

## 判断

1. 根が終端、または合法手が無ければ指しません（`stop` に理由を書く）。
1. 合法手は Core の `generate_legal_moves` だけを使います。
1. 各手の着手後の局面を、根視点の固定評価で採点します。
1. 文脈窓（末尾 `context_length` 局面、現在局面を含む）に既出の局面へ戻る手には、`repeat_penalty_cp` を課します。
1. Value は、根局面の固定評価に `trend_cp` を `trend_weight_percent` の割合で加えた値です。
1. 採点が最大の手を返します。同点は列挙順で先頭の手です。

乱数を使わないため、同じ履歴と設定からは必ず同じ手が出ます。

## 設定値

| 項目                     | 既定値 | 扱い                    |
| ---------------------- | --- | --------------------- |
| `context_length`       | 8   | 暫定値（#315）。0 で現在局面のみ   |
| `decay`                | 0.5 | 暫定値（#315）。(0, 1\] の範囲 |
| `repeat_penalty_cp`    | 300 | 暫定値（#315）             |
| `trend_weight_percent` | 20  | 暫定値（#315）             |

Issue は具体値を書いていないため、上の既定値は推測です。実戦の結果で決めるまでの仮の値で、各値の行に #315 を書いています。

## 手動の調整入口

- `select_config_from_league(current, records, min_games)` は、リーグ対局の得点（勝ち 1、引き分け 0.5、負け 0）から、現在より得点率の高い設定を選びます。
- 対局数が `min_games` 未満の設定は候補にしません。現在の設定に十分な記録が無ければ、現在の設定をそのまま返します。
- エンジンや判断関数からは呼びません。人が結果を見て呼び出し、返った設定を使うかどうかは人が決めます。

Issue は「AI Pool / League tuning」と「継続strength gate」を求めています。自動の学習ループは作らず、まず手動で比べられる入口を作りました。

## テスト

`hitomodoki_test`（`tests/hitomodoki_test.cpp`）は次を確かめます。

- token が因果的（prefix の token 列が全体の先頭と一致する）。
- 文脈窓 0 と、現在局面 1 つだけの履歴が同じ判断になる（部分履歴の縮退）。
- 同じ入力から同じ判断になる。
- 王の往復（5i5h、5a5b、5h5i、5b5a）で開始局面に戻った時、既出回帰の減点が文脈窓の中だけで付く。
- 評価推移は新しい手ほど重く数える。
- 終端局面は指さずに理由を返す。
- Engine の名前、履歴つき要求の整合チェック、合法手の返却。
- 不正な設定と空の履歴の例外。
- 手動の調整入口の選択（記録不足、候補外、得点率が上がらない場合、不正な `min_games`）。

## 未完了（#315 の残り）

- Transformer と causal mask の学習モデル、事前学習、Policy / Value の学習。
- 探索（root prior、move ordering、uncertainty-triggered search）との統合と、探索込みの遅さの測定。
- KV cache と incremental inference。
- AI Pool 登録、League 対局ハーネス、賢者メリースライムの Expert I/F、汎用 Preset との分離。
- history shuffle と truncation の本格的な診断（学習モデルで行う）。

## 仕様不足（#315）

Issue #315 の残りの完了条件は、次の依存先が決まるまで実装しません。各項目の依存を次に示します。推測の値や仮の実装は置いていません。

- Transformer baseline / Policy-Value の学習 / 事前学習: 依存: #217（履歴付き局面・合法手・終局判定の共通 I/F）、#498（全公式AIの実装接続仕様）、#500（学習・推論の固有契約、causal mask と padding の仕様）。
- incremental inference / cache、search integration、search-inclusive latency: 依存: 上の学習モデル（KV cache の対象が決まるため）と、探索側の root prior / move ordering の I/F（#498）。
- AI Pool / League 登録と League 対局: 依存: #517（AI Pool / League への実登録と League 実対局）、#546（RatingStore の冪等更新）。
- 賢者メリースライムの Sequence Expert I/F: 依存: #518（メリースライム側の Expert 接続）、#16。
- 汎用 Transformer / Game Sequence Preset との分離: 依存: #302（汎用 Preset / Model の方針）。本版は名前付き Engine の `hitomodoki` だけを登録対象とし、汎用 Preset は作りません。
- history shuffle / truncation の本格的な診断（学習モデルの感度測定）: 依存: 上の学習モデル。固定規則の範囲では、文脈窓 0 と 1 の推移の違い、および token の並びの向きを `hitomodoki_test` で確かめています。
- 学習データの lineage と評価データ漏洩防止: 依存: #547（Dataset Registry）。本版は学習データを使わないため、学習を始める時に決めます。

## 承認が必要な補完

- 承認: 主担当 / 承認日: 2026-12-22
  - 文脈の評価推移の重み（指数減衰）、既出回帰の減点、Value への加算の式。Issue の意図に沿う最小の案として採用しました。
  - 手動の調整入口は、得点率の最大を選ぶ単純な規則です。学習の仕組みではありません。
