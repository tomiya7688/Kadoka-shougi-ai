# TreeTrainingBaseModel v1 と願いの大樹の配布形式

- 目的: 空の木から自己対局で統計を作り、データ源別に保持し、願いの大樹の配布パッケージへ書き出す仕様を定めます。
- 状態: v2 実装（Issue #197 と #428 の範囲。再探索つき同条件比較・学習サイクル（終局ごと・N局ごと）・学習前後の自動採用判定・Recipe 全体の配布・Model Hub 登録を含む。リアルタイム取り込みと固定評価セットは未実装）
- 最終確認日: 2026-12-18

## 要約

`TreeTrainingBaseModel` は、空の Pure Tree から始めて、対局の指し手列を木の統計として取り込む学習用ベースモデルです。公式の強さを主張するものではなく、統計を作るデータ生成器です。

- 自己対局は、seed と設定から再現できます。着手は一様ランダムな合法手（方針 `uniform_legal_v1`）です。
- 取り込みは、データ源（self / league / external / human_kifu / imported_model）ごとに生の勝敗カウントを残します。合算して壊すことはしません。
- 同じ `dataset_id` と `game_id` の組は一度だけ取り込みます。
- 重みつきの見え方（view）は、生統計から作ります。Recipe ごとに重みを変えても、生統計は変わりません。
- 配布パッケージは、木（Pure Tree 形式）、データ源別統計、探索設定、チューニング状態、Recipe 参照、評価結果をまとめます。
- 自動チューニングは、候補を作り、公式の設定と同条件で比べ、評価ゲートで promote / reject を決めます。
- 同条件比較（UCT と Tuned）は、1手ごとに再探索（選択・葉の評価・backup）を行います。
- 学習サイクルは、自己対局を終局ごと・N局ごとに取り込み、取り込むたびに学習前後を同じ条件で比べ、得点率が下限を超えた更新だけを採用します。
- 配布パッケージの `training_recipe.json` は Recipe 全体を持ち、使用 dataset が Recipe に無い木は配布できません。
- 探索ログ、Dataset Registry への接続、Model Hub への登録があります。

## 責務と非責務

責務:
- 空木から開始できる。
- 自己対局と、他のデータ源の対局（指し手列と結果）を取り込める。
- データ源（provenance）を保持して統計を更新する。
- seed と設定ハッシュを記録する。
- 保存した状態（木と統計）から復元して続きを取り込める。

非責務:
- 公式表示名の付与、Champion としての配布、GUI 向けの人格、「最強設定」の固定。
- リアルタイム（対局中の取り込み）の契機（#428 で後続。未実装）。
- 固定の評価セットと安全指標（#428 で定める。未実装。現在の比較は学習前の木との同条件比較だけ）。

## 対局の取り込み

1. 指し手列を開始局面から合法手として検証する。非合法・形式不正な手は `invalid_argument` にし、木は変えない。
2. `dataset_id` と `game_id` の組が適用済みなら何もせず偽を返す。
3. 初回なら、局面ごとにノードを、手ごとに辺を作る。ノードには `position_identity`（SFEN）と `path_identity`（開始局面からの手順）を持たせる。
4. 通過した各ノードと各辺へ、その手番側の視点での勝敗（勝ち +1、負け -1、引き分け 0）を1回ずつ加える。辺の視点は、その辺を指す側の視点と同じです。

識別子は `n<番号>`（ノード）と `e<番号>`（辺）で、作成順に振ります。復元時も同じ形式を要求します。

## 自己対局

`generate_self_play_games` は `SelfPlayConfig`（seed・局数・手数上限・dataset_id・game_id 接頭辞）から対局列を作ります。

- 乱数は `std::mt19937_64` を使い、選択は `乱数 % 合法手数` で行います（標準分布の実装差を避けるため）。
- 手数上限に達した局は引き分けにします。手数上限の既定値は `kDefaultSelfPlayMaxPlies`（256。仮の値。Issue #197）です。
- 着手方針 `uniform_legal_v1` は仮の方針です（Issue #197）。探索木の統計で着手する方針は、同条件比較の方式（後述）で別に扱います。
- 設定ハッシュは、設定と方針名の正準文字列の FNV-1a 64bit を16進で表したものです。

## データ源別統計（source別統計 v1）

- データ源は `self` / `league` / `external` / `human_kifu` / `imported_model` の5種です。
- 1つの木要素（ノードまたは辺）と1つのデータ源について、訪問・勝ち・負け・引き分けの生カウントを保持します。平均と分散はカウントから計算します。
- 重みつきの見え方は、データ源ごとの重み（0以上の有限値）で平均と分散を作ります。`visits` は重みをかけない生の合計です。
- 保存形式は `KADOKA_SOURCE_STATS 1` の行形式です。`APPLIED <dataset_id> <game_id>` と `STAT <要素> <データ源> <訪問> <勝ち> <負け> <引き分け>` を並べます。識別子は英数字と `_ : . -` に限ります。

データ源の一覧の決定（#197 と #14 の矛盾）:

- 決定: 木の統計は #197 の5種（self / league / external / human_kifu / imported_model）を使います。Recipe（#14）の `source_weights` には `imported_model` を足し、5種を同じ重みで表せるようにしました。
- 対応: #14 の `human` は、木の `human_kifu`（人間棋譜）と同じ区分です。Recipe の既存のキー名は保ちます。
- 退けた案: (a) #14 の4種のまま、imported_model を external に合算する案。他モデル由来の統計を外部棋譜と区別できなくなるため退けました。(b) #14 の4種に合わせて human_kifu を捨てる案。人間棋譜と他モデルの区別を失うため退けました。
- 旧 Recipe（`imported_model` を持たない JSON）は、その重みを0として読みます。

## 同条件比較（UCT と Tuned）

`compare_tree_models` は、2つの木と2つの探索方式（`UctStrategy` と `PuctStrategy`）を、同じ開始局面と先後入れ替えの組で対局させ、第1側の勝敗を数えます。`compare_tree_sides` は同じ木を両側に使う形です。

- 開始局面は seed から、無作為手 `kCompareOpeningPlies`（4。仮の値: #197）で作ります。同じ組の2局は同じ開始局面を使い、先後を入れ替えます。
- 各手は、手番側の木で再探索して決めます。合法手ごとの初期統計は子辺の重みつき統計（`child_views`）から作り、事前確率は一様です（方策の事前確率は未実装）。
- 再探索は `simulations` 回（既定 `kDefaultCompareSimulations` = 16。仮の値: #197）行います。各回は、探索方式の `select_child` で子を選び、葉の価値を求めて `backup` で統計を更新します。最後は訪問の多い子を選びます（同点は添字の小さい方）。`simulations` が0なら、初期統計で `select_child` の結果を使います。
- 葉の価値は、終局なら確定結果（勝ち +1、負け -1、引き分け 0）、未終局なら手番側の木の子辺の訪問重みつき平均を反転した値です。訪問が無い葉は 0 とします（仮の値: #197）。learned value と heuristic は未実装です。
- 手数上限（既定 256。仮の値: #197）に達した局、または合法手が無い局は引き分けです。
- 同じ条件（seed・組の数・手数上限・再探索回数・重み）なら、勝敗は同じになります。木は変えません。

## 学習サイクル（#428）

`run_learning_cycle` は、自己対局を契機ごとに取り込み、学習前後を同じ条件で比べて採用を決めます。

1. 自己対局を seed から生成します（局数 `games`、手数上限、dataset_id、game_id 接頭辞）。
2. 契機で区間に分けます。`PerGame` は1局ごと、`EveryNGames` は N 局ごとです（端数は最後の1イベント）。
3. 区間ごとに、採用中の木の複製へ区間の局を取り込み（候補）、採用中の木と同じ探索方式・重み・比較条件で比べます。候補を第1側、採用中の木を第2側にします。
4. 得点率が下限（`min_score_rate`。既定 0.5。仮の値: #428）を超えた時だけ候補を採用します。それ以外は棄却し、採用中の木を変えません。
5. 時間上限（`max_wall_clock_ms`。既定 600000 ミリ秒。仮の値: #428）は、イベントの境界で判定します。超えたら残りを打ち切り、`stop_reason` を `time_budget_exhausted` にします。
6. 記録（`LearningCycleReport`）は、学習前後の木の識別子（`model_identity`）、自己対局の設定ハッシュ、dataset 一覧、局数（採用・棄却）、イベントごとの勝敗・得点率・採用の有無、停止理由です。`learning_cycle_to_json` で JSON にします。

- 採用は「改善」だけです（#428）。得点率が下限ちょうどの同点は棄却します。
- 時間上限を超えた時の結果は、利用の時間で決まるため再現しません。それ以外は、同じ計画なら同じ記録と同じ木になります。
- 測定の結果は次の「実測」の節に書きます。

### 実測（#428 の3サイクル）

実測は `negai_learning_cycles`（`tools/tree_training/cli`）で行います。空の木から始め、1サイクルごとに採用後の木を次の学習前の木にします。比較は PUCT（係数 1.0）と全データ源の重み、組数 8、再探索 16 回、手数上限 256 です（すべて仮の値: #197 と #428）。

| 契機 | サイクル | 局数 | 採用イベント | 棄却 | 平均得点率 | 勝 / 負 / 分 |
| --- | --- | --- | --- | --- | --- | --- |
| 終局ごと | 1 | 32 | 0 / 32 | 32 | 0.500000 | 192 / 192 / 128 |
| 終局ごと | 2 | 32 | 0 / 32 | 32 | 0.500000 | 160 / 160 / 192 |
| 終局ごと | 3 | 32 | 0 / 32 | 32 | 0.500000 | 96 / 96 / 320 |
| N=8局ごと | 1 | 32 | 0 / 4 | 32 | 0.500000 | 24 / 24 / 16 |
| N=8局ごと | 2 | 32 | 0 / 4 | 32 | 0.500000 | 20 / 20 / 24 |
| N=8局ごと | 3 | 32 | 0 / 4 | 32 | 0.500000 | 12 / 12 / 40 |

- 結果: 2方式とも3サイクルで、採用は0件です。全イベントの得点率は 0.5（同点）で、採用の条件（下限を超える）を満たしませんでした。採用中の木は空のまま（識別子 `fnv1a64:b1c948f94c5ea125` が全サイクルで同じ）です。改善は確認できていません。勝ったとは記録しません。
- 採用の判定は同点を棄却する厳密な規則です。同点を採用する規則（下限以上）で走らせた前回の実行でも、全イベントが 0.5 でした。
- 原因の診断（仮説）: 比較の開始局面（無作為4手）は、学習した木に含まれないことが多く、学習の効果が手の選択に出にくい状態です。開始局面を0手（平手）にして1サイクル（16局、組4）を診断したところ、15イベントは 0.5、1イベントは 0.25 で、採用は0件でした。学習量（32局）と比較の条件の両方が不足している可能性がありますが、この実測では切り分けていません。
- 次の作業（未実施）: 比較局面を学習データの分布に合わせる方法、学習局数の増加、得点率の信頼区間、固定の評価セットを #428 で決めます。
- 実行条件: 終局ごとは `negai_learning_cycles --cycles 3 --games 32 --pairs 8 --simulations 16 --max-plies 256 --seed 1`、N局ごとは同じ条件に `--every 8` を付けました。1サイクルは約4分です。
- 配布物: 採用が0件のため、配布パッケージの木は空です。`training_recipe.json` が Recipe 全体（使用 dataset・重み・設定）を持つことだけを確かめました。

## 探索ログ

`build_search_log_entry` は局面ごとに、根の訪問分布、訪問で重みつけた根の価値、確信度（最多訪問手の訪問割合）、停止理由を作ります。

- 停止理由: `budget_exhausted`（訪問合計が予算以上）、`tree_exhausted`（予算に届かず木の子が尽きた）、`no_children`（木に子が無い）。
- 出力: `write_search_logs` は1局面1行の JSON Lines（形式 `kadoka.search_log` 版1）で書きます。`collect_search_logs` は対局の指し手列から局面を集めます。

## Dataset Registry・Recipe との接続

- `register_search_log_dataset` は、探索ログの由来を Dataset Registry に登録します。生成元は `kadoka.shogi.negai_no_taiju`、source_type は `self_play`（Registry が許す種類のうち自己対局由来）、role は training です。ハッシュは64桁の SHA-256 を使います（Registry の規則）。
- `check_recipe_dataset_references` は、Recipe の全 dataset 参照が Registry に登録されているかを検査します。未登録なら dataset_id を含む invalid_argument にします。

## 自動チューニングと評価ゲート

`run_tree_autotune`（`tools/tree_autotune`）は次の順で行います。

1. 探索空間: PUCT の探索係数（0.1〜3.0、30分割）、league と external の重み（0〜1、10分割）。UCT の係数は参照として固定し、チューニングしません。self の重みは1、human_kifu と imported_model は0に固定します。
2. 候補: `RandomSearchStrategy`（seed から再現可能）で生成します。
3. 目的値: 候補の Tuned（PUCT）と公式の設定を同条件比較し、候補側の得点率を使います。
4. 最良: `select_best`（同点は候補の添字が小さい方）。
5. 評価ゲート: `evaluate_champion_gate`（`kadoka_shogi_champion_gate`）に、最良候補と公式の対局結果を入れます。得点率と rating 差（得点率から作る Elo 換算、基準 1500）で判定します。

- 仮の閾値（同じ行に #197）: 得点率の下限 0.5、rating 差の下限 0、最少局数は比較の局数（2 × 組数）。閾値は実測後に定めます。
- 安全指標: 未定義のため、欠落を不合格にしません（`require_safety_metrics = false`。#428 の評価セットで定めます）。
- 候補と公式は別の model_id（`kadoka.shogi.negai_no_taiju.candidate` と `kadoka.shogi.negai_no_taiju`）にします。ゲートが同一の識別子を拒否するためです。
- 結果: `tuning_state.json`（最適化器・seed・候補・試行履歴・最良・昇格の有無）と `gate_decision_json` を、配布パッケージの `NegaiPackageSpec`（`tuning_state_json` と `evaluation_json`）へ書けます。指定が無ければ従来どおり「未実行」「未評価」です。
- 昇格の書き換え（原子的な差し替え）は、#498 の方針に従い呼び出し側が行います。

## Model Hub 登録

`register_negai_package` は、配布パッケージの `tree.dat` の SHA-256 を内容の基準にして、Model Hub の manifest を登録します。model_type は `tuned_tree`、artifact_format は `kadoka.negai_package`（版1）、source_kind は `bundled`、license は `Apache-2.0` です。同じ版の重複登録は拒否されます。

## 配布パッケージ

`write_negai_package` は次のファイルを書きます。

| ファイル | 内容 |
| --- | --- |
| `metadata.json` | model_id（`kadoka.shogi.negai_no_taiju`）、方針名、設定ハッシュ、Recipe 参照、ノード数・辺数・取り込み局数、dataset 一覧、ファイル一覧 |
| `tree.dat` | 全データ源を合算した Pure Tree（`KADOKA_PURE_TREE 1`） |
| `source_stats.dat` | データ源別統計（上記の保存形式） |
| `search_config.json` | 探索の参照（UCT）と拡張（PUCT）の係数 |
| `tuning_state.json` | チューニング状態。自動チューニングは未実行のため `status` は `not_run` |
| `training_recipe.json` | Recipe 全体（使用 dataset と revision、source_weights、設定、config_hash、世代）。`make_negai_recipe_json` で作った JSON をそのまま保存する（#197） |
| `evaluation.json` | 評価結果。評価未実行のため `status` は `not_evaluated` と空の `results` |

`load_negai_model` は `tree.dat` と `source_stats.dat` から、保存した状態のモデルを復元します。木の統計は `source_stats.dat` が正本です。

- `recipe_json` は必須です。空・不正な Recipe は `invalid_argument` にします。
- 木が学習に使った dataset（`dataset_ids`）が、Recipe の `datasets` に無ければ `invalid_argument` にします。これにより、配布物の Dataset を Recipe から追跡できます。
- 同じ Dataset Pool を別のモデルが参照しても、Recipe は各モデルで独立します（`source_weights` と設定は共有しません）。

## 設計の決定（1行ずつ。退けた案を併記）

- 採用は得点率が下限を超えた時だけ（同点は棄却）。退けた案: 同点も採用（下限以上）。#428 は改善した更新だけを採用するため。
- 学習前後の比較は、候補と採用中の木を並べて同じ探索方式・重みで比べる。退けた案: 学習後の木だけを UCT と比べる。学習の効果を直接測るため。
- 葉の評価は木の経験価値（訪問重みつき平均）を使う。退けた案: learned value（未学習のため）。決定は仮の値（#197）。
- 最終の選択は訪問の多い子（同点は添字が小さい方）。退けた案: 方式の `select_child` を再度使う。方式によらず同じ規則にするため。
- 時間上限はイベントの境界で判定する。退けた案: 1局の途中で中断する。途中で止めると候補の学習が不完全になるため。
- 配布物の training_recipe.json は Recipe 全体を持つ。退けた案: 参照（ID とハッシュ）だけ。再現には設定と重みが要るため（D-52）。
- 木の human_kifu と Recipe の human の対応、imported_model の追加は既存の決定どおり（上の「データ源の一覧の決定」）。

## 未実装の項目

- リアルタイム（対局中の取り込み）の契機（#428。後続）。
- 固定の評価セットと安全指標、ホールドアウトでの過学習検査（#428）。現在の評価は、学習前の木との同条件比較です。
- 葉の評価（learned value と heuristic）。現在は木の経験価値だけです（#197）。
- 閾値の実測による確定（#197・#428）。現在の閾値は仮の値です。


