# 願いの大樹 v1（TunedTreeModel の複合パッケージ）

- 目的: #197 の「願いの大樹」を、既存の Pure Tree・出所別統計・更新器・探索戦略・Training Recipe の上に載る単位へ分解し、実装済みの範囲と未実装の依存先を示します。
- 状態: v1 設計（実装は部分。自己対局・候補生成・評価ゲート・配布物は未実装）
- 最終確認日: 2026-12-25
- 関連 Issue: #197（本体）、#12（Pure Tree）、#14（Training Recipe）、#217（履歴つき局面）、#428（学習の契機）、#498（既存基盤への接続）

## 要約

願いの大樹は、Kadoka 公式の TunedTreeModel（チューニング機構を持つ木モデル）の表示名です。推奨 `model_id` は `kadoka.shogi.negai_no_taiju` です。木の本体（Pure Tree 互換）と、出所別の統計・探索設定・チューニング状態を分けて持ちます。補助モデル（policy・value）が無くても動くように作り、後から段階的に強化します。

名称は次のとおり固定します。

- `PureTreeModel`: 純粋木構造モデル。[Pure Tree v1](PURE_TREE_V1.md) の形式です。
- `TreeTrainingBaseModel`: 学習・自己対局・探索ログ生成のための機械的なベースモデルです。公式対局モデルではありません。[更新器 v1](TREE_TRAINING_BASE_V1.md) を参照してください。
- `TunedTreeModel`: チューニング機構を持つアーキテクチャ名です。
- 願いの大樹: TunedTreeModel の公式表示名です。

## 設計原則

1. **PureTreeModel は基準線として変えない。** Pure Tree のノード統計に PUCT の事前確率、NN の評価値、チューニング状態を直接足しません。Pure と Tuned の境界を曖昧にしないためです。
2. **TreeTrainingBaseModel はデータ生成器である。** 空木から始められ、対局結果を出所別に加算し、加算の重複を防ぎます。強さの保証や公式の配布は行いません。
3. **願いの大樹は複合パッケージである。** 木本体と、チューニング状態や探索設定を分離します。
4. **データの出所を混ぜない。** 自己生成データと他者由来データを、統計の上で区別して保持します。リーグ全体で生成したデータを、各 AI の学習データに一律に混ぜることはしません。

## パッケージの構成（目標）

```text
NegaiNoTaiju package
├─ metadata.json            # 未実装（依存: #14 と #428）
├─ tree.dat                 # Pure Tree 互換の木本体（PURE_TREE_V1 の形式）
├─ source_stats.dat         # 出所別統計（出所別統計は木の sidecar として保持）
├─ search_config.json       # UCT / PUCT 等の探索設定（未実装）
├─ tuning_state.json        # optimizer・世代・試行履歴（未実装）
├─ training_recipe.json     # Training Recipe（#14）
├─ evaluation.json          # Champion 昇格の根拠（未実装）
└─ optional/
   ├─ policy.*              # 補助モデル（任意）
   └─ value.*               # 補助モデル（任意）
```

補助モデルが無い構成でも動くことを必須にします。

## 既存実装との対応

| 構成要素 | 実装 | 状態 |
| --- | --- | --- |
| 木本体・永続形式 | `tools/pure_tree`（[Pure Tree v1](PURE_TREE_V1.md)） | 実装済み |
| 出所別統計・二重加算防止 | `tools/tree_training`（[更新器 v1](TREE_TRAINING_BASE_V1.md)、[出所別統計の重み付き view v1](TREE_SOURCE_STATS_V1.md)） | 実装済み（自己対局との接続は未実装） |
| 探索戦略（UCT 参照・PUCT 拡張） | `tools/tree_strategy`（[探索戦略 v1](../../training/TREE_SEARCH_STRATEGY_V1.md)） | 実装済み（木の統計への接続は未確認） |
| 探索設定の optimizer | `tools/auto_tuning`（[Auto Tuning v1](../../training/AUTO_TUNING_STRATEGY_V1.md)） | 格子・乱数の基準実装のみ |
| Training Recipe | `tools/training_recipe`（#14） | 実装済み |
| Champion 昇格ゲート | `tools/kadoka_best/champion_gate.hpp` | 未接続 |

## 探索の方針（v1）

1. 木に既知の枝がある場合は、出所別統計を重み付けした値（[重み付き view](TREE_SOURCE_STATS_V1.md)）を候補の入力にします。
2. 選択の基準実装は UCT とします。PUCT は事前確率を使える場合に差し替える拡張とします。
3. 未知の局面は合法手を展開し、探索中に木へ追加できるようにします。
4. 葉の評価値は段階的に差し替えます（終局結果、木の経験値、ヒューリスティック、学習済み評価）。
5. 探索予算が尽きたら、根の訪問分布と評価値・信頼度をログへ出します。

## 自動チューニングとの関係

学習フェーズと探索設定のチューニングフェーズを、世代ごとに分けます。木の内容と探索設定を同時に変えると比較ができなくなるためです。

```text
Champion
  ↓ 自己対局・リーグ相手・選択したデータセット
TreeTrainingBaseModel
  ↓
Candidate
  ↓ 探索設定のチューニング（optimizer）
  ↓ 固定の評価セット
promote / reject
```

## Champion 昇格の方針

単一の相手に対する勝率だけでは昇格させません。評価セットは、現 Champion・過去の Champion 数世代・リーグ内の異方式 AI・固定の局面と対局を含めます。評価用のデータは学習用の役割から分けます。

## 仕様不足（#197）

次の項目は Issue 本文と既存の設計書から決められませんでした。推測で実装せず、確定まで実装を止めます。

1. **出所の種類。** #197 は `imported_model` を含み、#14 の Recipe 側の `source_weights` の名称は含みません。`TreeSource` の5種（self・league・external・human・imported_model）を正本とするか、Dataset Registry の generator 名に合わせるかを決める必要があります。
2. **重みの正本。** 出所の重みを探索設定（SearchConfig）に持つか、Training Recipe に持つかが未確定です。
3. **探索予算の profile・展開の閾値・経験値と学習済み評価値の混合式。** 数値も式も未定です。Issue は「初期値は設定化する」としています。
4. **未知局面の定義。** 「木に枝がない」の判定条件、および「unknown-position subset」の閾値が未定です。
5. **Champion 昇格の閾値。** Elo・Glicko 差の信頼区間、wall-clock・nodes・memory の上限、opponent-family 別の最低基準が未定です。
6. **固定評価セットの構成。** 局面・対局の数、選び方、評価用データの分離の手順が未定です。
7. **optimizer の範囲。** TPE 系を採用するか、random・grid の基準実装だけに留めるかが未定です。探索空間の範囲も未定です。
8. **ledger の保存と昇格の方式。** 加算履歴（ledger）の保存先と、Candidate 昇格の原子性（#498 の atomic 昇格）の実現方法が未定です。
9. **metadata.json の schema。** 使用 Dataset・Recipe・探索設定・optimizer・評価結果の項目名と版番号が未定です。
10. **Kadoka best ai との集約方式。** 「集約先になれるが、一律には逆流させない」の具体的な条件が未定です。
11. **探索ログの Dataset 登録。** 生成ログの形式と、Dataset Registry への書込み口（#428）が未定です。

## 未実装（依存先）

- 空の TreeTrainingBaseModel からの自己対局学習（依存: #217 の履歴つき局面、対局を生成する探索の接続）
- 木の統計を探索戦略へ接続すること（依存: 仕様不足の項目 1・2）
- 探索ログから Dataset Registry への登録（依存: #428、仕様不足の項目 11）
- Candidate パッケージ、`metadata.json`・`tuning_state.json`・`evaluation.json`（依存: #14、仕様不足の項目 5〜9）
- Champion・Candidate の評価ゲートの接続（依存: `champion_gate` の接続、仕様不足の項目 5・6）
- Model Hub への登録（依存: 上記すべて）

## 範囲外

- Pure Tree 形式の変更（[Pure Tree v1](PURE_TREE_V1.md) の範囲）
- 補助モデル（policy・value）の学習方法
- 公式表示の決定以外の UI の仕様

## 関連

- [Pure Tree v1 永続形式](PURE_TREE_V1.md)
- [TreeTrainingBaseModel 更新器 v1](TREE_TRAINING_BASE_V1.md)
- [出所別統計の重み付き view v1](TREE_SOURCE_STATS_V1.md)
- [探索戦略 v1](../../training/TREE_SEARCH_STRATEGY_V1.md)
- [Auto Tuning 戦略 v1](../../training/AUTO_TUNING_STRATEGY_V1.md)
- [Training Recipe v1](../../training/TRAINING_RECIPE_V1.md)
