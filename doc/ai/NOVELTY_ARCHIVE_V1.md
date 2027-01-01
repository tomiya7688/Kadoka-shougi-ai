# Novelty Archive v1

- 状態: v1 実装（新規性の計算・採否・容量・閾値調整）。Quality-Diversity archive、挙動記述子の定義、強AI再評価への接続は未実装です
- 最終確認日: 2026-12-23
- 関連: [Issue #250](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/250)、[Priority Sampler v1](RELABEL_PRIORITY_SAMPLER_V1.md)、[Multi-engine Relabeling v1](MULTI_ENGINE_RELABELING_V1.md)、[リーグ多様性メトリクス](../specifications/LEAGUE_DIVERSITY_METRICS.md)

## 要約

Novelty Archive は、勝率と独立に「これまでと違う戦い方」をする個体を探索元として保存する純粋 C++ の部品です。個体の挙動を次元の揃った実数の列（挙動記述子）で表し、近傍との平均距離を新規性とします。新規性が閾値以上の個体を保存し、容量が上限に達したら最も新規性の低い個体と比べて高い場合だけ差し替えます。

保存された個体は探索元であり、教師ラベルには直接使いません。勝率は記録にだけ残し、採否には使いません。閾値は直近の採用率と目標採用率の差から調整します。

実装は `kadoka::exploration`（`tools/novelty_archive/`）にあり、CMake の `kadoka_shogi_novelty_archive` と `kadoka_novelty_archive_test` で登録されています。

## 目的と非目標

勝率だけを追うと、既知の戦型の周りに個体が集まります。Novelty Search の考え方で、目的関数（勝率）と別の基準（挙動の新しさ）を持つ個体を残し、後段のデータ生成や再評価の候補にします。

非目標は次の通りです。

- 勝率の高い個体を選ぶこと（Rating Store と Hall of Fame の役割）
- 保存個体へ教師ラベルを付けること（強AIによる再評価は別の設計）
- 挙動記述子の具体的な定義（ゲームごとの指標は Quality-Diversity の設計で決める）
- 保存形式・dataset への書き出し（dataset registry の形式が決まってから接続する）

## 入力

`NoveltyCandidate` は個体IDと挙動記述子と勝率を持ちます。

| フィールド | 規則 |
| --- | --- |
| `id` | 空は不可。保存済みのIDと重複する場合は拒否 |
| `behavior.values` | 1次元以上。全て有限な値。保存済みと集団の個体と次元数を揃える |
| `win_rate` | 0以上1以下。記録にのみ使い、採否には使わない |

同じ世代の他個体は `population` として渡します。参照には含めますが、保存はしません。

## 新規性の計算

新規性は、候補と参照個体のユークリッド距離のうち近い順に `neighbor_count` 件の平均です。参照は保存済み個体と集団の個体です。参照数が `neighbor_count` より少なければ、全件の平均を使います。参照が空なら新規性は0です。

## 採否と容量

1. 保存済みが空なら、初回の個体として採用します（既知の挙動が無いため）。
2. 保存済みがあるなら、新規性が `admission_threshold` 以上の場合に採用します。
3. 容量 `capacity` に余裕があれば追加します。上限に達している場合は、保存時の新規性が最も低い既存個体と比べ、候補の新規性が高い時だけ差し替えます。同点なら保存順で先の個体を差し替えます。

差し替えた個体のIDは `AdmissionDecision.replaced_id` で返します。

## 閾値調整

`tune_threshold()` は、前回の調整以降の提示数と採用数から採用率を求め、次の閾値を決めます。

```text
threshold = admission_threshold + adjustment_step × (採用数 ÷ 提示数 − target_admission_rate)
threshold は min_threshold 以上 max_threshold 以下に収める
```

採用率が目標より高ければ閾値は上がり、低ければ下がります。提示が0件なら閾値は変えません。調整後は提示数と採用数を0に戻します。これは直近の結果による調整であり、機械学習は使いません。

## 既定値と根拠

| 設定 | 既定値 | 根拠 |
| --- | --- | --- |
| `neighbor_count` | 15 | 一般的な出発値。平均が少数の個体に偏らないよう選び、集団の大きさに応じて実験で調整する |
| `admission_threshold` | 0.25 | 挙動記述子を各次元0から1へ正規化する前提での出発値。ゲームごとの記述子で実験により調整する |
| `min_threshold` / `max_threshold` | 0 / 1 | 閾値調整の範囲。正規化済みの記述子を前提にする |
| `target_admission_rate` | 0.1 | 提示の一割程度を新しい探索元として残す目標。出発値として選び、結果で調整する |
| `adjustment_step` | 0.05 | 採用率の誤差1につき閾値を動かす量。閾値が一度に大きく動かないよう小さく選ぶ |
| `capacity` | 256 | 保存個体の上限。探索元の数と再評価の予算に応じて設定で変える（出発値） |

既定値は設定で変えられます。挙動記述子の定義が決まった後に、実験の結果で調整します。

## 不変条件

- 保存個体の `exploration_only` は常に `true` です。この個体を教師ラベルへ直接使いません。
- 教師ラベルへの直接利用の判定は `allows_direct_teacher_label()` に集約します。`exploration_only` が `true` の個体は拒否されます。
- 保存直後の `relabel_status` は `pending` です。強AIによる再評価を経るまで `relabeled` にしません。
- 勝率は `win_rate` に記録するだけで、採否と差し替えには使いません。

## 未実装（依存先）

| 項目 | 依存先 |
| --- | --- |
| Quality-Diversity archive（Novelty archive と分離して持つ） | [#236](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/236) |
| 挙動記述子の具体的な定義（ゲーム別の指標） | #236 の behavior descriptor 候補 |
| 保存個体の強AI再評価（relabel の接続と `relabeled` への更新） | [Multi-engine Relabeling v1](MULTI_ENGINE_RELABELING_V1.md)、[#212](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/212) |
| 保存個体からの branch rollout と novelty score の局面データへの付与 | [#228](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/228) |
| dataset への書き出しと保存形式 | dataset registry の探索元の形式 |

## 仕様不足（#250）

Issue #250 の本文だけでは、次の点が決まりません。推測で実装せず、未決定として残します。

| 不足している点 | 内容 | 決めるべき場所 |
| --- | --- | --- |
| 挙動記述子の数値化 | 「新しい局面分布・戦型・リスク傾向」を、どの指標で次元の揃った実数にするかが本文にない | #236 の behavior descriptor 候補 |
| Novelty archive と QD archive の境界 | 分離とは書かれているが、QD 側のセル分割と Novelty 側の容量・閾値の関係が未定義 | #236 |
| 保存する単位 | 「dataset generator として保存する」の対象が個体か局面か未定義 | dataset registry の探索元の形式 |
| 強AI再評価の対象と予算 | 保存個体のどれを何件、どの予算で再評価するかが未定義 | Multi-engine Relabeling v1、#212 |
| 強AI再評価後の扱い | 再評価後の教師利用の条件（例: 勝率や評価差の閾値）が未定義 | Multi-engine Relabeling v1 |

この節の項目が決まるまで、既定値と不変条件（`exploration_only` の固定、`pending` からの遷移なし）だけを実装の基準にします。

## テスト

`tests/kadoka_novelty_archive_test.cpp` は次を検証します。

- 近傍平均、参照が空の場合、不正な入力（近傍数0、非有限値、次元違い）の拒否
- 勝率が高くても既存と同じ挙動は採用されず、勝率が低くても新しい挙動は採用されること
- 空アーカイブの初回採用、重複IDの拒否、集団の個体が保存されないこと、不変条件
- 容量上限での差し替え（最も低い新規性の個体だけが差し替わる）
- 閾値調整の上昇・下降・下限、提示0件、採用数が提示数を超える入力の拒否
