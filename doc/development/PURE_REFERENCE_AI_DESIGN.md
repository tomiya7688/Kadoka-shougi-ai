# 名前なし手法単体AI（Reference AI）の個別設計

- 状態: 現行
- 最終確認日: 2026-12-20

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
| [#488](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/488) | `pure_thompson_sampling`    | Tomiya thompson sampling AI    | 承認済  |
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

### 承認

- 承認日: 2026-12-19
- 承認理由: 主担当の承認（ユーザーの指示「設計にあるものは全部作る」「判断待ちで止まらない」に従う）。

## pure_exp3（#489）

### 目的

#473 標準・独立手法の比較個体。EXP3（敵対的バンディット）を根手の選択に用いる名前なしの個体。既存の同等設計は無く（#488 の Thompson とは別の手法）、統合しない。

### 着手・学習設計（Issue 本文の転記）

- 合法根手に指数重み分布と探索混合を設定する。`logw = 0` から始め、`p = (1 - γ) softmax(logw) + γ / K`、`γ = 0.1`。
- 固定応手集合から得る有界報酬 `r ∈ [0,1]` を重要度補正し、選択した手だけ `logw += γ * r / (K * p_i)` で更新する。予算終了時の分布ではなく平均報酬で最終手を選ぶ（固定 preset）。
- logsumexp で数値を安定化し、敵対的報酬列で確率和と下限を確かめる。
- 共通 Core の合法手・終局・履歴を使い、評価器を対照群と固定する。相手の協力を前提にしない。時間上限で合法な候補を返す。乱数 seed・予算・設定を記録する。学習型ではないため、対局中に固定する checkpoint は無い。

### 比較・完了条件（Issue 本文の転記）

- 同一時間・評価器・データ条件で標準探索または最適化 baseline と比較し、勝率、悪手率、計算量、p95 時間、再現性、手法固有の収束を記録する。
- 合法性違反ゼロ、Registry ID `pure_exp3`、対局試験を完了条件とする。
- 将棋向けの構成は提案であり、原典の厳密な再現と区別する。

### 実装（#489）

- 純粋アルゴリズム: `tools/pure_exp3/include/kadoka/exp3/exp3_selector.hpp` と `tools/pure_exp3/src/exp3_selector.cpp`（名前空間 `kadoka::shogi::exp3`）。`Exp3Selector` が対数重み・報酬統計・混合確率・抽選・更新を持つ。乱数は `Exp3Rng`（`std::mt19937_64`。分布は処理系依存の関数を使わない）。
- 評価器（対照と共通）: `tools/pure_exp3/include/kadoka/exp3/exp3_rollout.hpp` と `tools/pure_exp3/src/exp3_rollout.cpp`。`run_uniform_rollout` が、各手の前に打ち切り判定を行い、終局・千日手を Core の判定で見て、各局面の Core 合法手から一様に応手を選ぶ。`root_reward` は根の手番から見た報酬を返す。#488 と同じ規約。
- Core adapter: `tools/pure_exp3/include/kadoka/exp3/exp3_engine.hpp` と `tools/pure_exp3/src/exp3_engine.cpp`。`Exp3Engine`（`name()` は `pure_exp3`）。履歴つき探索（`history_aware() == true`）、`request_cancel` / `clear_cancel` / `cancel_requested`。
- Registry・対局ハーネス: `tools/pure_exp3/include/kadoka/exp3/exp3_league.hpp` と `tools/pure_exp3/src/exp3_league.cpp`。`make_exp3_participant`、`register_exp3_participant`、`run_exp3_league`。種別 `classical`、層 `raw`、`family` と `model_id` は `pure_exp3`、`model_version` は `v1`。
- 同予算 baseline と対局試験: `tools/pure_exp3/match/main.cpp`（CMake の `kadoka_pure_exp3_match`）。対照は `flat_monte_carlo_baseline`（根手へ round-robin で同じ評価器の rollout を割り当て、平均報酬最大の手）。
- CMake: `kadoka_shogi_pure_exp3`、`kadoka_shogi_pure_exp3_league`、`kadoka_pure_exp3_match`、テスト `pure_exp3_test`（`tests/pure_exp3_test.cpp`）。
- 確定した設定（`Exp3EngineConfig`）: `seed`、`default_node_limit = 1000`、`max_rollout_plies = 200`、`score_scale_cp = 1000`、`gamma = 0.1`。すべて暫定 preset（#489）で、値は `search_config_hash` に入る。
- 最終選択（固定 preset）: 試行済みの候補のうち平均報酬（報酬の合計 / 試行数）が最大の手。同値は小さい添字。未試行の候補は対象外。時間上限で試行が 1 つも終わらなければ、確保済みの先頭の合法手を返す（#489）。
- 停止理由: `node_limit`、`time_limit`、`cancel`、`terminal`、`no_legal_moves`。打ち切られた rollout の結果は更新に使わない。
- 千日手の報酬変換: 通常の千日手は 0.5、連続王手の千日手は反則側が根の手番なら 0、相手なら 1 とする（`repetition_reward`、Core の判定を使う）。この変換は無名の関数で、単体試験は未整備（残件、依存なし）。
- 依存: 新たに未実装の依存先は無い。Core（#217 の SearchRequest 系の型）を使い、独自の合法手生成は持たない。

### 欠落リスト（担当が実装前に書く）

1. 着手・学習設計と比較・完了条件は Issue 本文に記載がある（「設計」「検証」の節）。上の転記は Issue 本文に基づく。
2. 評価器（対照群）の具体名は Issue に無い。決定: #488 と同じ、同一 Core の終局判定と seed 付き一様応手の rollout を評価器とする（#489）。
3. 「固定応手集合」の解釈。決定: 応手は各局面の Core 合法手からの固定方策（一様）で選ぶ。学習や相手モデルは使わない（#489）。
4. 「時間上限で最後の合法候補を返す」の解釈（確定、#489）。
   - 範囲: `SearchLimits.time_limit` は 1 回の探索（1 手）の上限で、探索の開始時刻から測る。対局全体の持ち時間は扱わない。Issue 本文に総時間の定義は無く、Core の探索契約（1 回の探索に 1 つの上限）に合わせた。
   - 時間切れ: 試行の開始前と rollout の各手の前に上限を確かめる。打ち切られた試行は更新に使わず、停止理由を `time_limit` とする。返す手は、試行済みの候補のうち平均報酬が最大の手。試行が 1 つも終わらなければ、開始時に確保した先頭の合法手を返す。
   - 「最後」の読み: 時間切れでも必ず合法手を返すことを意味する。直近に試行した候補は、打ち切られた試行の報酬が無いため選ばない。どの候補を返すかは上の固定 preset で決める。
5. 予算・混合率・score の既定値（node 1000、rollout 上限 200 手、γ = 0.1、score_scale 1000）は Issue の暫定 preset として定数で持つ（#489）。
6. 手法固有の収束の指標は、各手の最大混合確率（`top_prob`）とし、対局ドライバで集計する（#489）。

### 統計（#489）

- 条件: `kadoka_pure_exp3_match`（Release ビルド）。開始局面は seed 1000〜1029 の 30 個で、初期局面から 4 手を乱数で進めた局面。各開始局面で先後を入れ替えて 60 局。1 手の時間上限は 20 ms（両者同一）、最大 160 手。EXP3 の seed は 5000 + 局番号、baseline は 7000 + 局番号。
- 勝敗: EXP3 1 勝、1 敗、引分 0、上限 160 手で未決着 58 局。勝率は判定できない（局数が少なく、未決着が大半）。
- 合法性: 不正出力 0（EXP3 と baseline の両方）。
- 悪手率: 「指した直後に相手が 1 手で詰ます手を持つ手」と定義した（#488 と同じ）。EXP3 は 14/2027 = 0.69%、baseline は 61/2021 = 3.02%。
- 1 手の時間: EXP3 は平均 20.08 ms、p95 20.09 ms。baseline は平均 20.14 ms、p95 20.27 ms。
- 計算量: 1 手あたりの rollout 数は EXP3 が 2.11、baseline が 2.12。20 ms では rollout が 2 回ほどしか終わらず、混合分布の収束は弱い。
- 収束: 最大混合確率の平均は 0.0379（一様は約 0.033）。
- 再現性: 同じ開始局面で EXP3 を 2 回（node 上限 200）探索し、手・試行数・info が一致しなかったのは 0 / 30。単体試験でも同じ入力の決定性を確かめる。
- 限界: 時間固定の対局では rollout 数が少なく、勝率の差は判定できない。悪手率の差は 1 回の固定 seed 実験であり、信頼区間は未計算（#489）。

### 承認

- 承認日: 未承認
