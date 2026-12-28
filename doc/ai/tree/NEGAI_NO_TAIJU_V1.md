# 願いの大樹 v1（学習・調整・評価・配布）

- 目的: 願いの大樹の学習ループ、出所別統計の view、調整、昇格、配布の仕様を定めます。
- 状態: v1 仕様（ライブラリと試験を実装済み。Runtime・学習契機との接続は未実装）
- 最終確認日: 2026-12-28
- 関連 Issue: #197（依存: #14、#217、#428）

## 要約

空の木から自己対局で学習し、探索設定だけを自動調整して、固定評価セットで昇格を判定します。配布物から使用データ、Recipe、探索設定、optimizer、評価結果を追跡できます。木の形式は [Pure Tree v1](PURE_TREE_V1.md) のままです。加算の規則は [更新器 v1](TREE_TRAINING_BASE_V1.md) を参照してください。

## 対象読者と使い方

C++ 開発者向けです。CMake の `kadoka_shogi_negai_no_taiju` をリンクします。

```text
TreeTrainingBaseModel champion;                 // 空の木
champion.self_play(game, 100, "self_v1", {});   // 学習フェーズ
TreeTrainingBaseModel candidate = autotune(game, champion, grid, "grid", state, 16, tuning_openings);
Evaluation e = evaluate_candidate(game, champion, candidate, suite, recipe);
write_package(dir, {"1", candidate, state, recipe, evaluation_to_json(e)});
promote_package(dir, champion_dir, e.decision);
register_package(registry, champion_dir, license);
```

## 構成と API

| 役割 | 場所 |
| --- | --- |
| TreeTrainingBaseModel、探索、checkpoint、ログ出力 | `tools/tree_training`（`base_model.hpp`） |
| 将棋の規則接続（合法手・詰み・千日手） | `tools/tree_training`（`shogi_tree_game.hpp`） |
| 調整、評価、配布、登録 | `tools/tree_autotune`（`negai.hpp`） |

ゲーム規則は `TreeGame` で渡します。着手は Pure Tree が受け付ける USI の形の文字列です。

TreeTrainingBaseModel の責務は、対局の生成、リーグ・外部・棋譜の取込（`ingest`）、探索ログの出力、checkpoint と再開です。公式の表示名、配布、GUI 向けの人格は持ちません。

## source 別統計形式 v1

- 正本は Pure Tree の出所別統計（訪問・勝・敗・評価値の和）です。出所は self・league・external・human・imported_model の5種です。#197 の `human_kifu` は `human` に対応させます。
- 引分は訪問から勝敗を引いて求めます。分散に使う評価値の二乗和と、加算済みの `(game_id, dataset_id)` は `source_stats.dat`（JSON、`kadoka.tree.source_stats` 版1）に持ちます。Pure Tree の形式を変えないためです。
- `weighted_view` は重みを掛けた view を作ります。生の統計は変えません。
- 重みの正本は SearchConfig です。Recipe の重みは `weights_from_recipe` で写し、Recipe にない imported_model は0にします。二重管理を避けるためです。

## 探索

- UCT（参照）と PUCT（事前確率の hook がある場合の拡張）を [探索戦略](../../training/TREE_SEARCH_STRATEGY_V1.md) で切り替えます。
- 蓄積した辺の view を子の初期統計にします。葉は終局値、木の実測値、評価 hook の順で差し替えられ、`value_mix` で混合します。Policy・Value がなくても動作します。
- 同点は seed で混ぜた候補順の先頭です。同じ入力と seed は同じ結果になります。
- ログは根の訪問分布・価値・confidence（最多訪問の割合）・停止理由・seed・設定 hash です。`export_search_logs` は JSONL を書き、Dataset Registry に `self_play` として登録します。

## Auto Tuning と昇格

- 学習フェーズ（木を更新）と調整フェーズ（設定を更新）を分けます。`autotune` は木を変えません。
- 調整対象は exploration、simulations、expansion_threshold、value_mix、resign_threshold、sample_plies、`weight_<出所>` です。optimizer は [既存の interface](../../training/AUTO_TUNING_STRATEGY_V1.md) の grid・random を使います。
- 目的値は元の設定との先後ペアの得点率です。調整用と評価用の開始手順は呼び出し側が分けます。
- 昇格は `champion_gate` を使います。得点率0.5以上、Elo 差の95%信頼下限、節数と最大節数（メモリの代理）、相手系統別（過去 Champion を含む）、未知局面をすべて満たす必要があります。
- wall-clock は `PlayStats` に記録しますが、判定には使いません。機械の負荷で結果が変わるためです。
- 評価用データセットが Recipe や学習履歴に含まれる場合は拒否します。
- 閾値（対局数40、Elo下限0、系統別の低下0.05、資源比1.2）は仮の値です（#197。実測後に定義）。

## 配布物

`metadata.json`（model_id `kadoka.shogi.negai_no_taiju`、各ファイルの SHA-256）、`tree.dat`、`source_stats.dat`、`search_config.json`、`tuning_state.json`、`training_recipe.json`、`evaluation.json` です。補助モデル（optional）は v1 では同梱しません。改変されたファイルは読込で拒否します。昇格は改名で行い、旧 Champion は `.prev-番号` に残します。

共有の Dataset Pool からは `records_for_recipe` で Recipe が指定したデータだけを取り込みます。

## 退けた案

- Pure Tree の形式に二乗和を追加する案は、v1 形式を壊すため退けました。
- 調整と学習を同時に行う案は、世代を比較できないため退けました。
- 独自の昇格判定を作る案は、既存の `champion_gate` と重複するため退けました。

## 未接続（依存先）

- #428: 学習契機（終局ごと・N局ごと）からこのループを呼ぶ処理。
- #217: Runtime・USI から履歴つきで願いの大樹を指させる Engine 接続。
- #14: 公式 Recipe の固定値（利用するデータセットと重み）。
- 他方式 AI との対局は `MoveChooser` の口に接続します。
