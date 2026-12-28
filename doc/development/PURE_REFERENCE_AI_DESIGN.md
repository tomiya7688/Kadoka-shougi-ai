# 名前なし手法単体AI（Reference AI）の個別設計

- 状態: 現行
- 最終確認日: 2026-12-28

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
- Registry 登録 helper（確定）: `make_thompson_participant` と `register_thompson_participant`（`tools/pure_thompson/include/kadoka/thompson/thompson_league.hpp`）。登録方法は #485（`make_pure_tabu_participant`）と同じく、`best::compute_config_hash` で `search_config_hash`（seed・default_node_limit・max_rollout_plies・score_scale_cp・事前分布 Beta(1,1)・千日手方式・未完了の扱い（#541で追加。4 方式の名前））、`orchestrator_config_hash`、`time_control_config_hash` を作り、`best::participant_id` で ID を生成する。#486 の cma_es は学習済み個体のため `experimental`・`full` だが、本手法は学習しないため #485 と同じ `classical`・`raw` を選んだ。退けた案: 学習型と同じ `experimental`（学習記録を持たず、分類が不正確になるため）。
- 対局ハーネス登録（確定）: `run_thompson_league`（同ヘッダ）。#486 の `run_league` と同じ登録先で、個体を `ParticipantRegistry` へ登録し、`tools/ai_league` の `league::create_schedule`（先後バランス済み総当たり）の計画どおりに `runtime::run_headless_match` で対局し、対局ログを返す。ライブラリは `kadoka_shogi_league_scheduler` と `kadoka_shogi_runtime` に依存する。
- 中断 API（確定）: #486 の `PureCmaEsEngine` と同じ形で `request_cancel` / `clear_cancel` / `cancel_requested` を `ThompsonSamplingEngine` に持つ。旗は `std::atomic<bool>`。各試行の前と rollout の各手の前に確かめ、立っていれば `info` に `stop=cancel` を書いて、それまでの事後平均最大手（試行が無ければ合法 fallback）を返す。中断された rollout の報酬は更新に使わない。

### 欠落リスト（担当が実装前に書く）

1. 評価器（対照群）の具体名が Issue に無い。決定: 同一 Core の終局判定と、seed 付き一様ランダム合法手による rollout を評価器とする（#488）。
1. 予算の既定値（ノード数・時間・rollout 上限手数）が Issue に無い。Issue は「初期値は暫定 preset」とする。決定: 暫定 preset として定数で持ち、設定と一緒に記録する（#488）。
1. 1 試行の rollout の打ち切り手数が Issue に無い。決定: 暫定 preset とし、打ち切りは未完了として扱う。既定の `neutral_half` は旧実装と同じ 0.5 補完（#488、#541 で未完了の扱いを改訂）。
1. 千日手の判定を rollout 内で行うかが Issue に無い。決定: 履歴つき探索（`search(const SearchRequest&)`、`history_aware() == true`）を実装し、rollout は実対局の履歴に rollout 中の局面を足して、`adjudicate_repetition` を各手の前に呼ぶ。引分は報酬 0.5、連続王手の千日手は反則側の負け（根視点で 0 または 1）。同一局面 4 回が前提のため、履歴が 13 局面未満のときは呼ばない（計算量の削減。判定結果は変わらない）。履歴なしの `search(position, limits)` は局面だけを履歴とみなす（#488）。
   - `depth_limit` の扱い（確定）: 使わない。rollout の打ち切りは `max_rollout_plies`、探索の打ち切りは `node_limit` と `time_limit` だけで決まり、`depth_limit` を変えても結果は同じである（単体試験で確認）。退けた案: `depth_limit` を rollout の最大手数へ流用（rollout の深さは探索木の深さと意味が違い、他の AI と比較できなくなるため）（#488）。
1. 固定 seed 対局と同予算 baseline 比較。決定: リポジトリ外の実験ドライバ（commit しない）で、同一 Core・同一評価器（seed 付き一様ランダム rollout、最大 200 手、引分 0.5）の baseline を用意した。baseline は同じ時間内に根手へ順番に rollout を割り当てる flat Monte Carlo とした。結果は下の「統計（#488）」に書く。
1. 予算・評価 scale の暫定値: node 1000（`default_node_limit`）、rollout 上限 200 手、`score_scale_cp` 1000 はすべて暫定 preset（#488）。値は `search_config_hash` に入るため、変えると個体 ID が変わる。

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

### 承認

- 承認日: 2026-12-19
- 承認理由: 主担当の承認（ユーザーの指示「設計にあるものは全部作る」「判断待ちで止まらない」に従う）。

### 改訂（#541）: 打ち切り・真の引分・中断の分離

関連 #488 / #537 / #505。監査対象は `tools/pure_thompson/src/thompson_engine.cpp` の rollout 集計です。

#### 要点

- 旧実装は、最大手数（`max_rollout_plies`）到達を真の引分と同じ 0.5 として扱っていました。打ち切りは勝敗が未確定の結果であり、真の引分ではありません。候補ごとに打ち切り率が違うと、推定が 0.5 へ寄って歪みます（下の合成データと実局面の実測）。
- rollout の結果を次の 6 種に分けて記録します。
  - `Win` / `Loss`: Core の終局判定で根の手番が勝った・負けた。
  - `TrueDraw`: Core の千日手判定が引分（`RepetitionStatus::Draw`）を返した。
  - `Truncated`: 最大手数に達した。未確定。
  - `Undetermined`: 合法手が 0 なのに Core が未終局と判定した、または終局なのに勝敗が無い。矛盾として未確定扱い。
  - `Cancelled`: 中断旗で打ち切った。結果を捨て、事後分布にも試行数にも入れない。
- `Truncated` と `Undetermined` を `TrueDraw` として集計しません。
- 時間上限は各試行の前だけに確かめるため、rollout の途中で切れることはありません。停止理由は rollout の結果とは別の `StopReason`（`NodeLimit`・`TimeLimit`・`Cancel`・`Terminal`・`NoLegalMoves`）と `info` の `stop=` に記録し、部分結果を混ぜません。

#### 未完了の扱い（設定 `incomplete_policy`、既定値は暫定）

| 値              | 動作                              | 位置づけ                     |
| -------------- | ------------------------------- | ------------------------ |
| `neutral_half` | 未完了を報酬 0.5 として事後分布を更新する（旧実装と同じ） | 対照条件。既定値（#541）           |
| `exclude`      | 未完了では事後分布を更新しない                 | 条件付き平均の推定。選択バイアスあり（#541） |

- `as_loss`（未完了を 0）と `as_win`（未完了を 1）は感度分析用の両端です。試行配分の変化も含めて比べられます（#541）。
- `neutral_half` の既定値は、従来結果を再現するための対照であり、最適という判断ではありません（#541）。
- `exclude` は、未完了になりにくい候補ほど多く更新されるため、完了した結果だけの平均は候補間で比べにくくなります。この偏りは報告値（完了率）と合わせて読みます。
- `exclude` で一度も完了しなかった候補は Beta(1,1) のまま残るため、最終手の対象外です。

#### 数学的根拠

- 候補 `a` で、完了した rollout の平均報酬を `m_a`、完了率を `c_a`、未完了の結果を `x` と置きます。全試行の平均は `c_a m_a + (1 - c_a) x` です。
- `x = 0` は下界、`x = 1` は上界です。`x = 0.5` が旧実装の対照に当たります。
- 候補ごとに `c_a` が違うと、未完了の割合が大きい候補ほど `x` の影響を強く受けます。そのため、`x = 0.5` で比べる結果は候補の強さだけを表しません。
- 事後更新は、完了した結果だけ `α += r`、`β += 1 - r`（`r` は Win 1、Loss 0、TrueDraw 0.5）で行います。`neutral_half` の未完了は `r = 0.5` として同じ式で更新し、`exclude` では更新しません。
- 報告する下界と上界は、事後分布の更新には使いません。全試行数 `N` と完了した報酬の和 `S` から、下界 `S / N`、上界 `(S + 未完了数) / N` と計算します（`N` は中断を除く試行数）。

#### 感度分析の範囲（Issue に無い仕様の決定）

Issue の「上下界・感度分析等」は範囲を定めていないため、次の案を比べました。

| 案           | 内容                          | 判断                                           |
| ----------- | --------------------------- | -------------------------------------------- |
| 上下界の報告だけ    | 候補ごとの区間を出す                  | 最良手が変わるかを直接示さないため不足                          |
| `x` を刻んで再計算 | 例として 0 から 1 を 0.25 刻み       | 刻みの値に根拠が要り、刻みの間を保証しないため退けた                   |
| 両端の最良手の一致   | `x = 0` と `x = 1` の最良候補を比べる | 採用。各候補の平均は `x` の一次式なので、両端で一致すれば全ての `x` で一致する |
| 両端で探索し直す    | `as_loss` / `as_win` で探索する  | 採用。適応的な試行配分の影響を含めて比べる                        |

- 報告の `sensitivity` に `best_if_loss`・`best_if_win`・`robust` を入れます。`best_arm_if_incomplete(x)` は記録済みの件数と事前分布から計算し、試行配分は変えません。
- `robust` は集めた件数の上での判定です。最良手が正しいことは保証しません。

#### 候補別の記録（報告 `ThompsonSearchReport`）

- 項目: 選択回数（`selected`）、Win・Loss・TrueDraw・Truncated・Undetermined・Cancelled の件数、事後分布の α と β、事後平均、下界、上界、完了率（完了 / 中断を除く試行）、打ち切り率（未完了 / 中断を除く試行）。
- 選択頻度は、候補の選択回数を全選択回数で割った値です。
- 報告は `search_report` で取得します。`search` の結果と同じ探索を行い、探索器の内部状態は残しません。

#### 純粋参照版と拡張

- 純粋参照版は、一様ランダムな合法手の rollout だけを使います。評価関数と学習方策は使いません。既定の設定はこの版です。
- 評価関数や学習方策を使う拡張は、別設定または別参加者として追加します。この純粋版を置き換えません。本 Issue では拡張を追加しません。
- 本手法の「学習」は rollout 結果による Beta 事後分布の更新だけです。対局結果から振る舞いや数値を書き換える仕組みは、Issue が求めていないため追加しません。

#### 合成データの実測（`pure_thompson_synthetic_test`）

- 条件: 候補 3 つ、seed 1 から 400、試行数 100 と 1000。真の値は「勝ち + 0.5 × 引分 + 打ち切り率 × 打ち切り局面の本当の期待報酬」です。表は試行数 1000 で、真の最良手を選んだ割合です。

| 条件             | 打ち切りの性質            | neutral_half | exclude | as_loss | as_win |
| -------------- | ------------------ | ------------ | ------- | ------- | ------ |
| same_rate_mcar | 率が同じ・無作為           | 0.993        | 0.993   | 0.975   | 0.970  |
| diff_rate_mcar | 率が違う・無作為           | 0.120        | 0.945   | 0.000   | 1.000  |
| hidden_loss    | 打ち切りは実は負けが多い       | 0.000        | 0.000   | 0.995   | 0.000  |
| hidden_win     | 打ち切りは実は勝ちが多い       | 0.005        | 0.000   | 0.000   | 1.000  |
| true_draw      | 真の引分が混ざる           | 0.988        | 0.980   | 0.998   | 0.000  |
| all_truncated  | 1 候補が常に打ち切り（値 0.1） | 0.995        | 1.000   | 1.000   | 0.000  |

- `diff_rate_mcar` の `as_win` が 1.000 なのは、この条件の真の最良手が打ち切りの多い候補だからです。方式の良さを表しません。
- `hidden_loss` で選んだ候補の推定の偏り（事後平均 - 真の値）は、`neutral_half` が +0.269、`exclude` が +0.417 でした。
- 結論: どの扱いも全条件では正しくありません。`exclude` は打ち切りが無作為な場合に順位を保ちますが、打ち切りが結果に依存すると偏ります。打ち切り局面の本当の値は、rollout の結果からは分かりません。

#### 既定値の決定

- 案 A（`neutral_half` を維持）を採用します。従来の結果と同じ条件で比べられ、`hidden_loss` での偏りは `exclude` より小さいためです。
- 実局面では打ち切りが約 86% で、どの扱いでも最良手は安定しません。既定値の変更では解決しません。
- 案 B（`exclude` を既定にする）は退けました。無作為な打ち切りでは良い一方、その前提を将棋の局面で確かめる手段がなく、下の実局面の比較でも棋力の優位を示せていないためです。
- 案 C（`as_loss` / `as_win` を既定にする）は退けました。仮定が外れると正答率が 0 になります。
- 打ち切りの影響が疑われる局面は、`truncation_rate` と `robust` で確かめます。強さの改善は保証しません。

#### 実局面の比較（`pure_thompson_compare`）

- 条件: 一様ランダム rollout（最大 200 手）、探索 seed 541。開始局面は初期局面から seed 付きランダム着手で 0・12・30・60 手進めた 4 局面と、その先後交換（盤を 180 度回して持ち駒と手番を入れ替える）の計 8 局面です。予算は 100 と 400 rollout、扱いは 4 方式です（64 探索）。
- 打ち切りは全 rollout の 85 から 88% でした。千日手の引分は 0 件でした。
- 候補ごとの打ち切り率は大きく違いました（`neutral_half`、予算 400 の 8 局面平均で最小 0.53、最大 0.99）。

| 予算  | 扱い           | 打ち切りの割合 | neutral_half と同じ最良手（8 局面中） | `robust` の局面数（8 局面中） |
| --- | ------------ | ------- | -------------------------- | -------------------- |
| 100 | neutral_half | 0.855   | -                          | 1                    |
| 100 | exclude      | 0.875   | 0                          | 0                    |
| 100 | as_loss      | 0.853   | 1                          | 2                    |
| 100 | as_win       | 0.875   | 1                          | 0                    |
| 400 | neutral_half | 0.858   | -                          | 0                    |
| 400 | exclude      | 0.860   | 0                          | 0                    |
| 400 | as_loss      | 0.869   | 1                          | 3                    |
| 400 | as_win       | 0.862   | 1                          | 0                    |

- 最良手は扱いでほぼ毎回変わり、`robust` はまれでした。この予算では 1 候補あたりの完了件数が 0 から数件で、扱いの仮定と乱数の影響が勝敗の情報より大きいことを示します。現行の予算と rollout 上限では、最良手の信頼性は低いと扱います。

対局の条件は、1 手 8 rollout、開始局面 2 個（4 手のランダム着手）、各局面で先後を入れ替え、最大 200 手、対照は `neutral_half` です（`pure_thompson_compare match 8 2`）。合法性違反は 0 件でした。

| 挑戦側     | 勝   | 敗   | 手数上限で未決着 |
| ------- | --- | --- | -------- |
| exclude | 2   | 1   | 1        |
| as_loss | 0   | 1   | 3        |

- 各 4 局では差は判断できません。棋力の優劣は示せていません。
- 1 手 32 rollout・16 局の条件は、混雑した 1 コアでは比較と合わせて 2 時間の上限に達し、2 局で停止しました。この 2 局は表に含めません。

#### 回帰と依存

- `pure_thompson_test` で、6 種の分類、各方式の更新、下界と上界、停止理由、千日手の引分、連続王手の千日手（根が王手側なら Loss、王手される側なら Win）、最大手数の打ち切り、時間上限、中断を確かめます。
- CTest の `pure_thompson_compare_smoke` は小さい条件の動作確認だけです。上の実測は `pure_thompson_compare compare` と `pure_thompson_compare match` で再現します。
- 依存: #473（共通比較枠）。この比較ドライバを共通枠へ接続する口は未接続です。上の実測は #473 に依存せず実行しました。

### 承認（#541）

- 承認: 未承認（主担当の判断待ち）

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

### 承認

- 承認日: 未承認
