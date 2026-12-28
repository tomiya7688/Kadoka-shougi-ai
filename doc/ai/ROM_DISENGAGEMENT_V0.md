# メタルスライムのロム v0 設計

- 目的: 殴り合いの場所から離れる評価（接触・離脱・逃走網・追撃費用・一方的利益・別地点の反撃と詰めろ）と、その選択規則を定める。
- 状態: v0 拡張実装（Issue #395 の一部）。2手の逃走網・別地点の反撃・詰めろ・共有文脈・telemetry 保存形式・比較の入口・Pure/Reference 参照実装・HUD の表示データ・失敗の型を実装済み。Registry と #317 への登録・GUI への接続・実測の調整は後続単位（下の未解決事項）。
- 最終確認日: 2026-12-28
- 関連文書: [ISSUES_428-357（#395 の完了条件）](../ai_catalog/ISSUES_428-357.md)、[Specialty 共通骨組み](../../tools/specialty)

## 要約

ロムは「殴り合いの場所から離れる」公式AIです。合法手ごとに、接触の減少（離脱）、反撃の数（殴り合い危険）、動かした駒の安全な逃走の深さと分岐（逃走の質）、敵の追撃に使える応手の割合（追撃費用）、反撃されない捕獲の利益（一方的利益）、別地点の反撃と詰めろ（一方的利益の減点）、行き止まり（行き止まり危険）を計算します。基準 Engine の評価が最大から許容差以内の手の中で、ROM スコアが最大の手を選びます。

## 範囲

- 対象: `tools/rom`（ライブラリ `kadoka_shogi_rom`、試験 `kadoka_rom_test`）、`tests/rom_test.cpp`。
- 実装済み（v0 拡張）: 2手の逃走網（EscapeDepth・EscapeBranching）、別地点の反撃・詰めろ（SafeHit・OneSidedGain で参照）、同一手番の共有文脈（`TurnContext`）、Core の Position から文脈を作る入口（`build_turn_context`）、telemetry の保存形式（JSON Lines）、Pressure 対 Disengagement の比較入口。
- 後続単位（未実装）: 下の「未解決事項」を参照。

## 構成

```mermaid
flowchart LR
  Pos[Position] --> Ctx[build_turn_context]
  Ctx --> Feat[analyze_candidate]
  Feat --> Score[rom_score]
  Score --> Sel[select_rom_index]
  Base[基準 Engine の子局面評価] --> Sel
  Sel --> Move[指し手]
  Feat --> Tel[telemetry JSON Lines]
  Feat --> Bench[比較の入口]
```

- `rom_features`: 接触（`analyze_contact`）、自駒の脅威（`own_threatened_squares`）、共有文脈（`TurnContext`・`build_turn_context`）、候補手の特徴量（`analyze_candidate`）、ROM スコア（`rom_score`）、脅威への応じ方（`ThreatMode`）。
- `rom_objective`: `SpecialtyObjective` として ROM スコアを返す。Specialty 共通骨組みの評価 I/F に従う。
- `rom_selector`: Progress Floor の内で ROM スコアが最大の手を選ぶ純粋関数。
- `rom_engine`: `Engine` を実装する。局面から共有文脈を1回作り、その合法手ごとに基準評価と特徴量を求める。
- `rom_telemetry`: 1手分の判断記録を JSON Lines（1行1手、`schema` は `rom_telemetry_v1`）で保存する。
- `rom_benchmark`: 同じ局面集合で基準 Engine（Pressure）と RomEngine（Disengagement）の指し手を選び、接触と殴り合い危険を比べる。

## 指標

| 指標      | 定義                                                        | 正規化            |
| ------- | --------------------------------------------------------- | -------------- |
| 接触      | 玉以外の自駒のうち敵の利きに入るもの + 敵駒のうち自分の利きに入るもの                      | 生の数            |
| 離脱の利得   | 指す前の接触数 - 指した後の接触数                                        | `/4` を [-1,1]  |
| 殴り合い危険  | 相互脅威（自駒と敵駒の脅威の小さい方）+ 反撃数 + 別地点の反撃の有無を `x/(x+3)`           | \[0,1)         |
| 逃走の質    | 1手目の安全な移動数 `min(1, n/4)` と、2手目の安全な経路の総数 `min(1, m/8)` の平均 | [0,1]          |
| 逃走の深さ   | 0（安全な1手目が無い）、1（1手目だけ）、2（2手目の安全な経路がある）                     | 0・1・2          |
| 追撃費用    | 1 - (敵の応手のうち動かした駒を攻撃する応手 + 安全な1手が無くなる応手) / (2 × 敵の応手数)    | [0,1]          |
| 別地点の反撃  | 捕獲でない敵の応手が新たに脅かす、動かした駒以外の自駒の最大価値                          | 生の値（駒の価値）      |
| 詰めろ     | 敵の応手のうち、王手の後に自玉の合法手が1手以下になるものがあるか                         | 真偽             |
| 一方的利益   | 取った価値 - max(露出価値, 別地点の反撃価値) - 接触の増加 - 詰めろの費用              | `/10` を [-1,1] |
| 行き止まり危険 | 脅かされた駒に安全な1手が無い（1.0）、または1手だけで2手目が無い（0.5）                  | 0・0.5・1        |

駒の価値は概算の整数です（歩1、香・桂3、銀5、金と成駒6、角8、馬9、飛10、龍12、玉0）。

**静的な近似（v0）**: 逃走の2手目と詰めろは、相手の応手を挟まない静的な計算です。詰めろは「王手の後に自玉の合法手が1手以下」という近似で、真の詰み探索ではありません。打ち歩詰めなどの細かい禁則も扱いません。

## ROM スコア

```
RomScore = 0.4 * DisengagementGain + 0.2 * EscapeQuality + 0.1 * PursuitCost
         + 0.5 * OneSidedGain - 0.5 * SlugfestRisk - 0.5 * DeadEndRisk
```

重みは `RomWeights` で設定します。既定値（0.4・0.2・0.1・0.5・0.5・0.5）は仮の値で、実測の調整は後続単位です。結果は [-1,1] に収めます。

## 脅威への応じ方

最初に当てはまったものを採ります。

1. SafeHit: 捕獲で、反撃も別地点の反撃も詰めろも無い。
2. BreakContact: 接触が2以上減る。
3. Shed: 反撃を伴う捕獲（または別地点の反撃・詰めろを伴う捕獲）。
4. Evade: 攻撃されていた駒が安全になる。
5. Slip: 攻撃されたままだが安全な1手が残る。
6. None: 上のどれでもない。

## Pure/Reference 参照実装

`rom_pure_reference` は、技法1つだけで指し手を選ぶ参照実装です。ROM の統合版の部品を使わず、Core の合法手と利き判定だけで計算します。同点は合法手の並びの早い方を選びます。

| 機械名                          | 値（大きいほど良い）              |
| ---------------------------- | ----------------------- |
| `pure_contact_avoidance_v1`  | -（指した後の接触数）             |
| `pure_disengagement_gain_v1` | 指す前の接触数 - 指した後の接触数      |
| `pure_escape_network_v1`     | 動かした駒の安全な次の移動数          |
| `pure_pursuit_cost_v1`       | 1 - 動かした駒を攻撃する応手の割合     |
| `pure_slugfest_avoidance_v1` | -（自駒を取る応手数 + 相互脅威の組数）   |
| `pure_safe_hit_v1`           | 取り返されない捕獲の駒の価値（それ以外は 0） |
| `pure_rom_selector_v1`       | Progress Floor の内でスコア最大 |

- 指す前の接触数はどの候補でも同じため、接触回避と離脱の利得は同じ手を選びます。本文の式（`ContactBefore - ContactAfter`）を変えず、値の意味の違いだけを残しました。
- 統合版を呼んで作る案は、突き合わせの意味が無くなるため退けました。

## ROM Escape HUD の表示データ

`rom_hud` は、接触の heatmap（脅かされた自駒と敵駒）、候補ごとの指標、動かした駒の逃走経路（安全かどうか付き）、選択規則が選ぶ候補を作り、テキストと JSON（`rom_hud_v1`）にします。基準評価は呼び出し側が渡します。GUI（#323）への接続は未接続です。`RomEngine` の探索結果に全候補を載せる案は、Core の `SearchResult` の変更が要るため退けました。

## 失敗の型（telemetry）

`turn_failure_tags` と `history_failure_tags` の結果を `failure_tags` に入れて保存します。

| 名前                  | 条件                               |
| ------------------- | -------------------------------- |
| `corner_trap`       | 行き止まり危険が 1                       |
| `false_distance`    | 接触を減らしたのに反撃が残る                   |
| `chase_subsidy`     | 捕獲なしで接触を減らし、追撃費用が 0.5 未満（仮 #395） |
| `missed_safe_hit`   | SafeHit の候補があるのに選ばない             |
| `coward_loop`       | 直近4手（仮 #395）が捕獲なしの退避             |
| `material_bleeding` | 直近3手（仮 #395）の一方的利益が負             |

特徴量には ImmediateEscapeCount（`immediate_escape_count`）も含めます。

## Progress Floor と基準評価

`RomEngine` は局面から共有文脈（合法手・指す前の接触）を1回作り、合法手ごとに指した後の局面を基準 Engine で探索して基準評価を求めます（符号を反転する）。終局の局面は詰みの評価値（`mate_cp`）にします。基準評価の最大から `epsilon_cp`（既定 100）以内の手だけを候補にし、その中で ROM スコアが最大の手を選びます。同点は合法手の並びの早い方を選びます。PURE_ESCAPE の設定は `pure_escape_config()` で、`epsilon_cp` を `mate_cp` の2倍にして Progress Floor を実質無効にします。

**v0 の制約**: 基準評価は1手先の子局面の探索による近似です。合法手の数だけ基準 Engine を呼ぶため、探索時間は合法手の数に比例します。

## Core 接続と telemetry

- `build_turn_context(Position)` は Core の Position から、合法手・指す前の接触・脅かされている自駒を1回で作ります。Objective（`RomObjective`）は候補ごとに呼ばれるため、今のところ局面単位の共有は行いません（`RomEngine` だけが共有します）。
- telemetry は `RomTelemetryRecord` を `telemetry_to_json_line`（1行の JSON）または `append_telemetry_line`（ファイルへ追記）で保存します。`RomEngine` は自動では書きません。呼び出し側が保存します。

## 比較の入口（Pressure 対 Disengagement）

`run_pressure_vs_disengagement` は、同じ局面集合で基準 Engine（Pressure）と RomEngine（Disengagement）の指し手を選び、指した後の接触数と殴り合い危険の平均、手の不一致数を返します。結論（どちらが良いか）は実測の後続単位で決めます。

## 試験

`tests/rom_test.cpp` は次を確かめます（284 件）。

- 相互の接触が数えられること。
- 反撃の無い捕獲が SafeHit になり、取った価値が一方的利益になること。
- 反撃で取り返される捕獲が損になり、Shed になること。
- 相互の飛車から逃げると接触が 2 減り、BreakContact になること。
- 3i の飛車が2手先まで逃げられること（逃走の深さ 2）。
- 別地点の金を狙われる捕獲が SafeHit にならず、一方的利益が 8 - 6 = 2 になること。
- 王手の後に逃げ場の無い応手（詰めろ）が検出され、SafeHit にならないこと。
- 共有文脈の計算が局面だけの計算と一致すること。
- 移動元が手番側の駒でない候補、自駒の上への移動を拒否すること。
- 一方的捕獲が取り返される捕獲より高く評価されること。
- 選択規則（Progress Floor・同点・空・不正値）。
- `RomEngine` が一方的捕獲を選び、同じ入力に同じ結果を返すこと。
- 全合法手（王手になる手を含む）で ROM スコアが [-1,1] に収まり、例外が出ないこと。
- telemetry が1行の JSON になり、追記で2行になること。
- 比較の入口が局面ごとの行と平均を返し、空の入力で 0 になること。
- 先後と盤面を反転した局面で、反転した同じ手（2i2e に対して 8a8e）を選ぶこと（#395）。
- Pure/Reference の manifest・決定性・選択規則の一致、HUD の heatmap・経路・選択・出力、失敗の型、行き止まり危険 1.0（#395）。
- 合法手が無い（詰み）局面で、基準 Engine の評価と探索ノード数をそのまま返すこと（#395）。

## 仕様不足（#395）

Issue #395 の本文に次の点の記載がないため、推測では決めていません。後続で仕様を決めてから実装します。

- 取消（キャンセル）: Issue の試験観点に「取消」がありますが、Core の `SearchLimits` に取消の項目がありません。取消の仕組みと振る舞いは未定義です（依存先: Core の探索制限の拡張）。
- 終局（合法手が無い局面）: Issue は終局の試験を求めますが、終局時の扱いは本文に無いため、v0 は基準 Engine へ委譲しています（暫定の挙動）。
- 一方的利益と互角の交換の閾値: 「一方的に取れる駒は取る」「互角の交換を避ける」の境界の数値が本文に無いため、重みと閾値は仮の値です（上の未解決事項の実測調整に含む）。
- 学習の有無: Issue の #498 は学習する場合の由来の分離を述べていますが、学習を行うかどうかは本文から決まりません。v0 は学習を行いません。
- 対局の評価: 「つめるやつ」との対局や Pressure 対 Disengagement の強さの比較は、対局 runner が main に無いため未実施です（依存先: 対局 runner）。

## 依存先（#395 の未実装部分）

- #217（Core の履歴付き局面）、#317（Pure/Reference の登録口）、#323（ROM Escape HUD）、Specialty / Engine の共通の登録口。これらが揃うまで、Registry・#317 の共通登録口・GUI への接続は行いません。
- Objective 側の局面単位の文脈共有は、Specialty 共通骨組みの評価 I/F の変更を伴うため、I/F の決定後に行います。

## 未解決事項（後続単位）

- Registry 登録: Specialty / Engine の共通の登録口がこのリポジトリに無いため、登録は後続単位（共有ファイルの変更を伴う）。
- Pure/Reference の登録（#317）: 参照実装と manifest は実装済み。共通の登録口が無いため未登録。
- ROM Escape HUD（#323）: 表示データと JSON は実装済み。GUI への描画は未接続。
- Core（#217）の履歴付き局面: 千日手・履歴の入口は #217 が open のため未接続。v0 は現局面のみを扱う。
- Objective 側の文脈共有: `RomObjective` は候補ごとに呼ばれる。局面単位の文脈を渡す I/F が要るため後続単位。
- 実測による調整: 重み（0.4・0.2・0.1・0.5・0.5・0.5）、許容差 `epsilon_cp`（100）、仮の値 `kBranchFull`（8）と `kMateThreatCost`（8）は仮の値。#395 の実測で決める。
- 真の詰み探索と相手の応手を挟んだ逃走網（静的近似の置き換え）。
