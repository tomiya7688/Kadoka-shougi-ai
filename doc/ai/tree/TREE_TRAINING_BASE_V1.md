# TreeTrainingBaseModel v1 と願いの大樹の配布形式

- 目的: 空の木から自己対局で統計を作り、データ源別に保持し、願いの大樹の配布パッケージへ書き出す仕様を定めます。
- 状態: v1 実装（Issue #197 の完了条件 2・3・6 の範囲）
- 最終確認日: 2026-12-18

## 要約

`TreeTrainingBaseModel` は、空の Pure Tree から始めて、対局の指し手列を木の統計として取り込む学習用ベースモデルです。公式の強さを主張するものではなく、統計を作るデータ生成器です。

- 自己対局は、seed と設定から再現できます。着手は一様ランダムな合法手（方針 `uniform_legal_v1`）です。
- 取り込みは、データ源（self / league / external / human_kifu / imported_model）ごとに生の勝敗カウントを残します。合算して壊すことはしません。
- 同じ `dataset_id` と `game_id` の組は一度だけ取り込みます。
- 重みつきの見え方（view）は、生統計から作ります。Recipe ごとに重みを変えても、生統計は変わりません。
- 配布パッケージは、木（Pure Tree 形式）、データ源別統計、探索設定、チューニング状態、Recipe 参照、評価結果の欄をまとめます。

## 責務と非責務

責務:
- 空木から開始できる。
- 自己対局と、他のデータ源の対局（指し手列と結果）を取り込める。
- データ源（provenance）を保持して統計を更新する。
- seed と設定ハッシュを記録する。
- 保存した状態（木と統計）から復元して続きを取り込める。

非責務:
- 公式表示名の付与、Champion としての配布、GUI 向けの人格、「最強設定」の固定。
- 探索ログの Dataset Registry への出力（Issue #197 の「search log → Dataset Registry」は未実装）。
- 自動チューニングと評価セットによる昇格判定（未実装。後述）。

## 対局の取り込み

1. 指し手列を開始局面から合法手として検証する。非合法・形式不正な手は `invalid_argument` にし、木は変えない。
2. `dataset_id` と `game_id` の組が適用済みなら何もせず偽を返す。
3. 初回なら、局面ごとにノードを、手ごとに辺を作る。ノードには `position_identity`（SFEN）と `path_identity`（開始局面からの手順）を持たせる。
4. 通過した各ノードと各辺へ、その手番側の視点での勝敗（勝ち +1、負け -1、引き分け 0）を1回ずつ加える。辺の視点は、その辺を指す側の視点と同じです。

識別子は `n<番号>`（ノード）と `e<番号>`（辺）で、作成順に振ります。復元時も同じ形式を要求します。

## 自己対局

`generate_self_play_games` は `SelfPlayConfig`（seed・局数・手数上限・dataset_id・game_id 接頭辞）から対局列を作ります。

- 乱数は `std::mt19937_64` を使い、選択は `乱数 % 合法手数` で行います（標準分布の実装差を避けるため）。
- 手数上限に達した局は引き分けにします。手数上限の既定値は `kDefaultSelfPlayMaxPlies`（仮の値。Issue #197）です。
- 設定ハッシュは、設定と方針名の正準文字列の FNV-1a 64bit を16進で表したものです。

## データ源別統計（source別統計 v1）

- データ源は `self` / `league` / `external` / `human_kifu` / `imported_model` の5種です。
- 1つの木要素（ノードまたは辺）と1つのデータ源について、訪問・勝ち・負け・引き分けの生カウントを保持します。平均と分散はカウントから計算します。
- 重みつきの見え方は、データ源ごとの重み（0以上の有限値）で平均と分散を作ります。`visits` は重みをかけない生の合計です。
- 保存形式は `KADOKA_SOURCE_STATS 1` の行形式です。`APPLIED <dataset_id> <game_id>` と `STAT <要素> <データ源> <訪問> <勝ち> <負け> <引き分け>` を並べます。識別子は英数字と `_ : . -` に限ります。

未決定の点（#197 と #14 の矛盾）: データ源の一覧は #14 の `source_weights`（self / external / league / human）と一致しません。Recipe 側の対応づけは、#14 の文書で定めるまで、この文書の5種をそのまま使います。

## 配布パッケージ

`write_negai_package` は次のファイルを書きます。

| ファイル | 内容 |
| --- | --- |
| `metadata.json` | model_id（`kadoka.shogi.negai_no_taiju`）、方針名、設定ハッシュ、Recipe 参照、ノード数・辺数・取り込み局数、dataset 一覧、ファイル一覧 |
| `tree.dat` | 全データ源を合算した Pure Tree（`KADOKA_PURE_TREE 1`） |
| `source_stats.dat` | データ源別統計（上記の保存形式） |
| `search_config.json` | 探索の参照（UCT）と拡張（PUCT）の係数 |
| `tuning_state.json` | チューニング状態。自動チューニングは未実行のため `status` は `not_run` |
| `training_recipe.json` | Recipe の識別子、設定ハッシュ、使用した dataset 一覧 |
| `evaluation.json` | 評価結果。評価未実行のため `status` は `not_evaluated` と空の `results` |

`load_negai_model` は `tree.dat` と `source_stats.dat` から、保存した状態のモデルを復元します。木の統計は `source_stats.dat` が正本です。

## 未実装の項目

- 自動チューニング（optimizer の実行、Candidate の生成）と評価ゲートへの接続。既存の `tools/auto_tuning` と `tools/kadoka_best/champion_gate.hpp` は、この木へ接続していません。
- UCT と Tuned strategy の同条件比較の実行。
- 探索ログの出力と Dataset Registry への連携（#428 の学習契機と合わせて定めます）。
- Model Hub への登録。

これらは Issue #197 と #428 の完了条件で、次の作業で扱います。
