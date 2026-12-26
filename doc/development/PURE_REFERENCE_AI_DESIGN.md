# 名前なし手法単体AI（Reference AI）の個別設計

- 状態: 現行
- 最終確認日: 2026-12-19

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
| [#482](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/482) | `pure_best_first_search`    | Tomiya best first search AI    | 未承認  |
| [#483](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/483) | `pure_ssstar`               | Tomiya ssstar AI               | 未承認  |
| [#484](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/484) | `pure_simulated_annealing`  | Tomiya simulated annealing AI  | 未承認  |
| [#485](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/485) | `pure_tabu_search`          | Tomiya tabu search AI          | 承認済み |
| [#486](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/486) | `pure_cma_es`               | Tomiya cma es AI               | 未承認  |
| [#487](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/487) | `pure_cross_entropy_method` | Tomiya cross entropy method AI | 未承認  |
| [#488](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/488) | `pure_thompson_sampling`    | Tomiya thompson sampling AI    | 未承認  |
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

（Issue 本文に節なし）

### 比較・完了条件（Issue 本文の転記）

（Issue 本文に節なし）

### 欠落リスト（担当が実装前に書く）

- 着手・学習設計の節が Issue に無い。Issue への追記を主担当が依頼する
- 比較・完了条件の節が Issue に無い。Issue への追記を主担当が依頼する

### 承認

- 承認日: 未承認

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

## pure_tabu_search（#485）

### 目的

#473 標準・独立手法の比較個体。名前なし。既存同等設計が判明すれば統合する。Issue #485 の本文（実装仕様 v1 と実装詳細 v3）を確定事項にした。

### 着手・学習設計（確定）

- 根手を状態とし、各根手を固定深さのminimaxで評価する（既定の深さは2。仮の値（#485）。search の depth_limit があればそれを使う）。評価器は tools/alpha_beta の MaterialEvaluator に固定する。
- 近傍は、tabuでない合法根手の部分集合（既定4手。仮の値（#485））。未評価の候補を並べ順で優先し、足りなければ評価済みの候補を評価値の高い順に入れる。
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
- 未実施: 局数のさらなる増加（100局以上）による有意差の判定（Issue #485）。試験時間が長いため、今回の作業では実行していない。
- 時間上限の試験: test_time_limit_hard_stop が、時間上限0msで合法手を返し、時計の確認間隔（256ノード）の内側で止まることを固定している。
- 評価値の符号の試験: test_score_sign_perspective が、先手だけが飛を持つ局面で、手番側の評価値が先手番で正、後手番で負になることを固定している。
- 収束の記録: 手法固有の収束は、対局ログの convergence 行に、1手あたりの反復数と最良値が最後に上がった反復の平均として出す（kadoka_pure_tabu_match）。PureTabuSearchEngine::last_best_history() が最良値の推移を返し、test_convergence_record が推移の単調性と最後の値を固定している。
- 未実装（依存: #305）: 外部からの中断（cancel）は SearchLimits（engine/include/kadoka/engine.hpp）に無い。口として PureTabuOptions の cancel_check を作り、真を返すと時間上限と同じ確認間隔（256ノード）で止める。test_cancel_hook_stops_search が口の動作だけを試験している。SearchLimits への接続は #305 に依存する。時間上限だけが現時点の hard deadline である。

### 欠落リストの解消

- 着手・学習設計: Issue #485 の本文の実装仕様 v1 と実装詳細 v3 を上の確定事項として転記済み。
- 比較・完了条件: Issue #485 の本文の完了条件と、上の対局試験の結果で満たした。

### 承認

- 承認日: 2026-12-19（主担当が承認。理由: ユーザーの指示「設計にあるものは全部作る」「判断待ちで止まらない」）

## pure_cma_es（#486）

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

（Issue 本文に節なし）

### 比較・完了条件（Issue 本文の転記）

（Issue 本文に節なし）

### 欠落リスト（担当が実装前に書く）

- 着手・学習設計の節が Issue に無い。Issue への追記を主担当が依頼する
- 比較・完了条件の節が Issue に無い。Issue への追記を主担当が依頼する

### 承認

- 承認日: 未承認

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
