# 名前なし手法単体AI（Reference AI）の個別設計

- 状態: 現行
- 最終確認日: 2026-12-26

## 要約

Issue #474〜#489 の16件は、標準手法（Beam Search、EXP3 など）を比較の基準として単独で動かす名前なしAIです。この文書は、各 AI の目的・着手と学習の設計・比較と完了条件を、Issue 本文から転記して一覧にします。各 AI の欠落リストは、実装の担当が作る前に書いて、主担当が承認欄に日付を書きます。承認されるまで実装しません。

親の台帳は [名前なし手法単体AIの構築キュー](PURE_TECHNIQUE_AI_QUEUE.md) です。全体の規則は [AI構築キュー](AI_BUILD_QUEUE.md) に従います。

## 対象一覧

| Issue                                                             | 識別子                         | 名前（提案）                         | 承認   |
| ----------------------------------------------------------------- | --------------------------- | ------------------------------ | ---- |
| [#474](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/474) | `pure_beam_search`          | Tomiya beam search AI          | 未承認  |
| [#475](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/475) | `pure_flat_monte_carlo`     | Tomiya flat monte carlo AI     | 未承認  |
| [#476](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/476) | `pure_decision_tree`        | Tomiya decision tree AI        | 未承認  |
| [#477](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/477) | `pure_random_forest`        | Tomiya random forest AI        | 未承認  |
| [#478](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/478) | `pure_gradient_boosting`    | Tomiya gradient boosting AI    | 未承認  |
| [#479](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/479) | `pure_svm`                  | Tomiya svm AI                  | 未承認  |
| [#480](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/480) | `pure_knn`                  | Tomiya knn AI                  | 未承認  |
| [#481](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/481) | `pure_naive_bayes`          | Tomiya naive bayes AI          | 未承認  |
| [#482](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/482) | `pure_best_first_search`    | Tomiya best first search AI    | 承認済み |
| [#483](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/483) | `pure_ssstar`               | Tomiya ssstar AI               | 未承認  |
| [#484](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/484) | `pure_simulated_annealing`  | Tomiya simulated annealing AI  | 未承認  |
| [#485](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/485) | `pure_tabu_search`          | Tomiya tabu search AI          | 承認済み |
| [#486](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/486) | `pure_cma_es`               | Tomiya cma es AI               | 承認済み |
| [#487](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/487) | `pure_cross_entropy_method` | Tomiya cross entropy method AI | 未承認  |
| [#488](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/488) | `pure_thompson_sampling`    | Tomiya thompson sampling AI    | 承認済み |
| [#489](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/489) | `pure_exp3`                 | Tomiya exp3 AI                 | 未承認  |

## 共通の入出力・既定値・依存先（#473）

- 状態: #473 の欠落を埋める追記です。出典は Issue #474〜#489 の本文（「実装仕様 v1」「共通実装契約」「純粋手法の実装境界 v3」）、Issue #498 の「実装詳細 v3」、既存コードの `engine/include/kadoka/engine.hpp` です。
- 入力（探索）: `SearchRequest` の局面 `position`、履歴 `history`（履歴を使う個体は `history_aware()` を true にします）、`SearchLimits` の `time_limit`・`node_limit`・`depth_limit`。乱数 seed と固定の評価器は個体の設定として持ちます。
- 出力: `SearchResult` の `best_move`（合法手）、`score_cp`（手番側の視点）、`nodes`（消費量）、`depth`、`info`（停止理由と設定の説明）。この形は Issue #474〜#489 の「出力は合法手・評価・消費量・停止理由」に対応します（#473）。
- 中断と fallback: 時間・ノード上限・中断旗のいずれかで止まったときは、評価済みの最良の合法手を返します。評価が1つも終わらないときは合法手の先頭を返します（#473）。
- 既定値: 各個体の既定値は暫定 preset です。値は設定の `search_config_hash` に入るため、変えると個体 ID が変わります（#473）。既定値の根拠（計算量の見積もり、先行研究、予算との対応）は Issue に書かれていないため、各節の「仕様不足」に書きます。
- 学習型の入力: 固定の特徴 schema、学習データ、対局中に固定する checkpoint です。学習データは自己生成と外部棋譜を分け、対局単位で train と heldout に分けます（Issue #474〜#489 の着手・学習設計）。特徴 schema の項目を定義しているのは #486 だけです（`pure_cma_es.features.v1`）。
- 依存先: Core（`generate_legal_moves`、`Position::after_move`、`adjudicate_terminal_position`、`adjudicate_repetition`、`engine/include/kadoka/`）、登録（`kadoka::best::ParticipantRegistry`、`tools/kadoka_best`）、対局（`kadoka::league::create_schedule`、`tools/ai_league`、`runtime::run_headless_match`）、比較対象の静的評価器（`kadoka::alpha_beta::MaterialEvaluator`、`tools/alpha_beta`）。
- 仕様不足（共通）: 学習データの供給元（外部棋譜の具体名、自己生成の方策）は Issue に無く、未決です。特徴 schema の正本も個体ごとに未定義です（#473）。
- 注記: 欠落リストに「Issue に節が無い」と書いた #483・#487・#489 は、Issue 本文に「設計」「検証」の節があります。欠落は見出しの違いではなく、内容の不足です（#473）。


## 共通評価枠（#473）

- 状態: #473 の共通評価枠の設計です。依存元は #474〜#489 の16個体と、第6次・第7次の43候補の節です。決定木 #476 も依存元として挙がっています。#553 は本文書と Issue #473 本文に記載が無いため、依存関係は未確認です（Issue #553 の確認が必要）。
- 要約: 名前なし個体の比較は、同じ評価器・同じ予算・同じ対局条件で行います。標準評価器と SearchRequest は既存の部品を使い、横断の統計と本番リーグ登録は未実装です。

| 項目 | 内容 | 状態 |
| --- | --- | --- |
| 標準評価器 | `kadoka::alpha_beta::MaterialEvaluator`（`tools/alpha_beta/include/kadoka/alpha_beta/alpha_beta_search.hpp`）。固定し、学習型や乱数の評価器は基準にしません（#475、#482 の決定） | 実装済み（既存部品） |
| 入出力の型 | `SearchRequest` と `SearchResult`（`engine/include/kadoka/engine.hpp`、#217） | 実装済み（既存部品） |
| 基準（baseline） | 同じ評価器の αβ（深さ2）（#482 の決定）。#488 は同じ評価器の一様ランダム rollout（#488 の決定） | #482 と #488 は試験あり。他は未実施 |
| 予算 | 同一時間（1手の時間上限）と同一ノード数の2種類で比較します。1手 20 ms は仮の値（#473）（#488 の実験条件を流用） | 仮の値（#473） |
| 対局条件 | 先手の全30初手×先後入れ替えの60局を既定とします。60局は仮の値（#473）（#482 の試験形式を流用） | 仮の値（#473） |
| 記録項目 | 勝率、悪手率、p95 着手時間、メモリ、手法固有の探索数または予測誤差、固定 seed の再現性、合法性違反数（0が条件） | 個体ごとに一部実施 |
| 横断の統計比較 | 16個体の表を一括で出すドライバ。#488 の実験ドライバはリポジトリ外で未 commit のため再現できません | 未実装（依存: #473 本体のドライバ） |
| 本番リーグ登録 | `tools/ai_league` の本番個体一覧への登録（#475 の後続） | 未実装（依存: #473 本体） |
| 千日手の対局ログ検証 | 連続王手の反則が実対局で出るかの確認（#475 の後続） | 未実装（依存: #473 本体の対局統計） |
| 決定木 #476 などの依存 | この枠の完了を前提に比較する個体（#476 を含む） | 未確認（#553 は記載なし） |

- 仕様不足: 同一ノード数の具体的な値、統計の有意差の判定方法、2種類の予算のどちらを主結果にするかは未決です（#473）。

## pure_beam_search（#474）

### 目的

#473 の標準手法比較枠。Beam Search自体の性能を検証し、キャラクター名は付けない。関連 #210。

### 着手・学習設計（Issue 本文の転記）

各深さで評価上位B局面のみ保持し、相手層は相手側評価で選別。根の候補別に探索を保持しminimax backup。幅Bと深さを予算内で調整。
終局・合法性は共通Core。探索中断時は最後に評価完了した合法手を返す。学習型は対局中checkpoint固定、自己生成・外部棋譜を分離し、対局単位でtrain/heldoutを分割する。探索専用方式は学習不要。

### 比較・完了条件（Issue 本文の転記）

同一特徴・データ・時間予算の標準評価器および同系統baselineと比較し、勝率、悪手率、p95着手時間、メモリ、手法固有の探索数または予測誤差を記録。固定seed再現、合法手違反ゼロ、Registry ID pure_beam_search、リーグ登録・対局試験を完了条件とする。既存の同等個体が判明した場合は統合し重複登録しない。

### 欠落リスト（担当が実装前に書く）

- なし（主担当の決定: 名前なし純粋手法AIは、その手法だけを純粋に使う。手法以外の着手・学習設計や比較・完了条件を Issue に追記する必要はない。比較は #473 の共通枠に従う）

### 入力・出力・既定値・依存先（#473）

- 入力: 局面と履歴（共通）。学習型にする場合は固定特徴と checkpoint が加わります。Issue は「相手層は相手側評価で選別」と書くため、評価器が必要です。
- 出力: `SearchResult`（共通）。各深さの幅 B で残した候補の根手ごとの評価と、展開・評価の数を `nodes` と `info` に入れます。
- 既定値と理由: Issue #474「実装仕様 v1」の `width=16`、`max_depth=4` は暫定 preset です。根拠は Issue に無いため、仕様不足です（#474）。
- 依存先: Core（`SearchRequest` #217 の adapter）、評価器（Issue は「標準評価器と同一」とするだけで、具体名は無い）、Registry。
- 仕様不足: 評価器の具体名、幅 16 と深さ 4 の根拠、探索専用か学習型かの確定（Issue の一般文は「学習型は…」と両方を書く）（#474）。
- 参考（#498 の内部契約）: 幅制限は近似のため、枝刈りされた応手を無視した値を確定 minimax として扱いません。各根手の部分木に未展開数と approx flag を持ち、全幅時のみ参照 minimax と一致させます（#474、#498。承認前は実装しません）。


### 承認

- 承認日: 未承認

## pure_flat_monte_carlo（#475）

### 目的

#473 の標準手法比較枠。Flat Monte Carlo自体の性能を検証し、キャラクター名は付けない。関連 #210。

### 着手・学習設計（Issue 本文の転記）

合法根手に均等試行を割り当て、固定rollout方策で終局または上限まで進め、平均結果最大の手を選ぶ。木の再利用なし。
終局・合法性は共通Core。探索中断時は最後に評価完了した合法手を返す。学習型は対局中checkpoint固定、自己生成・外部棋譜を分離し、対局単位でtrain/heldoutを分割する。探索専用方式は学習不要。

### 比較・完了条件（Issue 本文の転記）

同一特徴・データ・時間予算の標準評価器および同系統baselineと比較し、勝率、悪手率、p95着手時間、メモリ、手法固有の探索数または予測誤差を記録。固定seed再現、合法手違反ゼロ、Registry ID pure_flat_monte_carlo、リーグ登録・対局試験を完了条件とする。既存の同等個体が判明した場合は統合し重複登録しない。

### 欠落リスト（担当が実装前に書く）

- なし（主担当の決定: 名前なし純粋手法AIは、その手法だけを純粋に使う。手法以外の着手・学習設計や比較・完了条件を Issue に追記する必要はない。比較は #473 の共通枠に従う）

### 確定した型名・登録先（実装結果、#475）

- Core 型: `kadoka::shogi::Engine`、`SearchRequest`、`SearchLimits`（time_limit・node_limit）、`SearchResult`。合法手・終局・千日手は `generate_legal_moves`、`adjudicate_terminal_position`、`adjudicate_repetition` だけを使い、独自の合法手生成と千日手判定を作らない。
- 純粋アルゴリズム（Core 型に依存する探索本体）: `tools/pure_flat_monte_carlo/include/kadoka/flat_monte_carlo/flat_monte_carlo.hpp` と `tools/pure_flat_monte_carlo/src/flat_monte_carlo.cpp`（名前空間 `kadoka::shogi::flat_monte_carlo`）。`run_flat_monte_carlo` が根手ごとの内訳（試行回数・報酬合計・静的 fallback 値）と停止理由を返す。
- Core adapter: `FlatMonteCarloEngine`（`kadoka::shogi::Engine` を継承し、`name()` は `pure_flat_monte_carlo`）。`request_cancel` / `clear_cancel` / `cancel_requested` は #485・#488 と同じ形。
- Registry: `make_flat_monte_carlo_participant` と `register_flat_monte_carlo_participant`、`run_flat_monte_carlo_league`（`tools/pure_flat_monte_carlo/include/kadoka/flat_monte_carlo/flat_monte_carlo_league.hpp`）。種別は `classical`、層は `raw`、`family` と `model_id` は `pure_flat_monte_carlo`。`search_config_hash` は seed・trials・rollout_cap・score_scale_cp・方策・配分・評価器・千日手方式から作る。
- CMake: ライブラリ `kadoka_shogi_pure_flat_monte_carlo`（探索）、`kadoka_shogi_pure_flat_monte_carlo_league`（Registry 登録と対局ハーネス）。テスト `pure_flat_monte_carlo_test`（探索の単体試験）と `pure_flat_monte_carlo_match_test`（Registry・リーグ対局・固定 seed の再現・αβ 基準との対局）。
- 既存の同等個体: 本リポジトリに Flat Monte Carlo の実装は無かったため、統合は無い（#475）。

### 実装の決定（#475）

- 配分: 試行 t を根手 t mod n へ割り当てる round-robin。完了した試行の回数は手ごとに 1 以内の差になる（単体試験で確認）。
- 報酬: 勝ちは根視点 +1、負けは -1、引分は 0。打ち切り（`rollout_cap` 手到達）は固定の静的評価値を [-1,1] へ写した値（`score_scale_cp` で割って丸める）。符号は単体試験で確認する。
- 方策: 合法手の一様ランダム（seed 付きの乱数列を棄却サンプリングで一様化し、処理系依存の分布を使わない）。
- 選択: 完了した評価の平均が最大の手。未試行の手は静的 fallback 値で比べる。同点は合法手列の先頭。開始時点で静的評価が最大の手を fallback として確保する。
- 停止: 試行ごと、および rollout の各手の前に中断旗と時間上限を確かめる。中断された rollout の結果は捨て、`info` に `stop=cancel` または `stop=time_limit` を書く。
- 決定性: 乱数は呼び出しごとに seed から作り直すため、同じ局面・予算・seed では同じ手と内訳になる（単体試験で確認）。
- 静的評価: 固定の駒価値（`kadoka::alpha_beta::MaterialEvaluator`）を使う。学習・乱数の評価器は使わない。
- 千日手: 履歴つき探索（`history_aware() == true`）。rollout は実対局の履歴に rollout 中の局面を足し、13 局面以上のとき `adjudicate_repetition` を呼ぶ（同一局面 4 回が前提）。
- 中断の戻り値: 試行が無ければ開始時の fallback、あれば完了した評価の平均最大の合法手。

### 暫定 preset と後続（#475）

- 暫定 preset: `trials=256`、`rollout_cap=128`、`score_scale_cp=1000`、`seed=1`。いずれも `search_config_hash` に入り、変えると個体 ID が変わる。値の見直しは比較の結果を見てから行う（#475）。
- 統計比較（未実施）: 勝率、悪手率、p95 着手時間、メモリ、探索数の記録は、#473 の共通比較枠で同一予算・同一評価器の baseline と合わせて行う。本節の実装は対局ハーネスと試験までであり、この統計は含まない（後続: #473、#475）。
- 本番リーグへの組み込み（未実施）: `ai_league` の本番個体一覧への登録は #473 の共通枠の作業とする（後続: #473）。
- 千日手の対局ログ検証: 連続王手の反則が実対局で出る場合の確認は、対局試験の統計と合わせて行う（後続: #473）。

### 入力・出力・既定値・依存先（#473）

- 入力: 局面、履歴（rollout に実対局の履歴を足します）、seed、`trials`、`rollout_cap`、`score_scale_cp`、時間上限と中断旗（#475）。
- 出力: `SearchResult` の `best_move`。`info` に根手ごとの試行回数、報酬合計、静的 fallback 値、停止理由（`stop=cancel` または `stop=time_limit`）を入れます（#475）。
- 既定値と理由: Issue #475「実装仕様 v1」の `trials=256`、`rollout_cap=128` は暫定 preset です。根拠は Issue に無く、仕様不足です（#475）。`score_scale_cp=1000` と `seed=1` は Issue に無く、実装時の決定です（#475）。
- 依存先: Core（合法手・終局・千日手の判定）、静的評価 `kadoka::alpha_beta::MaterialEvaluator`（fallback と打ち切り値。Issue は評価器の具体名を書いていません。#475 の実装で決めました）、乱数（棄却サンプリングで一様化）。
- 仕様不足: 打ち切り値に使う静的評価器の根拠、`trials` と `rollout_cap` の根拠（#475）。


### 承認

- 承認日: 未承認

## pure_decision_tree（#476）

### 目的

#473 の標準手法比較枠。決定木自体の性能を検証し、キャラクター名は付けない。関連 #205。

### 着手・学習設計（Issue 本文の転記）

盤面・持駒・手番の固定特徴から勝敗期待値を回帰木で学習し、合法後継を評価。深さ・葉最小件数を検証データで選ぶ。
終局・合法性は共通Core。探索中断時は最後に評価完了した合法手を返す。学習型は対局中checkpoint固定、自己生成・外部棋譜を分離し、対局単位でtrain/heldoutを分割する。探索専用方式は学習不要。

### 比較・完了条件（Issue 本文の転記）

同一特徴・データ・時間予算の標準評価器および同系統baselineと比較し、勝率、悪手率、p95着手時間、メモリ、手法固有の探索数または予測誤差を記録。固定seed再現、合法手違反ゼロ、Registry ID pure_decision_tree、リーグ登録・対局試験を完了条件とする。既存の同等個体が判明した場合は統合し重複登録しない。

### 欠落リスト（担当が実装前に書く）

- なし（主担当の決定: 名前なし純粋手法AIは、その手法だけを純粋に使う。手法以外の着手・学習設計や比較・完了条件を Issue に追記する必要はない。比較は #473 の共通枠に従う）

### 入力・出力・既定値・依存先（#473）

- 入力: 盤面・持駒・手番の固定特徴（Issue #476「着手・学習設計」）。特徴ベクトル X と、目的変数 y（手番視点、[-1,1]）を使います（Issue #476「実装仕様 v1」）。
- 出力: 後継ごとの予測値の符号を反転した値で後継を比べ、終局の後継を優先します（Issue #476 v1）。`SearchResult` の `score_cp` は手番側の視点です。
- 既定値と理由: `max_depth=8`、`min_samples_leaf=32`（Issue #476 v1）。根拠は Issue に無く、仕様不足です。着手・学習設計は深さと葉の最小件数を検証データで選ぶと書くため、この値は初期値です（#476）。
- 依存先: 学習データ（供給元は未指定）、train と heldout の対局単位の分割（共通）、Core、Registry。
- 仕様不足: 特徴項目の一覧、目的変数 y の作り方（終局の結果をどう割り当てるか）、学習データの供給元（#476）。


### 承認

- 承認日: 未承認

## pure_random_forest（#477）

### 目的

#473 の標準手法比較枠。Random Forest自体の性能を検証し、キャラクター名は付けない。関連 #205。

### 着手・学習設計（Issue 本文の転記）

bootstrap標本と特徴部分抽出で回帰木を学習し、平均valueで合法後継を選ぶ。単木と同じ特徴・データで比較。
終局・合法性は共通Core。探索中断時は最後に評価完了した合法手を返す。学習型は対局中checkpoint固定、自己生成・外部棋譜を分離し、対局単位でtrain/heldoutを分割する。探索専用方式は学習不要。

### 比較・完了条件（Issue 本文の転記）

同一特徴・データ・時間予算の標準評価器および同系統baselineと比較し、勝率、悪手率、p95着手時間、メモリ、手法固有の探索数または予測誤差を記録。固定seed再現、合法手違反ゼロ、Registry ID pure_random_forest、リーグ登録・対局試験を完了条件とする。既存の同等個体が判明した場合は統合し重複登録しない。

### 欠落リスト（担当が実装前に書く）

- なし（主担当の決定: 名前なし純粋手法AIは、その手法だけを純粋に使う。手法以外の着手・学習設計や比較・完了条件を Issue に追記する必要はない。比較は #473 の共通枠に従う）

### 入力・出力・既定値・依存先（#473）

- 入力: #476 と同じ固定特徴。bootstrap 標本は対局単位で作ります。各分割で使う特徴は部分抽出します（Issue #477 v1）。
- 出力: 木の予測値の平均を、手番視点の value として後継の選択に使います。分散は診断だけに使います（Issue #477 v1）。
- 既定値と理由: `trees=64`、`max_depth=8`、各分割で `sqrt(d)` 個の特徴（Issue #477 v1）。根拠は Issue に無く、仕様不足です。
- 依存先: #476 の単木（同じ特徴とデータで比較する、Issue #477「着手・学習設計」）、木配列の連結保存（Issue #477 v1）、乱数 seed（木ごとに固定、Issue #477 v3 の境界）、Core、Registry。
- 仕様不足: 木の数 64 と深さ 8 の根拠、OOB 評価の使い道（補助評価とだけ書かれ、採否は未定）（#477）。


### 承認

- 承認日: 未承認

## pure_gradient_boosting（#478）

### 目的

#473 の標準手法比較枠。Gradient Boosting自体の性能を検証し、キャラクター名は付けない。関連 #227。

### 着手・学習設計（Issue 本文の転記）

固定特徴のvalue残差を逐次木で学習し、加算予測で合法後継を選ぶ。早期停止と木数を管理。LightGBM等はpreset。
終局・合法性は共通Core。探索中断時は最後に評価完了した合法手を返す。学習型は対局中checkpoint固定、自己生成・外部棋譜を分離し、対局単位でtrain/heldoutを分割する。探索専用方式は学習不要。

### 比較・完了条件（Issue 本文の転記）

同一特徴・データ・時間予算の標準評価器および同系統baselineと比較し、勝率、悪手率、p95着手時間、メモリ、手法固有の探索数または予測誤差を記録。固定seed再現、合法手違反ゼロ、Registry ID pure_gradient_boosting、リーグ登録・対局試験を完了条件とする。既存の同等個体が判明した場合は統合し重複登録しない。

### 欠落リスト（担当が実装前に書く）

- なし（主担当の決定: 名前なし純粋手法AIは、その手法だけを純粋に使う。手法以外の着手・学習設計や比較・完了条件を Issue に追記する必要はない。比較は #473 の共通枠に従う）

### 入力・出力・既定値・依存先（#473）

- 入力: 固定特徴（schema を固定します）、訓練データ、heldout（早期停止に使います）（Issue #478 v1）。
- 出力: `base + η × Σ tree` の加算予測を、手番視点の value として後継の選択に使います。学習順序と shrinkage を artifact に保存します（Issue #478 v3 の境界）。
- 既定値と理由: 初期値は訓練データの y の平均、残差に深さ 3 の木を順次 fit、`learning_rate=0.05`、`rounds=100`（Issue #478 v1）。根拠は Issue に無く、仕様不足です。早期停止の基準と patience も未指定です（#478）。
- 依存先: 特徴 schema、外部ライブラリ（LightGBM は採用時の preset。採用の条件は未決）、Core、Registry。
- 仕様不足: 早期停止の基準と patience、LightGBM を採用する条件、既定値の根拠（#478）。


### 承認

- 承認日: 未承認

## pure_svm（#479）

### 目的

#473 の標準手法比較枠。SVM自体の性能を検証し、キャラクター名は付けない。関連 #205。

### 着手・学習設計（Issue 本文の転記）

固定盤面特徴で勝敗分類またはSVRを学習。手番視点を統一し合法後継を評価。線形・kernelはpreset、推論コストも測る。
終局・合法性は共通Core。探索中断時は最後に評価完了した合法手を返す。学習型は対局中checkpoint固定、自己生成・外部棋譜を分離し、対局単位でtrain/heldoutを分割する。探索専用方式は学習不要。

### 比較・完了条件（Issue 本文の転記）

同一特徴・データ・時間予算の標準評価器および同系統baselineと比較し、勝率、悪手率、p95着手時間、メモリ、手法固有の探索数または予測誤差を記録。固定seed再現、合法手違反ゼロ、Registry ID pure_svm、リーグ登録・対局試験を完了条件とする。既存の同等個体が判明した場合は統合し重複登録しない。

### 欠落リスト（担当が実装前に書く）

- なし（主担当の決定: 名前なし純粋手法AIは、その手法だけを純粋に使う。手法以外の着手・学習設計や比較・完了条件を Issue に追記する必要はない。比較は #473 の共通枠に従う）

### 入力・出力・既定値・依存先（#473）

- 入力: 固定盤面特徴。標準化の統計量（平均と標準偏差）は訓練データだけで求めます（Issue #479 v1）。
- 出力: 後継の負の value で後継を選びます（Issue #479 v1）。モデルは mean、std、係数、bias、または support vectors を保存します。
- 既定値と理由: 線形 SVR の `C=1`、`epsilon=0.1`（Issue #479 v1）。RBF kernel は別 preset とし、既定値は未指定です。根拠は Issue に無く、仕様不足です。
- 依存先: 特徴の標準化（訓練データのみ）、係数と support vectors の保存形式、Core、Registry。
- 仕様不足: 勝敗の分類と SVR のどちらを正本にするか（Issue は「または」）、`C` と `epsilon` の根拠、RBF の kernel 係数の既定値（#479）。


### 承認

- 承認日: 未承認

## pure_knn（#480）

### 目的

#473 の標準手法比較枠。k近傍法自体の性能を検証し、キャラクター名は付けない。関連 #268。

### 着手・学習設計（Issue 本文の転記）

固定特徴距離で訓練局面の近傍を検索し、距離重み付き結果平均で合法後継を評価。未知局面のfallbackを定義。
終局・合法性は共通Core。探索中断時は最後に評価完了した合法手を返す。学習型は対局中checkpoint固定、自己生成・外部棋譜を分離し、対局単位でtrain/heldoutを分割する。探索専用方式は学習不要。

### 比較・完了条件（Issue 本文の転記）

同一特徴・データ・時間予算の標準評価器および同系統baselineと比較し、勝率、悪手率、p95着手時間、メモリ、手法固有の探索数または予測誤差を記録。固定seed再現、合法手違反ゼロ、Registry ID pure_knn、リーグ登録・対局試験を完了条件とする。既存の同等個体が判明した場合は統合し重複登録しない。

### 欠落リスト（担当が実装前に書く）

- なし（主担当の決定: 名前なし純粋手法AIは、その手法だけを純粋に使う。手法以外の着手・学習設計や比較・完了条件を Issue に追記する必要はない。比較は #473 の共通枠に従う）

### 入力・出力・既定値・依存先（#473）

- 入力: 標準化した訓練局面の特徴と、探索する局面の同じ標準化済みの特徴。対局 ID を持ち、同じ対局の局面が近傍に入らないようにします（Issue #480 v1）。
- 出力: 近傍の結果を距離で重み付けした平均を、後継の value に使います。
- 既定値と理由: `k=16`、L2 距離、重み `1/(d+1e-6)`、完全一致は一致した群の平均（Issue #480 v1）。根拠は Issue に無く、仕様不足です。初期版は brute force で、ANN は後段です。
- 空の index の扱い: 静的評価で置き換えます（Issue #480 v1）。静的評価器の具体名は未指定です。
- 依存先: 訓練データの index、Core、Registry。
- 仕様不足: `k=16` の根拠、未知局面を判定する距離の上限、静的評価器の具体名（#480）。


### 承認

- 承認日: 未承認

## pure_naive_bayes（#481）

### 目的

#473 の標準手法比較枠。Naive Bayes自体の性能を検証し、キャラクター名は付けない。関連 #205。

### 着手・学習設計（Issue 本文の転記）

離散化盤面特徴の条件付き頻度を平滑化し勝敗事後確率を計算。合法後継を評価し、特徴独立仮定の限界を測る。
終局・合法性は共通Core。探索中断時は最後に評価完了した合法手を返す。学習型は対局中checkpoint固定、自己生成・外部棋譜を分離し、対局単位でtrain/heldoutを分割する。探索専用方式は学習不要。

### 比較・完了条件（Issue 本文の転記）

同一特徴・データ・時間予算の標準評価器および同系統baselineと比較し、勝率、悪手率、p95着手時間、メモリ、手法固有の探索数または予測誤差を記録。固定seed再現、合法手違反ゼロ、Registry ID pure_naive_bayes、リーグ登録・対局試験を完了条件とする。既存の同等個体が判明した場合は統合し重複登録しない。

### 欠落リスト（担当が実装前に書く）

- なし（主担当の決定: 名前なし純粋手法AIは、その手法だけを純粋に使う。手法以外の着手・学習設計や比較・完了条件を Issue に追記する必要はない。比較は #473 の共通枠に従う）

### 入力・出力・既定値・依存先（#473）

- 入力: 訓練データで離散化した盤面特徴。未知の bin を用意します（Issue #481 v1）。
- 出力: 勝、引分、負のクラス別の対数事後を logsumexp で正規化し、`value = P(win) - P(loss)` を後継の value に使います（Issue #481 v1）。
- 既定値と理由: クラス別頻度の Laplace 平滑化 `α=1`（Issue #481 v1）。根拠は Issue に無く、仕様不足です。
- 依存先: 訓練データ、Core、Registry。
- 仕様不足: 離散化の方法と bin 数、特徴の項目、平滑化の値 `α=1` の根拠（#481）。


### 承認

- 承認日: 未承認

## pure_best_first_search（#482）

### 目的

#473 標準・独立手法の比較個体。名前なし。既存同等設計が判明すれば統合する。

### 着手・学習設計（Issue 本文の転記）

根手ごとに優先キューを持ち、最も有望な未展開葉を展開する。相手層は min、自分層は max で祖先へ backup する。未展開葉は静的評価で、探索済みの根値で選ぶ。
共通Coreの合法手・終局・履歴を使う。評価器は対照群と固定し、相手の協力を前提としない。時間上限で最後の合法候補を返す。乱数seed・予算・設定を記録する。学習型は対局中に固定 checkpoint を使う。

### 比較・完了条件（Issue 本文の転記）

同一時間・評価器・データ条件で標準探索または最適化 baseline と比較し、勝率、悪手率、計算量、p95時間、再現性、手法固有の収束を記録する。合法性違反ゼロ、Registry ID pure_best_first_search、対局試験を完了条件とする。

### 実装の要約

- 純粋アルゴリズム: `tools/pure_best_first_search/include/kadoka/pure_best_first/best_first_search.hpp`（ゲーム非依存。根の手ごとの木、優先キュー、min/max 伝播、version による stale 破棄）
- Core adapter と Engine 派生: `tools/pure_best_first_search/include/kadoka/pure_best_first/core_engine.hpp` と `tools/pure_best_first_search/src/core_engine.cpp`（Core の合法手・after_move・終局・千日手・SearchRequest の履歴を使う。評価は固定の MaterialEvaluator）
- テスト: `tests/pure_best_first_search_test.cpp`（合成木）、`tests/pure_best_first_core_test.cpp`（Core 局面と Registry）、`tests/pure_best_first_match_test.cpp`（固定条件の2局と αβ 基準との消費量比較）
- 千日手判定: 経路末尾の局面の同一性 hash（盤面・持ち駒・手番）を履歴で前もって数え、4回未満の子では履歴全体の判定を省く差分判定（`incremental_repetition`、既定 true）。false で従来どおり子ごとに履歴全体で判定する
- 既定値: 深さ上限 4、展開回数 2000 は暫定の preset（#482 の比較で見直す）

### 欠落リスト（担当が実装前に書く）

Issue #482 の本文（設計・検証・実装仕様 v1・共通実装契約・純粋手法の実装境界 v3）を読んだ結果です。承認後に、実装の状態を書き換えました。

| 行   | 欠落の内容                                                             | 出典                       | 状態                                                                                                                                           |
| --- | ----------------------------------------------------------------- | ------------------------ | -------------------------------------------------------------------------------------------------------------------------------------------- |
| 1   | 根候補ごとの優先キューと、best path 上の評価不確実性による葉の選択（深さ上限4）                     | Issue #482「設計」「実装仕様 v1」  | 実装済み。best path の葉を優先し、取れない時は優先キュー（深さ・作成順）から取る。不確実性は未展開の深さで代用（#482）                                                                           |
| 2   | 展開後の min/max backup（相手層 min、自分層 max）と、version による stale entry の破棄 | Issue #482「実装仕様 v1」      | 実装済み                                                                                                                                         |
| 3   | 全展開時の minimax 一致テスト                                               | Issue #482「実装仕様 v1」      | 実装済み（深さ1から4で一致を確認）                                                                                                                           |
| 4   | 共通Core（SearchRequest #217 の adapter）の利用。独自の合法手生成の禁止               | Issue #482「共通実装契約」       | 実装済み（合法手は `generate_legal_moves`、遷移は `after_move`）                                                                                           |
| 5   | 終局・千日手・連続王手は Core 判定を優先し、根視点と手番視点の符号反転を単体試験する                     | Issue #482「共通実装契約」       | 一部。終局と千日手は Core 判定。符号反転は単体試験済み。連続王手の反則側（先手・後手）は、循環の4回目を作る手を避けることを直接試験済み                                                                      |
| 6   | hard deadline と cancel を各展開の前後で確認し、開始時に合法 fallback を確保する          | Issue #482「共通実装契約」       | 一部。各展開の前に確認し、根の子を開始時に作る。推論を持たないため推論の前後は対象外                                                                                                   |
| 7   | 固定 node 予算での再現性、乱数 seed・予算・設定・モデルと特徴 schema・設定 version の記録        | Issue #482「設計」「共通実装契約」   | 一部。固定予算で再現。乱数を使わないため seed は none と記録。設定は info と Registry の設定 hash に記録。モデルと特徴 schema は対象外（学習型でない）                                             |
| 8   | priority queue の評価順序と同点順序の固定、展開済みと未展開の状態の区別                       | Issue #482「純粋手法の実装境界 v3」 | 実装済み（深さ・作成順で固定。展開済みは expanded、展開不可は closed で区別）                                                                                              |
| 9   | 完了条件の自動テスト（合法性、終局、予算中断、決定性、手法固有 fixture）と対局ログ                     | Issue #482「共通実装契約」       | 実装済み。自動テストに加え、全局の全手（手数・指した側・USI・消費量・時間・悪手判定）と各局の結果をタブ区切りで保存し、読み戻して手数が一致することを試験する                                                             |
| 10  | 同一時間・評価器・データ条件での baseline 比較と、勝率・悪手率・計算量・p95時間・再現性の記録             | Issue #482「検証」           | 実装済み。先手の初手×先後で局数を増やし、同一ノード数と同一時間の2種類で、同じ評価器の αβ 基準と勝率・悪手率・1手の消費量・p95 時間を比べる（結果は下記「比較の測定値」）                                                   |
| 11  | Registry の登録先と、リーグ登録の対象                                           | 既存コードの確認                 | 決定済み（下記「登録先」）。永続文書は、既存の方法（保存形式 kadoka.participant_registry.v1 の serialize_registry）で書き出し・復元を試験済み。リポジトリ内に、他の AI の参加者を並べた永続の Registry 文書は存在しない |

### 比較の測定値（10行目、5行目の性能）

測定は Release ビルド、`tests/pure_best_first_match_test.cpp`（環境変数 `KADOKA_PURE_BEST_FIRST_OPENING_STRIDE=1`）で、先手の全30初手×先後入れ替えの60局を2種類の比較で行いました。基準は同じ評価器（MaterialEvaluator）の αβ（深さ2）です。暫定の preset は #482 で見直します。

- 同一ノード数: 1手あたり、Best-First は展開 120 回、αβ はノード上限 120。
- 同一時間: 1手あたり 10 ミリ秒（Best-First は展開上限 2000 も併用、αβ は深さ2）。
- 勝敗: 24手の上限で終局しない局は、駒の価値の差が 100 以上の側の勝ち、未満は引き分け。勝率は引き分けを 0.5 勝とします。
- 悪手: 親局面の αβ（深さ2）の最善より、選んだ手の αβ（深さ1）の評価が 300 以上悪い手。

| 比較    | 側          | 勝   | 引分  | 勝率    | 悪手率    | 1手の消費量     | p95 時間（ミリ秒） |
| ----- | ---------- | --- | --- | ----- | ------ | ---------- | ----------- |
| 同一ノード | Best-First | 30  | 30  | 0.750 | 0.0014 | 120.0（展開）  | 345.8       |
| 同一ノード | αβ 基準      | 0   | 30  | 0.250 | 0.2478 | 115.6（ノード） | 2.52        |
| 同一時間  | Best-First | 1   | 58  | 0.500 | 0.0043 | 32.1（展開）   | 10.3        |
| 同一時間  | αβ 基準      | 1   | 58  | 0.500 | 0.0000 | 132.0（ノード） | 1.67        |

読み取り: 同一ノード数では、Best-First の1展開は子の生成を伴うため時間が大きく（p95 は約346ミリ秒）、同一時間では Best-First は1手に約32回しか展開できず、結果はほぼ引き分けです。勝率の差は主に「ノード数を揃えると時間が揃わない」ことから生じます。消費量の単位（展開とノード）は同じではありません。記録は全手ログ（60局×2種類の全手と各局の結果）に保存します。

千日手判定の測定（`tests/pure_best_first_core_test.cpp`、履歴 61 局面、展開 1500 回）:

| 判定           | 履歴全体の判定の呼び出し回数 | 時間（ミリ秒） |
| ------------ | -------------: | ------: |
| 子ごとに履歴全体（従来） |          38179 |     621 |
| 差分判定（現行）     |             20 |     627 |

最善手・評価値・展開回数は一致します。呼び出し回数は約 99.95% 減りましたが、全体の時間は変わりませんでした。時間の大半は合法手生成と終局判定にあり、履歴のコピーと照合は支配的でないためです。時間の短縮は、この測定では得られていません（#482）。

### 登録先（11行目の決定）

- 確定: Engine 派生の `PureBestFirstSearchEngine`（`kadoka::shogi::Engine` を継承、名前 `pure_best_first_search`）を正本とし、参加者情報は `make_registry_participant` で作る（family `pure_best_first_search`、種別 classical、層 raw、設定 hash を含む）。
- 理由: 既存の AI は Engine 派生で、TurnRunner から `NativeEngineBackend` を経由して動く。リーグは `kadoka_best::ParticipantRegistry` の個体で対局を組む。よって、Engine 派生と参加者情報の両方を持つ経路に合わせる。
- 確認した事実: `tools/pure_tree` は永続木の構造（`save_pure_tree` など）で、Engine 派生でも参加者登録でもない。したがって「pure_tree と同じ方法」という前提は成り立たない。既存の Engine 派生の経路に合わせた。
- 永続文書への登録: 既存の方法は `kadoka::best::serialize_registry` と `deserialize_registry`（保存形式 `kadoka.participant_registry.v1`、[競技個体Registry v1](../ai/PARTICIPANT_REGISTRY_V1.md)）だけです。リポジトリ内を検索した結果、この形式の実ファイルは試験の中にしか無く、他の AI が登録された永続の Registry 文書は無いことを確認しました。このため、コアの試験で参加者を Registry へ登録し、書き出した文書の復元と、再書き出しのバイト列の一致を確かめます。名簿は [First League Roster](FIRST_LEAGUE_ROSTER.md) に `pure_best_first_search` として載っています。実ファイルを置く場所はリーグ側の決定事項で、決まるまで置きません。
- 退けた案 1: `tools/pure_tree` のように永続データ構造だけを作り、AI の登録を後回しにする案。Registry ID と対局が成立しないため退けた。

### 入力・出力・既定値・依存先（#473）

- 入力: `SearchRequest` の局面、履歴、`node_limit`、`time_limit`、`depth_limit`。評価器は固定の `MaterialEvaluator` です（#482 の実装の要約）。
- 出力: `SearchResult` の `best_move`、根の backup 値（`score_cp`）、展開回数（`nodes`）、`depth`（#482）。
- 既定値と理由: 深さ上限 4、展開回数 2000 は暫定 preset で、比較の結果を見て直します（#482 の実装の要約）。Issue #482 には根拠の記載がありません。仕様不足です。`incremental_repetition` の既定 true の根拠も書かれていません（#482）。
- 依存先: Core（`kadoka::shogi::Engine`、`generate_legal_moves`、`after_move`、千日手判定）、`MaterialEvaluator`（`tools/alpha_beta`）、`kadoka::pure_best_first::make_registry_participant`（`tools/pure_best_first_search`、#473 で所在を確認）。
- 仕様不足: 既定値の根拠、`incremental_repetition` の既定 true の根拠（#482）。


### 承認

- 承認日: 2026-12-19
- 承認: 主担当が欠落リストを承認した
- 理由: ユーザーの指示「設計にあるものは全部作る」「判断待ちで止まらない」

## pure_ssstar（#483）

### 目的

#473 標準・独立手法の比較個体。名前なし。既存同等設計が判明すれば統合する。

### 着手・学習設計（Issue 本文の転記）

（Issue 本文に節なし）

### 比較・完了条件（Issue 本文の転記）

（Issue 本文に節なし）

### 欠落リスト（担当が実装前に書く）

- 着手・学習設計の節が Issue に無い。Issue への追記を主担当が依頼する
- 比較・完了条件の節が Issue に無い。Issue への追記を主担当が依頼する

### 入力・出力・既定値・依存先（#473）

- 入力: 局面、履歴、固定の深さ、整数の葉評価（Issue #483「設計」と「実装仕様 v1」）。優先キューの要素は `(node_id, LIVE/SOLVED, bound)` です。
- 出力: `SearchResult` の最善手と根値。解木の上界が確定した手を優先します。メモリ上限に達したときは、完了した深さの結果へ fallback します（Issue #483 v1）。
- 既定値と理由: 固定の深さ、メモリ上限の値は Issue に無く、仕様不足です。TT なし（初期版）は Issue の決定です（#483）。
- 依存先: 整数の葉評価器（具体名は未指定）、Core、Registry。原典の遷移規則を実装前に確認することが条件です（Issue #483 v1）。
- 仕様不足: 固定の深さ、メモリ上限、葉評価器の具体名、LIVE/SOLVED の遷移表（Issue #483 v3 は、実装前に遷移表を確定して合成木の全列挙 oracle と比べると書きます。確定はしていません）（#483、#498）。


### 承認

- 承認日: 未承認

## pure_simulated_annealing（#484）

### 目的

#473 標準・独立手法の比較個体。名前なし。既存同等設計が判明すれば統合する。合法根手を状態とし、固定深さのminimax評価を目的関数にするSimulated Annealingを実装した。

### 着手・学習設計（確定）

- 状態は根手（合法手の1つ）。目的関数は固定深さ（既定2、search の depth_limit があればそれ）のminimax評価で、評価器は alpha_beta::MaterialEvaluator に固定する。相手の協力は仮定しない。
- 近傍は現在の根手以外の合法根手から一様に1つ選ぶ。近傍を根手以外へ広げることはしない（#498 の契約どおり。広げる場合は別承認）。
- 初期温度は、seed で選んだ初期状態と後続の候補（最大 calibration_samples 個、既定8）との評価差の絶対値の下側の中央値（1未満なら1）とする。指定があればその値を使う。
- 提案の評価差を Δ（近傍 − 現在、手番側の視点）とし、Δ が0以上なら受理、負なら温度が正の時だけ確率 exp(Δ/T) で受理する。温度0では悪化を受理しない（貪欲法と同じ）。
- 温度は反復ごとに cooling_rate（既定0.95）倍する。反復上限は既定64。
- 最良の根手は受理と独立に別で保持する（評価の同点は先に評価した方）。根の評価は候補ごとにキャッシュし、同じ候補を再評価しない。
- 乱数は std::mt19937_64 と、上位53ビットからの一様実数、剰余の偏りを除いた一様整数で作る。同じ seed と同じ入力なら同じ結果になる。
- 予算はノード数の上限（既定20000。暫定値 #484）と、任意の時間上限。上限に達したら評価中の候補を捨てて止まり、評価済みの最良の根手を返す。評価が1つも終わらない時は合法手の先頭を返す（合法fallback）。時間は256ノードごとに確認する（#484 の確認間隔は tabu と同じ）。
- 合法手は Core の generate_legal_moves、局面遷移は after_move を使う。独自の合法手生成はしない。終局・千日手・連続王手は対局側の runtime（run_headless_match）が Core の判定で扱う。
- 学習は無い。学習型の固定 checkpoint は使わない（該当なし）。

### 既存コードへの接続（確定）

- Engine: engine/include/kadoka/engine.hpp の Engine::search(position, limits) を実装する。SearchResult に最善手・評価値（手番側の視点）・ノード数・深さ・説明を入れる。説明には seed・初期温度・冷却率・反復数・受理数・評価数・停止理由を入れる。
- 対照の標準探索: tools/alpha_beta の AlphaBetaSearch（反復深化、MaterialEvaluator、同じノード上限）。
- Registry: tools/kadoka_best/include/kadoka/best/participant_registry.hpp の ParticipantRegistry に、種別 classical、family・model_id が pure_simulated_annealing、層 raw の個体を登録する。設定 hash は compute_config_hash で作り（初期温度は未指定なら auto）、ID は participant_id で計算する。同じ個体の重複登録は拒否される。
- 実装ファイル: tools/pure_simulated_annealing/include/kadoka/annealing/simulated_annealing.hpp と src/simulated_annealing.cpp（純粋アルゴリズム。局面に依存しない）、tools/pure_simulated_annealing/include/kadoka/annealing/pure_annealing_engine.hpp と src/pure_annealing_engine.cpp（Core adapter と Registry 個体）、tools/pure_simulated_annealing/match/main.cpp（固定 seed の対局）、tests/pure_simulated_annealing_test.cpp（検証）。CMake では kadoka_shogi_pure_simulated_annealing、kadoka_pure_simulated_annealing_test、kadoka_pure_simulated_annealing_match を登録する。

### 検証（結果）

- 完了条件: 合法性、終局、予算中断、決定性、温度0の貪欲性、冷却の値、校正の下限、最良が全候補の最大と一致すること（40個の seed）、近傍が現在と別であること、合法fallback、Registry ID pure_simulated_annealing の登録を、自動テスト（kadoka_pure_simulated_annealing_test）で確認した。
- 評価回数: 同じ候補は再評価せず、スコアラーの呼び出しは候補ごとに高々1回。
- 対局試験（kadoka_pure_simulated_annealing_match 10 1 5000 160）: 固定 seed 1、10局、同じノード上限 5000、手数上限160、開始局面は seed から決まる4手の合法手。pure_simulated_annealing の勝ち 2、alpha_beta_baseline の勝ち 3、引き分け 5、非合法出力 0、得点率 0.45。着手時間の95パーセンタイルは pure_simulated_annealing 127.8 ms、対照 246.4 ms。悪手率は 0.280 / 0.240、1手のノード数は 1659 / 2972。
- 比較は同じノード数で行い、同じ時間では行っていない。10局では統計的な差は判定できない。
- 未解決（#484）: 既定値（初期温度の校正数8、反復上限64、ノード上限20000）は暫定値で、対局試験の結果を見て調整する。拡張対局（40局以上）は未実施。近傍を根手以外へ広げることは #498 の方針により行わない。

### 入力・出力・既定値・依存先（#473）

- 入力: `SearchRequest` の局面と履歴、乱数 seed、初期温度（未指定なら校正の結果を使います）、ノード上限、時間上限（#484）。
- 出力: `SearchResult` の最善の根手と評価値（手番側の視点）、ノード数、深さ。説明には seed、初期温度、冷却率、反復数、受理数、評価数、停止理由を入れます（#484）。
- 既定値と理由: 冷却率 0.95、反復上限 64、校正数 8、ノード上限 20000 は暫定値です（#484 の検証節）。根拠は書かれておらず、仕様不足です。
- 依存先: `MaterialEvaluator`、対照の `AlphaBetaSearch`（`tools/alpha_beta`、同じノード上限）、Core（`generate_legal_moves`、`after_move`）、`ParticipantRegistry`（`tools/kadoka_best`）、`run_headless_match`。
- 仕様不足: 既定値の根拠。近傍を根手以外へ広げない方針は #498 の契約に従います。広げるには別の承認が要ります（#484）。


## pure_tabu_search（#485）

### 目的

#473 標準・独立手法の比較個体。名前なし。既存同等設計が判明すれば統合する。Issue #485 の本文（実装仕様 v1 と実装詳細 v3）を確定事項にした。

### 着手・学習設計（確定）

- 根手を状態とし、各根手を固定深さのminimaxで評価する（既定の深さは2。search の depth_limit があればそれを使う）。評価器は tools/alpha_beta の MaterialEvaluator に固定する。
- 近傍は、tabuでない合法根手の部分集合（既定4手）。未評価の候補を並べ順で優先し、足りなければ評価済みの候補を評価値の高い順に入れる。
- tabu は選んだ根手を tenure（既定5）反復のあいだ禁止する FIFO。全候補が tabu なら最も古い tabu を解除する。
- 新しい評価が最良値を更新したら tabu を全て解除する（aspiration_on_best_update、既定on）。
- seed で候補の並べ順を決める（mt19937_64 の Fisher-Yates）。同じ seed と同じ入力なら同じ結果になる。
- 予算はノード数の上限（既定20000。暫定値で #485 により調整）と、任意の時間上限。上限に達したら評価中の候補を捨てて止まり、評価済みの最良の根手を返す。評価が1つも終わらない時は合法手の先頭を返す（合法fallback）。
- 合法手は Core の generate_legal_moves、局面遷移は after_move を使う。独自の合法手生成はしない。終局・千日手・連続王手は対局側の runtime（run_headless_match）が Core の判定で扱う。
- 学習は無い。相手の協力を前提にしない。

### 既存コードへの接続（確定）

- Engine: engine/include/kadoka/engine.hpp の Engine::search(position, limits) を実装する。SearchRequest の経路は既定の互換アダプタに任せる。SearchResult に最善手・評価値（手番側の視点）・ノード数・深さ・説明を入れる。
- 対照の標準探索: tools/alpha_beta の AlphaBetaSearch（反復深化、MaterialEvaluator、同じノード上限）。
- Registry: tools/kadoka_best/include/kadoka/best/participant_registry.hpp の ParticipantRegistry に、種別 classical、family・model_id が pure_tabu_search、層 raw の個体を登録する。設定 hash は compute_config_hash で作り、ID は participant_id で計算する。同じ個体の重複登録は拒否される。
- 実装ファイル: tools/pure_tabu_search/include/kadoka/tabu/tabu_search.hpp と src/tabu_search.cpp（純粋アルゴリズム。局面に依存しない）、tools/pure_tabu_search/include/kadoka/tabu/pure_tabu_engine.hpp と src/pure_tabu_engine.cpp（Core adapter と Registry 個体）、tools/pure_tabu_search/match/main.cpp（固定 seed の対局）、tests/pure_tabu_search_test.cpp（検証）。

### 退化の再審査（結果）

- 根手だけの tabu が単なる重複なし抽出に退化しないことを確認した。固定の評価表（候補7手、seed 21、近傍2、反復10）で、tenure を 0 から 3 にすると選ぶ経路が変わる。aspiration を切ると、解除した時と経路が変わる。どちらも tests/pure_tabu_search_test.cpp で固定している。
- 退化しなかったので、独立個体への再設計は不要。
- 注記: 評価は静的なので、tabu の候補は再評価されず、aspiration（最良更新時の解除）は解除後の候補の選び直しにだけ効く。

### 比較・完了条件（確定と結果）

- 完了条件: 合法性、終局、予算中断、決定性、tenure と aspiration の効果、合法fallbackの自動テスト（kadoka_pure_tabu_search_test）と、固定 seed の対局ログ、Registry ID pure_tabu_search の登録。
- 対局試験（kadoka_pure_tabu_match）の結果: 固定 seed 1、10局、同じノード上限 5000、手数上限160、開始局面は seed から決まる4手の合法手。pure_tabu_search の勝ち 2、alpha_beta_baseline の勝ち 2、引き分け 6、非合法出力 0。着手時間の95パーセンタイルは pure_tabu_search 67.8 ms、対照 141.8 ms。
- 比較は同じノード数で行い、同じ時間では行っていない。結果の統計的な差は無い（10局では判定できない）。
- 拡張対局試験（kadoka_pure_tabu_match 40 100 \<ノード上限> 100 [時間ms]）: 固定 seed 100 から40局（seed を1ずつ増やし、先後を交互に入れ替え）、手数上限100、開始局面は4手の合法手。悪手は「参照探索（固定深さ3の駒得αβ）で最善手より200cp超悪い手」（200cpは暫定値 #485）。勝率は引き分けを0.5勝とした tabu 側の得点率。

| 条件                     | tabu 勝 / 対照勝 / 分 | tabu 得点率 | 非合法出力 | p95 時間 tabu / 対照 (ms) | 悪手率 tabu / 対照 | 1手のノード数 tabu / 対照 |
| ---------------------- | ---------------- | -------- | ----- | --------------------- | ------------- | ----------------- |
| ノード上限 5000             | 3 / 8 / 29       | 0.4375   | 0     | 104.5 / 176.6         | 0.264 / 0.367 | 2329 / 3521       |
| ノード上限 20000            | 2 / 11 / 27      | 0.3875   | 0     | 342.8 / 571.5         | 0.260 / 0.224 | 3725 / 8608       |
| 同一時間 50 ms（ノード上限は実質無効） | 5 / 4 / 31       | 0.5125   | 0     | 53.6 / 73.6           | 0.271 / 0.389 | 2009 / 2570       |

- 読み取り: 同じノード上限では対照の方が多くのノードを使い、20000では対照が勝ち越した（2勝11敗）。同一時間では差が無い（5勝4敗）。いずれも40局で引き分けが多く、統計的に有意な差とは言えない。p95 時間は全条件で tabu が短い。
- 合法手ゼロ（詰み）局面の試験: test_no_legal_moves が、ノード上限 1・5000・20000 で no_legal_moves・ノード0・詰みの負値を返すことを固定している。
- 未実施: 局数のさらなる増加（100局以上）による有意差の判定（Issue #485）。

### 欠落リストの解消

- 着手・学習設計: Issue #485 の本文の実装仕様 v1 と実装詳細 v3 を上の確定事項として転記済み。
- 比較・完了条件: Issue #485 の本文の完了条件と、上の対局試験の結果で満たした。

### 入力・出力・既定値・依存先（#473）

- 入力: `SearchRequest` の局面と履歴、乱数 seed（候補の並べ順に使います）、ノード上限、時間上限（#485）。
- 出力: `SearchResult` の最善の根手と評価値（手番側の視点）、ノード数、深さ（#485）。
- 既定値と理由: 固定深さ 2、tenure 5、近傍 4 手、ノード上限 20000、悪手判定の閾値 200cp は、本文書の確定事項と Issue #485 の暫定値です（#485）。根拠は書かれておらず、仕様不足です。退化の再審査で、tenure と aspiration が経路を変えることは確認済みです。
- 依存先: `MaterialEvaluator`、`AlphaBetaSearch`（対照）、Core（`generate_legal_moves`、`after_move`）、`ParticipantRegistry`、`run_headless_match`。
- 仕様不足: 近傍サイズ 4 と tenure 5 の根拠、悪手閾値 200cp の根拠（#485）。


### 承認

- 承認日: 2026-12-19（主担当が承認。理由: ユーザーの指示「設計にあるものは全部作る」「判断待ちで止まらない」）

## pure_cma_es（#486）

### 目的

#473 標準・独立手法の比較個体。名前なし。既存同等設計が判明すれば統合する。

### 着手・学習設計（Issue 本文の転記）

固定評価特徴の連続重みを共分散適応分布で最適化。対局スコアを目的に固定相手・先後ペアで評価し、学習後の標準探索器をリーグ投入。共通Coreの合法手・終局・履歴を使用。時間上限で最後の合法候補を返す。乱数seed、予算、設定を記録。学習型は対局中固定checkpoint。初期meanは基準重み、σ=.1、λ=4+floor(3ln d)。推論は固定alpha-beta。

### 比較・完了条件（Issue 本文の転記）

同一時間・評価器・データ条件で標準探索または最適化baselineと比較。勝率、悪手率、計算量、p95時間、再現性、手法固有の収束を記録。合法性違反ゼロ、Registry ID pure_cma_es、対局試験を完了条件とする。

### 実装状況（Issue #486）

要約: 標準CMA-ESの最適化器、固定重みの探索器、対局スコアによる学習、heldout昇格、同一予算のbaseline比較、リーグ登録と対局ログ、中断口、schema・version記録まで実装済みです。固定重みの仮の値は #486 です。

#### 構成

- `tools/pure_cma_es/include/kadoka/pure_cma_es/cma_es.hpp`: 標準CMA-ES（外部ライブラリを使わない自前実装。固有分解は Jacobi 法）。λ=4+floor(3ln d)、μ=floor(λ/2)、初期平均・σ=0.1・seed。平均・共分散・σ・経路・乱数・世代のチェックポイント（版1）と復元。
- `cma_engine.hpp`: 素材差・玉安全差の2特徴の線形評価と `PureCmaEsEngine`（Registry ID `pure_cma_es`）。初期重みは1の仮の値（#486）。
- `cma_training.hpp`: 学習・昇格・比較・リーグ。CMake ターゲットは `kadoka_shogi_pure_cma_es_training`。
- 試験: `tests/pure_cma_es_test.cpp`（CTest 名 `pure_cma_es_test`）。

#### 対局スコアによる評価と学習ループ

- 固定相手は素材評価だけの固定αβ（`alpha_beta_material`）です。候補と同じ予算（深さ・ノード・任意の時間・最大手数）で指します。
- 候補1つは先後ペアで評価します。ペアごとに同じ開始局面（seedから作る無作為な数手）を、候補が先手・後手の順に指します。スコアは勝1・分0.5・負0の平均で、CMA-ESの評価値（大きいほど良い）に使います。
- 評価ごとの seed は `derive_seed(基準seed, 領域, 世代)` です。同じ世代の全候補は同じ seed（同じ開始局面）で評価し、世代が進むと別の開始局面になります。
- `train` は ask・評価・tell を世代数だけ繰り返し、最終の平均を対局中に固定する重みとします。チェックポイントから続きを学習でき、1世代＋再開は2世代と同じ結果になります（試験済み）。

#### heldout による昇格判定

- seed の領域を学習（`kTrainingSeedDomain`）と分けた heldout（`kHeldoutSeedDomain`）で、候補と基準重みを同じ開始局面で固定相手に指させます。
- 候補に不正な手があれば昇格しません（`illegal_output`）。無ければ「候補スコア > 基準スコア + margin」で昇格します（`promoted` / `not_better`）。既定の margin は0（同点は昇格しない）です。

#### 同一予算の baseline 比較

- 学習後の探索器と基準重み（全て1）の探索器を、同じ予算・同じ開始局面・先後ペアで直接対戦させます（`compare_with_baseline`）。
- 勝率は直接対戦の勝1・分0.5・負0の平均です。悪手率は、固定の素材評価αβ（既定の深さ2）で見て、指した手の値が最善より 300cp 以上低い手の割合です（閾値と深さは `ComparisonConfig`）。p95時間は探索1回ごとの時間の最近順位法のp95、計算量は探索ノード数の合計です。
- 時間以外の指標（勝敗・悪手・ノード数）は同じ設定で再現します（試験済み）。手法固有の収束は `GenerationRecord`（世代ごとの最良・平均スコア、σ、平均）で記録します。

#### リーグ登録と対局ログ

- 登録先は `kadoka::best::ParticipantRegistry`（`tools/kadoka_best`）です。個体は種別 `experimental`・family `pure_cma_es`・層 `full`・model_id `pure_cma_es.trained` で、IDは重み・特徴schema・設定version・予算・学習記録から再現できる SHA-256 です。基準重みは `pure_cma_es.reference`、固定相手は種別 `classical` の `alpha-beta.material` として同じ Registry に入れます。
- 対局計画は `kadoka::league::create_schedule`（`tools/ai_league`）で作り、各局を headless 対局で指します（`run_league`）。ログは `kadoka.pure_cma_es.game_log.v1`（tab区切り: 対局ID・先手ID・後手ID・seed・結果・終局理由・手数・先後の不正手数）で、同じ設定なら同じ内容です。
- Registry の登録表: 既存コードを確認した結果、Registry はメモリ上の `ParticipantRegistry` と保存形式 `kadoka.participant_registry.v1`（`serialize_registry`）だけで、リポジトリにコミットされた登録表のファイルはありません。参加者の一覧は `doc/development/FIRST_LEAGUE_ROSTER.md` に `pure_cma_es` が載っており、追記の必要はありません。実行時の登録は `run_league` が行い、保存形式は `LeagueRun::registry_text` に出ます。

#### 中断口と終局の扱い

- `PureCmaEsEngine` は深さ1から順に反復深化し、各反復の前と評価の前に中断要求（`request_cancel`）・ノード・時間を確認します。中断・ノード・時間のいずれでも完了済みの深さの手（無ければ合法手の先頭）を返し、`info` に `pure_cma_es stop=depth|nodes|time|cancel|no_legal_moves` を書きます。反復深化はαβ探索本体を変えずに中断口を作るためで、浅い深さの探索を繰り返す分だけノードを使います（設定 version 2）。
- 終局・千日手・連続王手は Core の判定に従います。玉だけの局面・飛車の王手が続きうる局面で、不正な手が出ないこと、千日手・連続王手の終局が Core の `adjudicate_repetition` と一致することを試験しています。

#### 特徴 schema・設定 version の記録

- 特徴 schema は `pure_cma_es.features.v1`（`material_diff`, `king_safety_diff`）、探索設定の version は 2、チェックポイントの版は 1 です。`TrainingRecord` に seed・世代数・λ・σ0・ペア数・予算・重みと一緒に入れ、`serialize_training_record`（`kadoka.pure_cma_es.record.v1`）で保存します。リーグ個体の ID にも含まれます。

#### 未実装

- なし（Issue #486 の項目は全て実装済み）。Issue の「原典の厳密な再現と区別する」に従い、評価特徴・開始局面・悪手判定は本設計の提案で、原典の再現ではありません。

### 入力・出力・既定値・依存先（#473）

- 入力: 固定の特徴 schema `pure_cma_es.features.v1`（`material_diff`、`king_safety_diff`）、重みの次元 d、乱数 seed、探索予算（深さ、ノード、時間、最大手数）、開始局面（seed から作る数手）（#486 の実装状況）。
- 出力: 学習後の `SearchResult`。学習記録は `kadoka.pure_cma_es.record.v1`、対局ログは `kadoka.pure_cma_es.game_log.v1` に保存します（#486）。
- 既定値と理由: σ0=0.1、λ=4+floor(3 ln d)（Issue #486 v1）。初期重みの 1 は「仮の値」です（#486）。昇格の margin 0 は同点を昇格させない決めで、根拠は書かれていません。
- 依存先: 固定相手の `alpha_beta.material`、`ParticipantRegistry`（`tools/kadoka_best`）、`kadoka::league::create_schedule`（`tools/ai_league`）と `kadoka::pure_cma_es` の `run_league`（`tools/pure_cma_es`、#473 で所在を確認）、Core。掲載先は `doc/development/FIRST_LEAGUE_ROSTER.md` です（#486）。
- 仕様不足: 初期重みの値、悪手判定の閾値 300cp と深さ 2 の根拠、特徴 2 種の選定根拠（原典の再現ではなく提案です）（#486）。


### 承認

- 承認日: 2026-12-19（主担当承認。理由: ユーザーの「設計にあるものは全部作る」指示）

## pure_cross_entropy_method（#487）

### 目的

#473 標準・独立手法の比較個体。名前なし。既存同等設計が判明すれば統合する。

### 着手・学習設計（Issue 本文の転記）

（Issue 本文に節なし）

### 比較・完了条件（Issue 本文の転記）

（Issue 本文に節なし）

### 欠落リスト（担当が実装前に書く）

- 着手・学習設計の節が Issue に無い。Issue への追記を主担当が依頼する
- 比較・完了条件の節が Issue に無い。Issue への追記を主担当が依頼する

### 入力・出力・既定値・依存先（#473）

- 入力: 合法根手のカテゴリ分布、乱数 seed、評価に使う固定深さの minimax、時間上限（Issue #487「実装仕様 v1」）。
- 出力: 反復ごとに上位 20% の elite で分布を更新し、最良の根手を保持して返します（Issue #487 v1）。
- 既定値と理由: 反復ごと 64 サンプル、elite は上位 20%、更新は `p ← 0.7p + 0.3·elite頻度`、各手に探索下限を付けて再正規化（Issue #487 v1）。根拠は Issue に無く、仕様不足です。
- 依存先: `SearchRequest`、`SearchResult`、`ParticipantRegistry`（#487 v3 の接続。承認前は実装しません）、Core。決定論的な評価の cache を使い、重複した試行を計算量に入れません（#487 v3）。
- 仕様不足: 固定深さの値、探索下限の値、elite 比率と平滑化の根拠（#487）。Issue #487 は「設計」「検証」の節を持つため、欠落リストの「節が無い」は誤りです。


### 承認

- 承認日: 未承認

## pure_thompson_sampling（#488）

### 目的

#473 標準・独立手法の比較個体。名前なし。既存同等設計が判明すれば統合する。

### 着手・学習設計（Issue 本文の転記）

各根手に勝敗報酬の事後分布 Beta(1,1) を持たせ、各試行でそれぞれの事後分布から sample を引き、最大 sample の手に rollout を割り当てる。rollout 報酬 r は [0,1] で、引分は 0.5 とする。α += r、β += 1 - r の分数更新は近似として明記する。終端では事後平均が最大の手を選ぶ。
共通 Core の合法手・終局・履歴を使う。評価器は対照群と固定し、相手の協力を前提にしない。時間上限で最後の合法候補を返す。乱数 seed、予算、設定を記録する。学習型は対局中 checkpoint を固定する。

### 比較・完了条件（Issue 本文の転記）

同一時間・評価器・データ条件で標準探索または最適化 baseline と比較し、勝率、悪手率、計算量、p95 時間、再現性、手法固有の収束を記録する。合法性違反ゼロ、Registry ID `pure_thompson_sampling`、対局試験を完了条件とする。将棋向けの構成は提案であり、原典の厳密な再現と区別する。
実装の完了条件（Issue 本文「共通実装契約」）: 合法性、終局、予算中断、決定性、手法固有 fixture の自動テストと対局ログ。

### 現行 Issue 本文との対応

| 本文の節         | この節での扱い                                              |
| ------------ | ---------------------------------------------------- |
| 目的           | 目的（上記）                                               |
| 設計           | 着手・学習設計（上記）                                          |
| 検証           | 比較・完了条件（上記）                                          |
| 実装仕様 v1（具体化） | 事後分布の初期値、分数更新、Beta sample の最大・事後平均の最大、seed と未試行手のテスト |
| 共通実装契約       | Core adapter・合法手・終局・予算・決定性・記録                        |
| 純粋手法の実装境界 v3 | 当該手法以外の着手・学習方式を追加しない                                 |

### 確定した型名・登録先（既存コード確認済み）

- Core 型: `kadoka::shogi::Engine`、`SearchRequest`（`engine/include/kadoka/engine.hpp`。フィールドは position・limits・history）、`SearchLimits`（time_limit・node_limit・depth_limit）、`SearchResult`（best_move・score_cp・nodes・depth・info・action）。
- 合法手・終局: `generate_legal_moves`（`engine/include/kadoka/movegen.hpp`）、`adjudicate_terminal_position`（`engine/include/kadoka/terminal.hpp`）、`Position::after_move`（`engine/include/kadoka/position.hpp`）。千日手は `adjudicate_repetition`（`engine/include/kadoka/repetition.hpp`）を rollout 内で使う（下の欠落リストの項目 4）。
- 雛形: `tools/pure_tree`（CMake: `add_library(kadoka_shogi_pure_tree ...)` と `tests/pure_tree_test.cpp` の `add_executable` / `add_test`）。
- 新規の純粋アルゴリズム: `tools/pure_thompson/include/kadoka/thompson/thompson_sampling.hpp` と `tools/pure_thompson/src/thompson_sampling.cpp`（名前空間 `kadoka::shogi::thompson`。Core に依存しない）。
- 新規の Core adapter: `tools/pure_thompson/include/kadoka/thompson/thompson_engine.hpp` と `tools/pure_thompson/src/thompson_engine.cpp`（`kadoka::shogi::Engine` を継承し、`name()` は `pure_thompson_sampling`）。
- CMake 登録: ライブラリ `kadoka_shogi_pure_thompson`（探索）、`kadoka_shogi_pure_thompson_league`（Registry 登録と対局ハーネス）、テスト `pure_thompson_test`（`tests/pure_thompson_test.cpp`）。
- Registry: 共通 Registry は `ParticipantRegistry`（`tools/kadoka_best/include/kadoka/best/participant_registry.hpp`、`register_participant`）。個体の種別は `ParticipantKind::classical`、層は `LayerType::raw`。`family` と `model_id` に `pure_thompson_sampling` を入れる。
- Registry 登録 helper（確定）: `make_thompson_participant` と `register_thompson_participant`（`tools/pure_thompson/include/kadoka/thompson/thompson_league.hpp`）。登録方法は #485（`make_pure_tabu_participant`）と同じく、`best::compute_config_hash` で `search_config_hash`（seed・default_node_limit・max_rollout_plies・score_scale_cp・事前分布 Beta(1,1)・千日手方式）、`orchestrator_config_hash`、`time_control_config_hash` を作り、`best::participant_id` で ID を生成する。#486 の cma_es は学習済み個体のため `experimental`・`full` だが、本手法は学習しないため #485 と同じ `classical`・`raw` を選んだ。退けた案: 学習型と同じ `experimental`（学習記録を持たず、分類が不正確になるため）。
- 対局ハーネス登録（確定）: `run_thompson_league`（同ヘッダ）。#486 の `run_league` と同じ登録先で、個体を `ParticipantRegistry` へ登録し、`tools/ai_league` の `league::create_schedule`（先後バランス済み総当たり）の計画どおりに `runtime::run_headless_match` で対局し、対局ログを返す。ライブラリは `kadoka_shogi_league_scheduler` と `kadoka_shogi_runtime` に依存する。
- 中断 API（確定）: #486 の `PureCmaEsEngine` と同じ形で `request_cancel` / `clear_cancel` / `cancel_requested` を `ThompsonSamplingEngine` に持つ。旗は `std::atomic<bool>`。各試行の前と rollout の各手の前に確かめ、立っていれば `info` に `stop=cancel` を書いて、それまでの事後平均最大手（試行が無ければ合法 fallback）を返す。中断された rollout の報酬は更新に使わない。

### 欠落リスト（担当が実装前に書く）

1. 評価器（対照群）の具体名が Issue に無い。決定: 同一 Core の終局判定と、seed 付き一様ランダム合法手による rollout を評価器とする（#488）。
2. 予算の既定値（ノード数・時間・rollout 上限手数）が Issue に無い。Issue は「初期値は暫定 preset」とする。決定: 暫定 preset として定数で持ち、設定と一緒に記録する（#488）。
3. 1 試行の rollout の打ち切り手数が Issue に無い。決定: 暫定 preset とし、打ち切りは引分（報酬 0.5）とする（#488）。
4. 千日手の判定を rollout 内で行うかが Issue に無い。決定: 履歴つき探索（`search(const SearchRequest&)`、`history_aware() == true`）を実装し、rollout は実対局の履歴に rollout 中の局面を足して、`adjudicate_repetition` を各手の前に呼ぶ。引分は報酬 0.5、連続王手の千日手は反則側の負け（根視点で 0 または 1）。同一局面 4 回が前提のため、履歴が 13 局面未満のときは呼ばない（計算量の削減。判定結果は変わらない）。履歴なしの `search(position, limits)` は局面だけを履歴とみなす（#488）。
   - `depth_limit` の扱い（確定）: 使わない。rollout の打ち切りは `max_rollout_plies`、探索の打ち切りは `node_limit` と `time_limit` だけで決まり、`depth_limit` を変えても結果は同じである（単体試験で確認）。退けた案: `depth_limit` を rollout の最大手数へ流用（rollout の深さは探索木の深さと意味が違い、他の AI と比較できなくなるため）（#488）。
5. 固定 seed 対局と同予算 baseline 比較。決定: リポジトリ外の実験ドライバ（commit しない）で、同一 Core・同一評価器（seed 付き一様ランダム rollout、最大 200 手、引分 0.5）の baseline を用意した。baseline は同じ時間内に根手へ順番に rollout を割り当てる flat Monte Carlo とした。結果は下の「統計（#488）」に書く。
6. 予算・評価 scale の暫定値: node 1000（`default_node_limit`）、rollout 上限 200 手、`score_scale_cp` 1000 はすべて暫定 preset（#488）。値は `search_config_hash` に入るため、変えると個体 ID が変わる。

### 統計（#488）

- 条件: リポジトリ外の実験ドライバ（commit しない）、Release ビルド、1 手 20 ms の時間制限（両者同一）、同一 Core・同一評価器（seed 付き一様ランダム rollout、最大 200 手、引分 0.5）、開始局面は初期局面から seed 1000〜1029 で 4 手ランダムに進めた 30 局面、各局面で先後を入れ替えて合計 60 局、1 局は最大 160 手、探索の乱数は Thompson の seed 5000 + 局番号、baseline の seed 7000 + 局番号。
- baseline: 同じ時間内に根手へ順番に rollout を割り当てる flat Monte Carlo（平均報酬最大の手を選ぶ）。
- 勝敗: pure_thompson_sampling 2 勝、baseline 1 勝、引分 57（160 手上限での引分が大半）。勝率は 2/60（引分を 0.5 として換算すると 0.508）で、局数が少なく差は統計的に有意ではない。
- 合法性: 不正出力 0（6788 手）。
- 悪手率: 悪手は「指した直後に相手が 1 手で詰ます手を持つ手」と定義した。Thompson は 21/3394 = 0.62%、baseline は 37/3394 = 1.09%。
- 1 手の時間: Thompson は平均 23.9 ms、p95 28.0 ms。baseline は平均 23.9 ms、p95 28.0 ms。制限 20 ms を超えるのは、1 回の rollout の終了を待ってから時間を確かめるため（最大 1 rollout 分）。
- メモリ: 2 局同時ではなく対局を直列に実行したプロセス全体の最大常駐は 3656 KB（Thompson 同士の自己対局 6 局でも 3644 KB）。探索器の状態は根手数 × Beta 2 値だけで、呼び出しごとに破棄する。
- 計算量: 時間固定のため試行数は局面依存。node 上限の既定は 1000（暫定 preset、#488）。
- 限界: 一様ランダム rollout は弱く、対局は 160 手で打ち切りになるため、勝率の差は判定できない。悪手率の差は 1 回の固定 seed 実験であり、信頼区間は未計算（#488）。

### 入力・出力・既定値・依存先（#473）

- 入力: 局面と履歴、乱数 seed、ノード上限（既定 1000）、rollout の最大手数（既定 200）、`score_scale_cp`（既定 1000）（#488 の欠落リスト 2・6）。
- 出力: 事後平均が最大の根手と、`info`（`stop=cancel` などの停止理由）。試行が無いときは合法 fallback を返します（#488）。
- 既定値と理由: ノード上限 1000、rollout の最大手数 200、`score_scale_cp` 1000 は暫定 preset です。`search_config_hash` に入るため、変えると個体 ID が変わります（#488）。根拠は書かれていません。
- 依存先: Core（rollout の合法手と千日手判定、`adjudicate_repetition`）、`ParticipantRegistry`（`compute_config_hash`）、`run_thompson_league` と `run_headless_match`。
- 仕様不足: 既定値の根拠。一様ランダム rollout の評価器の強さが弱い点は統計の限界として書かれています（#488）。同一予算の比較に使った実験ドライバはリポジトリ外で commit されていないため、再現手段がありません（#488）。


### 承認

- 承認日: 2026-12-19
- 承認理由: 主担当の承認（ユーザーの指示「設計にあるものは全部作る」「判断待ちで止まらない」に従う）。

## pure_exp3（#489）

### 目的

#473 標準・独立手法の比較個体。名前なし。既存同等設計が判明すれば統合する。

### 着手・学習設計（Issue 本文の転記）

（Issue 本文に節なし）

### 比較・完了条件（Issue 本文の転記）

（Issue 本文に節なし）

### 欠落リスト（担当が実装前に書く）

- 着手・学習設計の節が Issue に無い。Issue への追記を主担当が依頼する
- 比較・完了条件の節が Issue に無い。Issue への追記を主担当が依頼する

### 入力・出力・既定値・依存先（#473）

- 入力: 局面と履歴、乱数 seed、固定の応手集合から得る報酬（Issue #489「設計」）。報酬は `[0,1]` に収めます（Issue #489「実装仕様 v1」）。
- 出力: 試行済みの候補のうち平均報酬が最大の手を返します。時間切れでも合法手を返すための決定です（Issue #489「補足・決定」）。
- 既定値と理由: `K` 個の合法根手、`logw=0`、混合率 `γ=0.1`（Issue #489 v1）。根拠は Issue に無く、仕様不足です。
- 依存先: Core（合法手、終局、履歴）、`ParticipantRegistry`、`run_headless_match`。
- 仕様不足: 固定の応手集合の定義（どの応手をどう選ぶか）、報酬を `[0,1]` にする写像、`γ=0.1` の根拠、最終分布と平均報酬のどちらで選ぶかの preset（#489）。Issue #489 は「設計」「検証」の節を持つため、欠落リストの「節が無い」は誤りです。


### 承認

- 承認日: 未承認

## pure_continual_learning（#473）

### 目的

- 忘却を抑える継続学習の基準個体です。#473 第5次の表で「残す」、第6次で維持（由来 #317、照合 #557）。

### 着手（#493 の初期設計）

時系列の batch と replay で学習し、旧 heldout の忘却を測ります。checkpoint は対局中に固定します。

### 入力・出力・既定値・依存先（#473）

- 入力: 局面と履歴（共通）。固定の特徴 schema（仕様不足）。時系列の学習 batch と replay。
- 出力: 合法手 1 手（`best_move`）。`score_cp` の定義は仕様不足（#473）。
- 既定値と理由: replay の容量、batch の大きさ、旧 heldout の割合は Issue に無く、仕様不足（#473）。
- 依存先: 学習の基盤 `tools/learning_core`（`models.py` の `ModelSpec` と `build_model`、`trainer.py`）、checkpoint 保存 `tools/checkpoint_store`、対局単位の分割 `tools/dataset_split`、学習データの出所 [TRAINING_DATA_SOURCES_V1](../training/TRAINING_DATA_SOURCES_V1.md)、合法手 `engine/include/kadoka/movegen.hpp`。
- 仕様不足: 特徴 schema、時系列の区切り（何を 1 時刻とするか）、replay の方式、忘却の指標（旧 heldout の何を比べるか）（#473、#493）。

### 承認

- 承認日: 未承認

## pure_decision_transformer（#473）

### 目的

- 収益条件付き系列方策の基準個体です。#473 第5次の表で「残す」、第6次で維持（由来 #317）。

### 着手（#493 の初期設計）

return-to-go、state、action を因果 token にします。推論時の目標 return を固定し、合法 mask 付きで着手を選びます。

### 入力・出力・既定値・依存先（#473）

- 入力: 局面と履歴（共通）から state token を作ります。推論時の目標 return（固定値は仕様不足）。合法手の mask（`generate_legal_moves`）。
- 出力: 合法手 1 手（`best_move`）。`score_cp` の定義は仕様不足（#473）。
- 既定値と理由: 目標 return、context 長、モデルの寸法は Issue に無く、仕様不足（#473）。
- 依存先: 合法手 `engine/include/kadoka/movegen.hpp`。学習の基盤 `tools/learning_core/models.py`（既存の `TransformerPV` は policy と value の出力だけで、return-to-go の入力は無い）。学習データは [TRAINING_DATA_SOURCES_V1](../training/TRAINING_DATA_SOURCES_V1.md) の出所に従います。
- 仕様不足: return-to-go の定義、token の語彙、目標 return の値、context 長（#473）。

### 承認

- 承認日: 未承認

## pure_trajectory_transformer（#473）

### 目的

- 軌跡生成による計画の基準個体です。#473 第5次の表で「残す」、第6次で維持（由来 #317）。

### 着手（#493 の初期設計）

未来の token を自己回帰で生成します。Core で再生して合法性を確かめ、根の手を選びます。

### 入力・出力・既定値・依存先（#473）

- 入力: 局面と履歴（共通）。固定の token schema（仕様不足）。
- 出力: 根の合法手 1 手（`best_move`）。軌道から根の手を選ぶ規則は Issue に無く、仕様不足（#473）。
- 既定値と理由: 生成長、軌道の本数、サンプリングの方式は Issue に無く、仕様不足（#473）。
- 依存先: 合法性の再生に `engine/include/kadoka/movegen.hpp` と `position.hpp` の `after_move`。学習の基盤 `tools/learning_core/models.py`（既存の `TransformerPV` は policy と value の head だけで、未来 token の head は無い）。
- 仕様不足: 生成長、軌道数、不合法な軌道の扱い（捨てるか修復するか）、根の手の選択規則、token schema（#473）。

### 承認

- 承認日: 未承認

## pure_episodic_memory（#473）

### 目的

- エピソード検索による判断の基準個体です。#473 第5次の表で「残す」、第6次で維持（由来 #317）。

### 着手（#493 の初期設計）

履歴 key と embedding の近傍を使い、結果を集計します。未知の局面は fallback にします。

### 入力・出力・既定値・依存先（#473）

- 入力: 局面と履歴（共通）。履歴 key の作り方と embedding の特徴（固定 schema は仕様不足）。
- 出力: 合法手 1 手（`best_move`）。集計値の定義は仕様不足（#473）。
- 既定値と理由: 近傍数、距離の尺度、未知局面の判定の閾値は Issue に無く、仕様不足（#473）。
- 依存先: 合法手 `engine/include/kadoka/movegen.hpp`。対局結果の記録の既存部品 `tools/match_result_store`。学習データの出所 [TRAINING_DATA_SOURCES_V1](../training/TRAINING_DATA_SOURCES_V1.md)。
- 仕様不足: 履歴 key の定義、embedding の作り方、近傍の探索方式、未知局面の fallback 手の決め方（#473）。

### 承認

- 承認日: 未承認

## pure_information_gain_search（#473）

### 目的

- 情報利得による探索の基準個体です。#473 第5次の表で「残す」、第6次で維持（由来 #317、照合 #555）。

### 着手（#493 の初期設計）

候補枝の予測の不確実性の減少を探索の優先度にします。根は基準の value を使います。

### 入力・出力・既定値・依存先（#473）

- 入力: 局面と履歴（共通）。`SearchLimits`（共通）。予測の不確実性を出すモデル（仕様不足）。
- 出力: `SearchResult`（共通）の `best_move`。枝ごとの不確実性を `info` に入れるかは仕様不足（#473）。
- 既定値と理由: 優先度の式、基準 value の定義、予算の配分は Issue に無く、仕様不足（#473）。
- 依存先: `SearchRequest` と合法手（`engine/include/kadoka/engine.hpp`、`movegen.hpp`）。`tools/confidence_scorer` の `uncertainty` は信頼度の補数で、ensemble の予測分散ではないため、そのままは使えません（照合の結果）。
- 仕様不足: 不確実性の定義（どのモデルの何の分散か）、基準 value、優先度の式（#473）。

### 承認

- 承認日: 未承認

## pure_meta_learning（#473）

### 目的

- 少数対局への適応の基準個体です。#473 第5次の表で「残す」、第6次で維持（由来 #317、照合 #558）。

### 着手（#493 の初期設計）

相手または局面の課題ごとに support と query に分けます。内側で適応し、外側で更新します。評価時は漏洩させません。

### 入力・出力・既定値・依存先（#473）

- 入力: 課題（相手または局面）ごとの support と query の対局データ。分割規則は仕様不足。局面と履歴（共通）。
- 出力: 合法手 1 手（`best_move`）。適応の状態を `info` に入れるかは仕様不足（#473）。
- 既定値と理由: 内側の step 数、学習率、support の大きさは Issue に無く、仕様不足（#473）。
- 依存先: 学習の基盤 `tools/learning_core`、対局単位の分割の既存部品 `tools/dataset_split`（課題の分割に使えるかは未決）、学習データの出所 [TRAINING_DATA_SOURCES_V1](../training/TRAINING_DATA_SOURCES_V1.md)。
- 仕様不足: 課題の定義、support と query の分け方、内側適応の更新式、評価時の漏洩防止の検査方法（#473）。

### 承認

- 承認日: 未承認

## pure_novelty_search（#473）

### 目的

- 新規性を目的にする基準個体です。#473 第5次の表で「残す」、第6次で維持（由来 #317）。

### 着手（#493 の初期設計）

行動の記述子と archive との距離を fitness にします。対局の勝敗とは別に集計します。

### 入力・出力・既定値・依存先（#473）

- 入力: 局面と履歴（共通）。行動の記述子（仕様不足）。archive（過去の記述子の集合、仕様不足）。
- 出力: 合法手 1 手（`best_move`）。勝敗とは別の集計をどこに出すかは仕様不足（#473）。
- 既定値と理由: 近傍数、archive の容量、追加の閾値は Issue に無く、仕様不足（#473）。
- 依存先: 合法手 `engine/include/kadoka/movegen.hpp`。勝敗とは別に集計する先として、対局結果の既存部品 `tools/match_result_store`。
- 仕様不足: 記述子の定義、距離の尺度、archive の更新規則、fitness の式（#473）。

### 承認

- 承認日: 未承認

## pure_quality_diversity（#473）

### 目的

- 品質と多様性のアーカイブの基準個体です。#473 第5次の表で「残す」、第6次で維持（由来 #317、照合 #556）。

### 着手（#493 の初期設計）

記述子の bin ごとに elite を保存します。探索と品質を分けて、固定の選択方針を使います。

### 入力・出力・既定値・依存先（#473）

- 入力: 局面と履歴（共通）。記述子と bin の定義（仕様不足）。
- 出力: 合法手 1 手（`best_move`）。bin の選び方は仕様不足（#473）。
- 既定値と理由: bin の数と境界、elite の数、選択方針は Issue に無く、仕様不足（#473）。
- 依存先: 合法手 `engine/include/kadoka/movegen.hpp`。elite の保存先は Issue に無く、既存の部品は未確認です（仕様不足）。
- 仕様不足: 記述子、bin の境界、elite の置換規則、固定の選択方針（#473）。

### 承認

- 承認日: 未承認

## pure_successor_features_gpi（#473）

### 目的

- 価値分解と方策改善の基準個体です。#473 第5次の表で「残す」、第6次で維持（由来 #317）。

### 着手（#493 の初期設計）

ψ(s,a) と報酬の重み w の内積を使います。複数の policy の max で合法手を選びます。

### 入力・出力・既定値・依存先（#473）

- 入力: 局面と履歴（共通）。ψ の特徴 schema（仕様不足）。重み w の集合（仕様不足）。
- 出力: 合法手 1 手（`best_move`）。内積の値を `score_cp` にするかは仕様不足（#473）。
- 既定値と理由: ψ の次元、重みの候補数、policy の数は Issue に無く、仕様不足（#473）。
- 依存先: 合法手 `engine/include/kadoka/movegen.hpp`。学習の基盤 `tools/learning_core/models.py`（既存の PV model に ψ の head は無い）。学習データの出所 [TRAINING_DATA_SOURCES_V1](../training/TRAINING_DATA_SOURCES_V1.md)。
- 仕様不足: ψ の定義と学習目的、重み w の決め方、複数 policy の作り方（#473）。

### 承認

- 承認日: 未承認

## pure_uniform_random（#473）

### 目的

- 無条件ランダムの基準個体です。#473 第5次の表で「残す」、第6次と第7次で維持（由来 #207、#352）。

### 着手（#493 の初期設計）

合法手を一様に選びます。seed は固定し、頻度を χ² 検定で確かめます。

### 入力・出力・既定値・依存先（#473）

- 入力: 局面（共通）と合法手（`generate_legal_moves`）。seed。
- 出力: 合法手 1 手（`best_move`）。`score_cp` の値は仕様不足（#473）。
- 既定値と理由: seed の既定値は Issue に無く、仕様不足（#473）。χ² 検定の有意水準と標本数も仕様不足（#473）。
- 依存先: 合法手 `engine/include/kadoka/movegen.hpp`。既存の参照として `tools/pure_flat_monte_carlo/src/flat_monte_carlo_league.cpp` が一様方策を `uniform_random_legal` の名前で使っています（統合判定は #473）。
- 仕様不足: seed の既定値、χ² 検定の有意水準と標本数（#473）。

### 承認

- 承認日: 未承認

## pure_softmax_move_sampling（#473）

### 目的

- 評価値による確率選択の基準個体です。#473 第5次の表で「残す」、第6次と第7次で維持（由来 #207、#352）。

### 着手（#493 の初期設計）

score を温度 T で割った安定な softmax で選びます。T は正にし、極限の比較をします。

### 入力・出力・既定値・依存先（#473）

- 入力: 局面（共通）。合法手ごとの score（評価器の具体名は仕様不足）。
- 出力: 確率的に選んだ合法手 1 手（`best_move`）。`score_cp` の定義は仕様不足（#473）。
- 既定値と理由: 温度 T の既定値は Issue に無く、仕様不足（#473）。T > 0 は #493 の制約です。
- 依存先: 合法手 `engine/include/kadoka/movegen.hpp`。静的評価の候補として `tools/alpha_beta` の `MaterialEvaluator`（評価器の選択は仕様不足）。
- 仕様不足: 評価器の具体名、温度 T の既定値と根拠、seed（#473）。

### 承認

- 承認日: 未承認

## pure_epsilon_greedy（#473）

### 目的

- 探索と活用の混合の基準個体です。#473 第5次の表で「残す」、第6次と第7次で維持（由来 #207、#352）。

### 着手（#493 の初期設計）

確率 ε で一様に選び、それ以外は argmax にします。ε=0 と ε=1 で試験します。

### 入力・出力・既定値・依存先（#473）

- 入力: 局面（共通）。合法手ごとの評価（評価器の具体名は仕様不足）。
- 出力: 合法手 1 手（`best_move`）。
- 既定値と理由: ε の値は Issue に無く、仕様不足（#473）。ε=0 と ε=1 は試験条件で、既定値ではありません。
- 依存先: 合法手 `engine/include/kadoka/movegen.hpp`。評価器として `tools/alpha_beta` の `Evaluator`（基底）と `MaterialEvaluator`（選択は仕様不足）。
- 仕様不足: 評価器の具体名、ε の既定値と根拠、argmax の同点の規則（#473）。

### 承認

- 承認日: 未承認

## pure_genetic_programming_evaluator（#473）

### 目的

- 評価式の構造進化の基準個体です。#473 第5次の表で「残す」、第6次で維持（由来 #319）。第5次の統合表では `pure_symbolic_evaluation` との統合は生成法の差の場合に限ります。

### 着手（#493 の初期設計）

型付きの AST を使い、保護された演算を持ちます。変異と交叉で進化させ、fitness は同じ予算で比べ、Champion を固定します。

### 入力・出力・既定値・依存先（#473）

- 入力: 固定の特徴 schema（仕様不足）。学習データ（対局単位で分割。出所は [TRAINING_DATA_SOURCES_V1](../training/TRAINING_DATA_SOURCES_V1.md)）。同じ予算の単位（仕様不足）。
- 出力: 合法手 1 手（`best_move`）。固定した評価式（Champion）の出力形式は仕様不足（#473）。
- 既定値と理由: 個体数、世代数、木の深さ、変異と交叉の確率は Issue に無く、仕様不足（#473）。
- 依存先: 評価器の基底 `tools/alpha_beta/include/kadoka/alpha_beta/alpha_beta_search.hpp` の `Evaluator`、合法手 `engine/include/kadoka/movegen.hpp`。
- 仕様不足: 特徴の集合、AST の文法、保護演算の定義、fitness の予算の単位、Champion の固定方法（#473）。

### 承認

- 承認日: 未承認

## pure_minimax（#473）

### 目的

- 固定深さで全合法手を読む minimax です。枝刈りはしません（#473 第6次の追加照合）。

### 着手（#493 の初期設計）

固定深さで全合法手を列挙し、手番を反転した negamax と葉評価で選びます。小木の正解 fixture で試験します。

### 入力・出力・既定値・依存先（#473）

- 入力: 局面と履歴（共通）。深さ（仕様不足）。葉評価の評価器（仕様不足）。
- 出力: `SearchResult`（共通）の `best_move`。`score_cp` は手番側の視点（共通）。`nodes` と `depth` は共通の形（#473）。
- 既定値と理由: 深さは Issue に無く、仕様不足（#473）。
- 依存先: Core（`movegen.hpp`、`terminal.hpp`、`position.hpp` の `after_move`）。既存の negamax は `tools/alpha_beta/src/alpha_beta_search.cpp` にありますが、αβ 枝刈り付きです。枝刈りなしの版と統合するかは #473 で判定します（#473 第6次は Negamax を Minimax の等価実装として扱います）。
- 仕様不足: 深さ、葉評価器の具体名、小木の正解 fixture の所在（リポジトリに実体は無く、`doc/development/PURE_43_CANDIDATE_SPEC.md` の表記のみです）（#473）。

### 承認

- 承認日: 未承認

## pure_alpha_beta（#473）

### 目的

- 同じ評価器と深さで αβ 枝刈りをする個体です。PVS はプリセットとして扱います（#473 第6次の追加照合）。

### 着手（#493 の初期設計）

同じ葉評価と深さで αβ 枝刈りをします。minimax と結果が一致することと、node 数の比較を試験します。

### 入力・出力・既定値・依存先（#473）

- 入力: 局面と履歴（共通）。深さ（仕様不足）。葉評価の評価器（仕様不足）。
- 出力: `SearchResult`（共通）。`nodes` は枝刈り後の消費量（共通）。
- 既定値と理由: 深さ、move ordering、PVS と NegaScout の preset の値は Issue に無く、仕様不足（#473）。
- 依存先: 既存の αβ 探索 `tools/alpha_beta`（`include/kadoka/alpha_beta/alpha_beta_search.hpp` の `Evaluator` と `MaterialEvaluator`、`src/alpha_beta_search.cpp` の `negamax`、設計書 [ALPHA_BETA_SEARCH_V1](../ai/tree/ALPHA_BETA_SEARCH_V1.md)）。既存の αβ と同一かを統合判定する必要があります（#473）。
- 仕様不足: 深さ、葉評価器の具体名（`MaterialEvaluator` か `KingSafetyEvaluator` か）、PVS と NegaScout の preset の値、統合判定の結論（#473）。

### 承認

- 承認日: 未承認

## pure_mcts_uct（#473）

### 目的

- ランダム rollout と UCT による探索です。学習はしません（#473 第6次の追加照合）。

### 着手（#493 の初期設計）

評価は Q + c√(ln N / n) です。未訪問の手を優先し、random rollout を使います。根では訪問数が最大の手を選びます。

### 入力・出力・既定値・依存先（#473）

- 入力: 局面と履歴（共通）。`SearchLimits` の `node_limit` と `time_limit`（共通）。rollout の千日手判定に履歴を使います。
- 出力: 根の訪問数が最大の合法手（`best_move`）。`score_cp` を Q 値からどう作るかは仕様不足（#473）。
- 既定値と理由: c、rollout の上限、予算の配分は Issue に無く、仕様不足（#473）。
- 依存先: Core（`movegen.hpp`、`terminal.hpp` の `adjudicate_terminal_position`、`repetition.hpp` の `adjudicate_repetition`）。既存の rollout 探索 `tools/pure_flat_monte_carlo`（木を使わない版）と規則が重なるため、統合判定が必要です（#473）。
- 仕様不足: c の値、rollout の方策（一様か）と打ち切り、木の再利用の有無、`score_cp` の定義、同点の規則（#473）。

### 承認

- 承認日: 未承認

## pure_mcts_puct（#473）

### 目的

- 固定の policy と value の prior を使う PUCT です（#473 第6次の追加照合）。

### 着手（#493 の初期設計）

評価は Q + cP√N / (1 + n) です。固定の PV model を使い、合法手の prior を再正規化します。根では訪問数が最大の手を選びます。

### 入力・出力・既定値・依存先（#473）

- 入力: 局面と履歴（共通）。固定の PV model（`model_id`）。合法手の mask。
- 出力: 根の訪問数が最大の合法手（`best_move`）。`score_cp` の定義は仕様不足（#473）。
- 既定値と理由: c、固定する model の版、予算は Issue に無く、仕様不足（#473）。
- 依存先: PV の型 `tools/learning_core/models.py`（`ResNetPV`、`TransformerPV`、`ResidualMLPPV`）、合法手 `engine/include/kadoka/movegen.hpp`。
- 仕様不足: 固定する PV model（`model_id`）、c、prior の温度、value の符号規約（手番側の視点か）（#473）。

### 承認

- 承認日: 未承認

## pure_proof_number_search（#473）

### 目的

- 勝敗の命題に対する証明数探索です。DFPN はプリセットとして扱います（#473 第6次の追加照合）。

### 着手（#493 の初期設計）

OR ノードは min と sum、AND ノードは sum と min で更新します。証明が未確定なら通常の評価を fallback にします。証明は checker で検査します。

### 入力・出力・既定値・依存先（#473）

- 入力: 局面と履歴（共通）。勝敗の命題（仕様不足）。fallback の通常評価（仕様不足）。
- 出力: 証明済みの手、または fallback の合法手（`best_move`）。証明数と反証数を `info` に入れるかは仕様不足（#473）。
- 既定値と理由: 探索の上限、DFPN の preset（閾値の値）は Issue に無く、仕様不足（#473）。
- 依存先: Core（`movegen.hpp`、`terminal.hpp` の `adjudicate_terminal_position`）。fallback の評価器として `tools/alpha_beta` の `MaterialEvaluator`（選択は仕様不足）。証明 checker の既存部品は未確認です。
- 仕様不足: 証明の対象（勝ちの定義と、千日手と打ち切りの扱い）、fallback の評価器、DFPN の preset、checker の実装の所在（#473）。

### 承認

- 承認日: 未承認

## pure_evaluation（#473）

### 目的

- 手作りの静的評価による個体です（#473 第6次の追加照合。既存 #206 と照合）。

### 着手（#493 の初期設計）

固定の特徴重みで評価し、全合法後継の負評価の最大を選びます。

### 入力・出力・既定値・依存先（#473）

- 入力: 局面（共通）。固定の特徴重み（仕様不足）。
- 出力: 全合法後継の負評価が最大の合法手（`best_move`）。`score_cp` の定義は仕様不足（#473）。
- 既定値と理由: 特徴の重みは Issue に値が無く、仕様不足（#473）。
- 依存先: 合法手 `engine/include/kadoka/movegen.hpp`、`position.hpp` の `after_move`。既存の手作り評価 `tools/alpha_beta` の `MaterialEvaluator`（駒の価値）、`KingSafetyEvaluator`、`evaluation_terms.hpp` の項。#206 との統合判定が必要です（#473）。
- 仕様不足: 特徴の一覧、重みの値、#206 との統合判定（#473）。

### 承認

- 承認日: 未承認

## pure_policy（#473）

### 目的

- 標準 policy の合法手 argmax による個体です（#473 第6次の追加照合）。

### 着手（#493 の初期設計）

合法 mask をかけた後の logit の argmax を選びます。同点は seed で決めます。教師分類で学習します。

### 入力・出力・既定値・依存先（#473）

- 入力: 局面（共通）。合法手の mask（`movegen.hpp`）。学習済みの policy（仕様不足）。
- 出力: 合法手 1 手（`best_move`）。`score_cp` の定義は仕様不足（#473）。
- 既定値と理由: seed、モデルの寸法、学習率は Issue に無く、仕様不足（#473）。
- 依存先: 合法手 `engine/include/kadoka/movegen.hpp`。policy head を持つ `tools/learning_core/models.py`（`ResNetPV` の `policy`）。教師データは [TRAINING_DATA_SOURCES_V1](../training/TRAINING_DATA_SOURCES_V1.md) の出所に従います。
- 仕様不足: seed の既定値、モデルの寸法、学習率、教師データの出所（#473）。

### 承認

- 承認日: 未承認

## pure_value（#473）

### 目的

- 各合法後継の value を最大にする個体です（#473 第6次の追加照合）。

### 着手（#493 の初期設計）

後継局面の value の負値の最大を選びます。対局結果を回帰して学習します。

### 入力・出力・既定値・依存先（#473）

- 入力: 局面と合法後継（`movegen.hpp`、`position.hpp` の `after_move`）。学習済みの value（仕様不足）。
- 出力: 後継の負 value が最大の合法手（`best_move`）。`score_cp` の定義は仕様不足（#473）。
- 既定値と理由: 回帰の損失、モデルの寸法は Issue に無く、仕様不足（#473）。
- 依存先: `tools/learning_core/models.py` の value head（`ResNetPV` の `value`）。対局結果の既存部品 `tools/match_result_store`。
- 仕様不足: value の目標（勝敗の 1、0、-1 か別の値か）、符号規約、回帰の損失（#473）。

### 承認

- 承認日: 未承認

## pure_policy_value（#473）

### 目的

- 標準の PV と固定の選択規則による個体です。探索はしません（#473 第6次の追加照合）。

### 着手（#493 の初期設計）

固定の PV model を使います。policy で候補の順を決め、value で選びます。探索は使いません。

### 入力・出力・既定値・依存先（#473）

- 入力: 局面と履歴（共通）。固定の PV model（`model_id`）。
- 出力: 合法手 1 手（`best_move`）。`score_cp` の定義は仕様不足（#473）。
- 既定値と理由: 候補の上位数、固定する model の版は Issue に無く、仕様不足（#473）。
- 依存先: PV の型 `tools/learning_core/models.py`（`ResNetPV`、`TransformerPV`、`ResidualMLPPV`）、合法手 `engine/include/kadoka/movegen.hpp`。
- 仕様不足: policy で候補を絞る上位数、value で選ぶ規則（最大 value か）、固定する model の版（#473）。

### 承認

- 承認日: 未承認

## pure_tree（#473）

### 目的

- 永続の木構造による対局個体です。出典は #12 です（#473 第6次の追加照合。`PURE_TREE_V1` と照合）。

### 着手（#493 の初期設計）

履歴 key を付けた node と edge の統計を持ちます。保存は atomic にします。空の木のときは fallback を使います。

### 入力・出力・既定値・依存先（#473）

- 入力: 局面と履歴（共通）。履歴 key。木のファイル（形式は `PURE_TREE_V1`）。
- 出力: 統計から選んだ合法手（`best_move`）。統計からの選び方は仕様不足（#473）。
- 既定値と理由: 空の木の fallback の手、保存の間隔は Issue に無く、仕様不足（#473）。
- 依存先: 永続形式 [PURE_TREE_V1](../ai/tree/PURE_TREE_V1.md)、既存の実装 `tools/pure_tree`（include と src）、合法手 `engine/include/kadoka/movegen.hpp`。
- 仕様不足: 対局個体としての Engine と Registry の定義、fallback の手、統計からの選択規則、#12 と既存実装の統合判定（#473）。

### 承認

- 承認日: 未承認

## pure_random_avoid（#473）

### 目的

- 既存 #207 の悪手除外ランダムです。#473 第6次と第7次で維持します。

### 着手（#493 の初期設計）

悪手の閾値以内の手から一様に選びます。閾値以内の手がなければ、最小の badness の手を選びます。

### 入力・出力・既定値・依存先（#473）

- 入力: 局面（共通）。合法手ごとの badness（`tools/bad_move_evaluator` の交換可能な I/F）。閾値（仕様不足）。
- 出力: 閾値以内の合法手 1 手（`best_move`）。閾値以内の手がない場合は最小 badness の手（#493）。
- 既定値と理由: 悪手の閾値は Issue に無く、仕様不足（#473）。
- 依存先: 悪手評価 `tools/bad_move_evaluator/include/kadoka/bad_move/bad_move_evaluator.hpp`、悪手ラベルの設計 [BAD_MOVE_LABEL_GENERATOR_V1](../training/BAD_MOVE_LABEL_GENERATOR_V1.md)、合法手 `engine/include/kadoka/movegen.hpp`。
- 仕様不足: 閾値、badness を出す評価器の具体名、#207 との統合判定（#493）。

### 承認

- 承認日: 未承認

## pure_td_lambda（#473）

### 目的

- 自己対局の TD 誤差で value を更新する個体です（#473 第6次の追加照合）。

### 着手（#493 の初期設計）

V(s) の更新に eligibility trace を使います。手番の符号を揃え、終局で reset します。

### 入力・出力・既定値・依存先（#473）

- 入力: 自己対局の局面系列（生成対局、仕様不足）。値関数の表現（仕様不足）。
- 出力: 合法手 1 手（`best_move`）。V を使う選択規則は仕様不足（#473）。
- 既定値と理由: λ、学習率、割引率は Issue に無く、仕様不足（#473）。
- 依存先: 合法手と終局 `engine/include/kadoka/movegen.hpp`、`terminal.hpp`、`position.hpp` の `after_move`。学習の基盤 `tools/learning_core/trainer.py`。生成対局の規則は [TRAINING_DATA_SOURCES_V1](../training/TRAINING_DATA_SOURCES_V1.md)。
- 仕様不足: λ、学習率、割引率、値関数の表現（表か関数近似か）、終局時の報酬（#473）。

### 承認

- 承認日: 未承認

## pure_q_learning（#473）

### 目的

- off-policy で最大の Q を target にする個体です（#473 第6次の追加照合）。

### 着手（#493 の初期設計）

Q(s,a) を、報酬と相手の手番の負の max Q で更新します。合法 mask をかけます。

### 入力・出力・既定値・依存先（#473）

- 入力: 状態、行動、報酬、次状態の遷移（自己対局の生成データ、仕様不足）。合法手の mask。
- 出力: 合法手のうち Q が最大の手（`best_move`）。`score_cp` の定義は仕様不足（#473）。
- 既定値と理由: 学習率、割引率、探索率は Issue に無く、仕様不足（#473）。
- 依存先: 合法手と終局 `engine/include/kadoka/movegen.hpp`、`terminal.hpp`。学習の基盤 `tools/learning_core/trainer.py`。データの出所 [TRAINING_DATA_SOURCES_V1](../training/TRAINING_DATA_SOURCES_V1.md)。
- 仕様不足: Q の表現（表か関数近似か）、報酬の定義、学習率と割引率、相手の手番の扱い（#473）。

### 承認

- 承認日: 未承認

## pure_sarsa（#473）

### 目的

- on-policy で次に選んだ行動の Q を target にする個体です（#473 第6次の追加照合）。

### 着手（#493 の初期設計）

実際に選んだ次の手の Q を target にします。episode の中では方策を固定します。

### 入力・出力・既定値・依存先（#473）

- 入力: 状態、行動、報酬、次状態、次行動の遷移（仕様不足）。合法手の mask。
- 出力: 合法手のうち Q が最大の手（`best_move`）。`score_cp` の定義は仕様不足（#473）。
- 既定値と理由: 学習率、割引率、episode 内で方策を固定する方式は Issue に無く、仕様不足（#473）。
- 依存先: 合法手と終局 `engine/include/kadoka/movegen.hpp`、`terminal.hpp`。学習の基盤 `tools/learning_core/trainer.py`。データの出所 [TRAINING_DATA_SOURCES_V1](../training/TRAINING_DATA_SOURCES_V1.md)。
- 仕様不足: Q の表現、報酬の定義、学習率と割引率、固定する方策の定義（#473）。

### 承認

- 承認日: 未承認

## pure_dqn（#473）

### 目的

- 離散の合法手 mask 付きの深層 Q による個体です（#473 第6次の追加照合）。

### 着手（#493 の初期設計）

合法 mask 付きの Q head を使います。replay と target network を持ち、terminal を mask します。

### 入力・出力・既定値・依存先（#473）

- 入力: 局面（学習型の特徴 schema、仕様不足）。合法手の mask。replay（仕様不足）。
- 出力: mask 後の Q が最大の合法手（`best_move`）。`score_cp` の定義は仕様不足（#473）。
- 既定値と理由: replay の容量、target network の更新の間隔、学習率、割引率は Issue に無く、仕様不足（#473）。
- 依存先: 合法手 `engine/include/kadoka/movegen.hpp`。`tools/learning_core/models.py` の `ResNetPV` は policy と value の 2 head で、Q head は無いため新規に作ります。学習の基盤 `tools/learning_core/trainer.py`、`dataset_stream.py`。
- 仕様不足: 特徴 schema、Q head の行動の表現（手の index 化）、replay と target の既定値（#473）。

### 承認

- 承認日: 未承認

## pure_reinforce（#473）

### 目的

- Monte Carlo の policy gradient による個体です（#473 第6次の追加照合）。

### 着手（#493 の初期設計）

対局の return と log policy の勾配を使います。合法 mask をかけ、baseline は preset ごとに決めます。

### 入力・出力・既定値・依存先（#473）

- 入力: 対局の return（勝敗、仕様不足）。局面（学習型の特徴、仕様不足）。合法手の mask。
- 出力: policy から選んだ合法手（`best_move`）。サンプリングか argmax かは仕様不足（#473）。
- 既定値と理由: baseline の種類と値、学習率、割引率は Issue に無く、仕様不足（#473）。
- 依存先: 合法手 `engine/include/kadoka/movegen.hpp`。policy head を持つ `tools/learning_core/models.py`、学習の基盤 `tools/learning_core/trainer.py`。対局の出所 [TRAINING_DATA_SOURCES_V1](../training/TRAINING_DATA_SOURCES_V1.md)。
- 仕様不足: baseline の種類と値、return の定義、学習率、サンプリングか argmax か（#473）。

### 承認

- 承認日: 未承認

## pure_actor_critic（#473）

### 目的

- 標準の advantage actor critic による個体です（#473 第6次の追加照合）。

### 着手（#493 の初期設計）

policy の損失は advantage を使います。critic は TD target で学習します。entropy は設定で決めます。

### 入力・出力・既定値・依存先（#473）

- 入力: 局面（学習型の特徴、仕様不足）。合法手の mask。遷移データ（仕様不足）。
- 出力: policy から選んだ合法手（`best_move`）。選び方は仕様不足（#473）。
- 既定値と理由: entropy の係数、学習率、割引率、TD の step 数は Issue に無く、仕様不足（#473）。
- 依存先: `tools/learning_core/models.py` の PV（`ResNetPV` の `policy` と `value`）、合法手 `engine/include/kadoka/movegen.hpp`、学習の基盤 `tools/learning_core/trainer.py`。
- 仕様不足: entropy の係数、advantage の推定方法（GAE か単純な差か）、TD の step 数（#473）。

### 承認

- 承認日: 未承認

## pure_ppo（#473）

### 目的

- clipped policy objective による個体です（#473 第6次の追加照合）。

### 着手（#493 の初期設計）

古い policy との比率を clip します。GAE を使い、合法 mask をかけ、固定した rollout の batch で学習します。

### 入力・出力・既定値・依存先（#473）

- 入力: 固定した rollout の batch（仕様不足）。古い policy の checkpoint。合法手の mask。
- 出力: policy から選んだ合法手（`best_move`）。選び方は仕様不足（#473）。
- 既定値と理由: clip の幅、GAE の λ、epoch 数、batch の大きさ、学習率は Issue に無く、仕様不足（#473）。
- 依存先: `tools/learning_core/models.py` と `trainer.py`、checkpoint 保存 `tools/checkpoint_store`（古い policy の固定に使う想定）、合法手 `engine/include/kadoka/movegen.hpp`。
- 仕様不足: clip の幅、GAE の λ、rollout の長さ、epoch 数（#473）。

### 承認

- 承認日: 未承認

## pure_supervised_policy（#473）

### 目的

- 棋譜の教師あり着手分類による個体です（#473 第6次の追加照合）。

### 着手（#493 の初期設計）

教師の着手で交差エントロピーを最小化します。対局単位で split し、合法 mask をかけ、top-k 精度を測ります。

### 入力・出力・既定値・依存先（#473）

- 入力: 教師の着手（棋譜の出所が必要）、局面（学習型の特徴、仕様不足）、合法手の mask。
- 出力: mask 後の最大の合法手（`best_move`）。top-k 精度は学習の評価指標です（`info` へ入れるかは仕様不足）（#473）。
- 既定値と理由: k の値、学習率、batch の大きさは Issue に無く、仕様不足（#473）。
- 依存先: `tools/learning_core/models.py`（policy head）、対局単位の分割 `tools/dataset_split`、学習サンプルの既存形式 `tools/training_sample`、合法手 `engine/include/kadoka/movegen.hpp`。
- 仕様不足: 教師データの出所。[TRAINING_DATA_SOURCES_V1](../training/TRAINING_DATA_SOURCES_V1.md) は外部棋譜の手を「正解候補の一つ」とし、正解にしない規則のため、教師着手 CE との整合を決める必要があります（#473）。また k、学習率、特徴 schema（#473）。

### 承認

- 承認日: 未承認

## pure_cfr（#473）

### 目的

- 反実仮想 regret の更新による個体です。将棋での実用範囲を検証します（#473 第6次の追加照合）。

### 着手（#493 の初期設計）

regret matching と平均戦略を使います。将棋の抽象化を明示します。小木の regret matching を参照します。

### 入力・出力・既定値・依存先（#473）

- 入力: 局面と履歴（共通）。将棋の抽象化の定義（仕様不足）。反復回数（仕様不足）。
- 出力: 平均戦略から選んだ合法手（`best_move`）。サンプルか最大かは仕様不足（#473）。
- 既定値と理由: 反復回数、抽象化の粒度、割引の方式は Issue に無く、仕様不足（#473）。
- 依存先: 合法手 `engine/include/kadoka/movegen.hpp`。後悔の計算の既存部品 `tools/minimax_regret` は後悔の集約であり、regret matching の更新則ではありません（照合のみ）。小木の regret matching の実体はリポジトリに無く、所在は仕様不足です。
- 仕様不足: 将棋の抽象化（何を情報集合とするか）、反復回数、小木の参照先の所在（#473）。

### 承認

- 承認日: 未承認

## pure_muzero（#473）

### 目的

- latent の遷移と探索による個体です（#473 第6次の追加照合。#221 と照合）。

### 着手（#493 の初期設計）

representation、dynamics、prediction を持ちます。latent MCTS を使い、reward、value、policy の unroll 損失で学習します。

### 入力・出力・既定値・依存先（#473）

- 入力: 局面と履歴（共通）。学習データ（自己生成と外部棋譜を分け、対局単位で分割）。行動の表現（仕様不足）。
- 出力: latent MCTS の根で訪問数が最大の合法手（`best_move`）。`score_cp` の定義は仕様不足（#473）。
- 既定値と理由: unroll の長さ、latent の次元、MCTS の予算は Issue に無く、仕様不足（#473）。
- 依存先: `tools/learning_core/models.py` の PV の型は 3 種（`ResNetPV`、`TransformerPV`、`ResidualMLPPV`）のみで、dynamics と representation の head は無いため新規に作ります。合法手 `engine/include/kadoka/movegen.hpp`、`position.hpp` の `after_move`。
- 仕様不足: latent の次元、unroll の長さ、reward の定義、行動の表現（手の index 化）（#473）。

### 承認

- 承認日: 未承認

## pure_alphazero（#473）

### 目的

- 自己対局の PV 学習と MCTS による個体です（#473 第6次の追加照合）。

### 着手（#493 の初期設計）

自己対局の MCTS の訪問分布と終局結果を、PV の教師にします。

### 入力・出力・既定値・依存先（#473）

- 入力: 自己対局の局面、MCTS の訪問分布、終局結果（生成対局の出所は [TRAINING_DATA_SOURCES_V1](../training/TRAINING_DATA_SOURCES_V1.md)）。固定の checkpoint。
- 出力: PV を使う MCTS の根で訪問数が最大の合法手（`best_move`）。`score_cp` の定義は仕様不足（#473）。
- 既定値と理由: MCTS の予算、c_puct、訪問分布の温度、自己対局の数は Issue に無く、仕様不足（#473）。
- 依存先: PV の型 `tools/learning_core/models.py`、合法手と終局 `engine/include/kadoka/movegen.hpp`、`terminal.hpp`、`repetition.hpp`。`pure_mcts_puct` との差は学習の有無です（統合判定は #473）。
- 仕様不足: MCTS の予算、c_puct、温度、自己対局の数（#473）。

### 承認

- 承認日: 未承認

## pure_expert_iteration（#473）

### 目的

- 探索の教師と方策を反復する個体です（#473 第6次の追加照合）。

### 着手（#493 の初期設計）

固定した expert で探索し、教師を生成します。student を学習し、次の世代の expert にします。

### 入力・出力・既定値・依存先（#473）

- 入力: 固定した expert の探索結果（expert の具体名は仕様不足）。局面と履歴（共通）。student の特徴 schema（仕様不足）。
- 出力: student が選んだ合法手（`best_move`）。次の世代の expert の定義は仕様不足（#473）。
- 既定値と理由: 世代数、教師の探索予算、student の寸法は Issue に無く、仕様不足（#473）。
- 依存先: 探索の expert の候補として `tools/alpha_beta`（`negamax`）。学習の基盤 `tools/learning_core/trainer.py`、世代ごとの checkpoint の固定 `tools/checkpoint_store`、データの出所 [TRAINING_DATA_SOURCES_V1](../training/TRAINING_DATA_SOURCES_V1.md)。
- 仕様不足: expert の具体名、世代の切り替え条件、教師データの出所（#473）。

### 承認

- 承認日: 未承認

## pure_nnue（#473）

### 目的

- 増分のニューラル評価による個体です（#473 第6次の追加照合。#244 と照合）。

### 着手（#493 の初期設計）

差分の accumulator を使い、整数推論をします。全再計算と結果が一致することを確かめます。

### 入力・出力・既定値・依存先（#473）

- 入力: 局面（差分更新の前後の局面）。学習済みの重み（仕様不足）。標準探索の器（仕様不足）。
- 出力: 探索器の `SearchResult`（共通）の `best_move`。評価値は整数推論の結果です（`score_cp` の換算は仕様不足）（#473）。
- 既定値と理由: 量子化の bit 数、accumulator の次元、スケールは Issue に無く、仕様不足（#473）。
- 依存先: 差分更新の起点 `engine/include/kadoka/position.hpp` の `after_move`、合法手 `movegen.hpp`。リポジトリ内に NNUE の推論の実装は無く、`tools/engine_installer/engines_manifest.json` の外部評価関数の記述のみです（git grep で確認）。
- 仕様不足: 特徴の定義、量子化の方式、重みの学習データ、#244 との統合判定（#473）。

### 承認

- 承認日: 未承認

## pure_median_rank_random（#473）

### 目的

- 評価順位の中央値帯から一様に選ぶ個体です。由来は #354 で、第5次は常設除外、第7次で復活しました。

### 着手（#493 の初期設計）

評価順位の中央値の K 手から一様に選びます。偶数の場合と同点の規約を決めます。

### 入力・出力・既定値・依存先（#473）

- 入力: 局面（共通）。合法手の評価順位（評価器の具体名は仕様不足）。K（仕様不足）。
- 出力: 中央値帯から一様に選んだ合法手（`best_move`）。
- 既定値と理由: K、偶数の規約、同点の規約は Issue に無く、仕様不足（#473）。第7次は `median_band_k5` を中央値順位方式の設定として統合すると書きますが、k=5 を既定値として採るかは未決です（#473）。
- 依存先: 合法手 `engine/include/kadoka/movegen.hpp`。静的評価 `tools/alpha_beta` の `MaterialEvaluator`（選択は仕様不足）。既存の選択器 `tools/move_selector`（`TopKSelector`、`NearBestRandomizer`）と役割が近いため、統合判定が必要です（#473）。
- 仕様不足: 評価器、K、偶数と同点の規約、`median_band_k5` との統合の結論（#473）。

### 承認

- 承認日: 未承認

## pure_median_score_random（#473）

### 目的

- 評価値の中央値から距離の近い K 手を選ぶ個体です。由来は #354 で、順位帯とは別の分布です。第7次で復活しました。

### 着手（#493 の初期設計）

評価値の中央値から距離の近い K 手から一様に選びます。尺度は固定します。

### 入力・出力・既定値・依存先（#473）

- 入力: 局面（共通）。合法手の評価値（評価器の具体名は仕様不足）。K と尺度（仕様不足）。
- 出力: 中央値に近い K 手から一様に選んだ合法手（`best_move`）。
- 既定値と理由: K と尺度は Issue に無く、仕様不足（#473）。
- 依存先: 合法手 `engine/include/kadoka/movegen.hpp`。静的評価 `tools/alpha_beta` の `MaterialEvaluator`（選択は仕様不足）。照合先として #354 の Issue 本文（統合判定は #493 の表による）。
- 仕様不足: 評価器、K、尺度（評価値の単位）、#354 との統合判定（#473）。

### 承認

- 承認日: 未承認

## pure_topk_random（#473）

### 目的

- 評価の上位 K 手から一様に選ぶ個体です。由来は #207 と #352 で、第7次で復活しました。

### 着手（#493 の初期設計）

評価の上位 K 合法手から一様に選びます。K=1 と全手で試験します。

### 入力・出力・既定値・依存先（#473）

- 入力: 局面（共通）。合法手の評価（評価器の具体名は仕様不足）。K（仕様不足）。
- 出力: 上位 K 手から一様に選んだ合法手（`best_move`）。
- 既定値と理由: K は Issue に無く、仕様不足（#473）。K=1 と全手は試験条件で、既定値ではありません。
- 依存先: 合法手 `engine/include/kadoka/movegen.hpp`。既存の `tools/move_selector` の `TopKSelector`（`include/kadoka/move_selector/move_selector.hpp`）と役割が重なるため、統合判定が必要です（#473）。
- 仕様不足: K、評価器、`TopKSelector` との統合判定（#473）。

### 承認

- 承認日: 未承認

## pure_rank_sampling（#473）

### 目的

- 順位に依存する分布による個体です。由来は #207 と #352 で、第7次で復活しました。

### 着手（#493 の初期設計）

順位 r の重み 1/r を正規化して選びます。同順位には同じ重みを与えます。

### 入力・出力・既定値・依存先（#473）

- 入力: 局面（共通）。合法手の順位（評価器の具体名と順位の付け方は仕様不足）。
- 出力: 重みに従って選んだ合法手（`best_move`）。
- 既定値と理由: 重みの式は #493 で 1/r と決まっており、定数はありません。同順位の扱いは #493 の規則に従います（#473）。
- 依存先: 合法手 `engine/include/kadoka/movegen.hpp`。評価器（仕様不足）。既存の選択器 `tools/move_selector`。第5次の横断比較は `pure_softmax_move_sampling` と統合しない方針です（評価差と順位差は別の分布、#473）。
- 仕様不足: 評価器、順位の付け方（同点の扱い）、統合判定の結論（#473）。

### 承認

- 承認日: 未承認

## pure_uncertainty_random（#473）

### 目的

- 不確実性に依存した抽出による個体です。由来は #207 と #352 で、第7次で復活しました。

### 着手（#493 の初期設計）

ensemble の分散などの非負の不確実性で重み付けします。全部が 0 のときは一様にします。

### 入力・出力・既定値・依存先（#473）

- 入力: 局面（共通）。合法手ごとの不確実性（ensemble の構成は仕様不足）。
- 出力: 不確実性で重み付けして選んだ合法手（`best_move`）。
- 既定値と理由: 不確実性の定義と ensemble の数は Issue に無く、仕様不足（#473）。
- 依存先: 合法手 `engine/include/kadoka/movegen.hpp`。既存の `tools/confidence_scorer` の `uncertainty` は信頼度の補数で、ensemble の分散ではないため使えません（照合の結果）。
- 仕様不足: ensemble の構成、分散の種類、重みの式（#493 の「等」の範囲）（#473）。

### 承認

- 承認日: 未承認

## pure_random_branch_point（#473）

### 目的

- 探索の分岐点でのランダム化による個体です。由来は #207 と #352 で、第7次で復活しました。

### 着手（#493 の初期設計）

探索中の指定した ply や分岐で、seed 付きで抽出します。根の選択とは区別します。

### 入力・出力・既定値・依存先（#473）

- 入力: 局面（共通）。探索中の指定した ply（仕様不足）。seed（仕様不足）。
- 出力: 指定した分岐での選択と、根の合法手（`best_move`）。根の手の選び方は仕様不足（#473）。
- 既定値と理由: 指定 ply、seed、分岐での抽出数は Issue に無く、仕様不足（#473）。
- 依存先: 探索の分岐点として `tools/alpha_beta/src/alpha_beta_search.cpp` の `negamax`、合法手 `engine/include/kadoka/movegen.hpp`。
- 仕様不足: 指定 ply、分岐点の定義（どの局面を分岐点とするか）、根の選択との関係、seed（#473）。

### 承認

- 承認日: 未承認

## 候補別の設計不足一覧（#473）

- 状態: 第1版（文書のみ）。名前なし Pure 候補は [PURE_TECHNIQUE_AI_QUEUE.md](PURE_TECHNIQUE_AI_QUEUE.md) の59件を対象にする。
- 第2版（#473）: #474〜#489 の各節に「入力・出力・既定値・依存先（#473）」を追記した。根拠が Issue に無い既定値と、未定の項目は各節の「仕様不足」に書いた。
- 第3版（#473）: 第6次・第7次の既存43候補に、同じ形式の個別節を追加した（`pure_minimax` から `pure_random_branch_point`）。出典は Issue #473 の候補定義と、初期設計の [名前なし43候補の実装着手仕様](PURE_43_CANDIDATE_SPEC.md)（#493）。既定値は Issue に根拠が無いため、すべて仕様不足として書いた。
- 照合の方法: 各候補の識別子を `doc/` 全体で検索し、個別の設計節または設計文書があるかを見た。FIRST_LEAGUE_ROSTER.md と AI_BUILD_QUEUE.md は名簿・台帳なので、設計ありとは数えない。
- 件数: 設計節が本文書にある候補は59件（#474〜#489 の16件と、第6次・第7次の43件）。43件の節は、Issue [#473](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/473) の候補定義と [#493](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/493) の初期設計から書いた。確定した設計ではない（#473）。
- 例外: `pure_tree` は永続木構造の設計（PURE_TREE_V1.md）がある。対局個体としての節は無い（#473）。
- 未完了: 上の表の「対応」が #473 の行は、統合判定（既存部品との同一性）と Issue 追記が未完了である。個別節は 59 件すべてに書いた（#473）。
- 統合の判定: 353件の台帳（Issue #473 本文）の重複排除と、名前付きAIとの照合は、この文書では行わない（#473）。

| 識別子 | 由来 Issue | 既存の個別設計 | 不足している項目 | 対応 |
| --- | --- | --- | --- | --- |
| `pure_actor_critic` | - | 本文書の `pure_actor_critic` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_alpha_beta` | - | 本文書の `pure_alpha_beta` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_alphazero` | - | 本文書の `pure_alphazero` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_beam_search` | #474 | 本文書の #474 節 | なし。承認は未承認 | 各Issue（統合の確認は #473） |
| `pure_best_first_search` | #482 | 本文書の #482 節 | 個別設計は確定済み。残りは本文書の欠落リストで管理 | #473（統合の確認のみ） |
| `pure_cfr` | - | 本文書の `pure_cfr` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_cma_es` | #486 | 本文書の #486 節 | 着手・学習設計と比較・完了条件の節がIssue本文に無い | #473（#486 へ節を追記） |
| `pure_continual_learning` | #317 | 本文書の `pure_continual_learning` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_cross_entropy_method` | #487 | 本文書の #487 節 | 着手・学習設計と比較・完了条件の節がIssue本文に無い | #473（#487 へ節を追記） |
| `pure_decision_transformer` | #317 | 本文書の `pure_decision_transformer` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_decision_tree` | #476 | 本文書の #476 節 | なし。承認は未承認 | 各Issue（統合の確認は #473） |
| `pure_dqn` | - | 本文書の `pure_dqn` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_episodic_memory` | #317 | 本文書の `pure_episodic_memory` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_epsilon_greedy` | #207 #352 | 本文書の `pure_epsilon_greedy` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_evaluation` | #206 | 本文書の `pure_evaluation` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_exp3` | #489 | 本文書の #489 節 | 着手・学習設計と比較・完了条件の節がIssue本文に無い | #473（#489 へ節を追記） |
| `pure_expert_iteration` | - | 本文書の `pure_expert_iteration` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_flat_monte_carlo` | #475 | 本文書の #475 節 | なし。承認は未承認 | 各Issue（統合の確認は #473） |
| `pure_genetic_programming_evaluator` | #319 | 本文書の `pure_genetic_programming_evaluator` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_gradient_boosting` | #478 | 本文書の #478 節 | なし。承認は未承認 | 各Issue（統合の確認は #473） |
| `pure_information_gain_search` | #317 | 本文書の `pure_information_gain_search` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_knn` | #480 | 本文書の #480 節 | なし。承認は未承認 | 各Issue（統合の確認は #473） |
| `pure_mcts_puct` | - | 本文書の `pure_mcts_puct` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_mcts_uct` | - | 本文書の `pure_mcts_uct` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_median_rank_random` | #354 | 本文書の `pure_median_rank_random` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_median_score_random` | #354 | 本文書の `pure_median_score_random` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_meta_learning` | #317 | 本文書の `pure_meta_learning` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_minimax` | - | 本文書の `pure_minimax` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_muzero` | #221 | 本文書の `pure_muzero` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_naive_bayes` | #481 | 本文書の #481 節 | なし。承認は未承認 | 各Issue（統合の確認は #473） |
| `pure_nnue` | #244 | 本文書の `pure_nnue` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_novelty_search` | #317 | 本文書の `pure_novelty_search` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_policy` | - | 本文書の `pure_policy` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_policy_value` | - | 本文書の `pure_policy_value` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_ppo` | - | 本文書の `pure_ppo` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_proof_number_search` | - | 本文書の `pure_proof_number_search` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_q_learning` | - | 本文書の `pure_q_learning` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_quality_diversity` | #317 | 本文書の `pure_quality_diversity` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_random_avoid` | #207 | 本文書の節（#207 と照合）。学習データ文書は言及のみ | 節は追加済み。#207 との統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_random_branch_point` | #207 #352 | 本文書の `pure_random_branch_point` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_random_forest` | #477 | 本文書の #477 節 | なし。承認は未承認 | 各Issue（統合の確認は #473） |
| `pure_rank_sampling` | #207 #352 | 本文書の `pure_rank_sampling` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_reinforce` | - | 本文書の `pure_reinforce` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_sarsa` | - | 本文書の `pure_sarsa` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_simulated_annealing` | #484 | 本文書の #484 節 | 個別設計は確定済み。残りは本文書の欠落リストで管理 | #473（統合の確認のみ） |
| `pure_softmax_move_sampling` | #207 #352 | 本文書の `pure_softmax_move_sampling` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_ssstar` | #483 | 本文書の #483 節 | 着手・学習設計と比較・完了条件の節がIssue本文に無い | #473（#483 へ節を追記） |
| `pure_successor_features_gpi` | #317 | 本文書の `pure_successor_features_gpi` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_supervised_policy` | - | 本文書の `pure_supervised_policy` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_svm` | #479 | 本文書の #479 節 | なし。承認は未承認 | 各Issue（統合の確認は #473） |
| `pure_tabu_search` | #485 | 本文書の #485 節 | 個別設計は確定済み。残りは本文書の欠落リストで管理 | #473（統合の確認のみ） |
| `pure_td_lambda` | - | 本文書の `pure_td_lambda` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_thompson_sampling` | #488 | 本文書の #488 節 | 個別設計は確定済み。残りは本文書の欠落リストで管理 | #473（統合の確認のみ） |
| `pure_topk_random` | #207 #352 | 本文書の `pure_topk_random` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_trajectory_transformer` | #317 | 本文書の `pure_trajectory_transformer` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_tree` | #12 | 永続形式の設計（PURE_TREE_V1.md）と本文書の節 | 節は本文書に追加済み。統合判定（#12）は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_uncertainty_random` | #207 #352 | 本文書の `pure_uncertainty_random` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_uniform_random` | #207 #352 | 本文書の `pure_uniform_random` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
| `pure_value` | - | 本文書の `pure_value` 節（#473） | 節は追加済み。仕様不足は節に記載。統合判定は未完了 | #473（統合判定と Issue 追記は未完了） |
