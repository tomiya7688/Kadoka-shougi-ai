# 冬眠する図書館 v1（Continual Learning 基幹）

- 目的: Issue #557（冬眠する図書館：Continual Learning発展型AI）の基幹部として、世代ごとの重みの所有、凍結、再生標本庫、蒸留項の仕様と既定値を定めます。
- 状態: 基幹 v1 実装（学習の核、学習の停止（時間制限・取り消し）、設定とモデル版の識別子まで。Engine 接続、League 登録、棋力評価は未実装。達成状況は後述）
- 最終確認日: 2026-12-25

## 要約

冬眠する図書館は、対局世代・相手・戦型が変わっても旧技能を忘れにくい学習を目指す、Continual Learning の発展型AIです。比較基準は [#473](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/473) の `pure_continual_learning` とし、固有手法を加えた別個体として扱います。名称は提案であり、ユーザーの確定前です。

v1 の基幹は、線形モデルに次の3つを入れたものです。

- 世代ごとの重みの所有（parameter isolation）。凍結した世代の重みは、以後の学習で変えません。
- 世代ごとの再生標本庫（replay）。一様抽出で容量内に保ちます。
- 凍結した直前の重みを教師とする蒸留項（distillation）。再生標本の出力を教師の出力へ寄せます。

忘却量は、旧世代 holdout の平均二乗誤差の学習前後の差で測ります。実装は `tools/dormant_library/`、テストは `tests/kadoka_dormant_library_test.cpp` です。

## 目的と非目標

- 目的: 新世代の学習で、旧世代の holdout の誤差が増えにくい仕組みの核を、決定的に再現できる形で持つこと。
- 非目標（v1）: 将棋の特徴量、Engine 接続、League 登録、Engine 経由の時間制御、棋力比較。これらは [#557](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/557) の残件です。学習の核の時間制限と取り消しは v1 に含みます（#557）。
- 非目標: 忘却を目的とする仕組み。[#392](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/392) の意図的忘却とは目的が逆です。

## 用語と前提

- 世代: 対局世代・相手・戦型のまとまりを表す学習単位。1 以上の番号を持ちます。
- 所有: あるパラメータを、その世代だけが更新できる状態。未所有は共有で、学習中の世代が更新できます。
- 凍結: 世代を終えて所有重みの更新を止めること。
- 教師: 世代の開始時点の重み。蒸留項の基準です。
- 前提: 特徴量は有限な実数で、次元は設定と一致します。対局中のモデルは固定とし、学習は対局の外で行います（[PURE_43_CANDIDATE_SPEC](../development/PURE_43_CANDIDATE_SPEC.md) の学習の契約に従います）。

## モデルと学習手順

予測は `y = w・x + b` の線形式です。パラメータは次元ぶんの重みと、末尾の切片 `b` を持ちます。切片は共有とし、所有の割り当て対象にしません。

1. `begin_generation(g, claim_count)` で未所有の重みを添字の小さい順に `claim_count` 個選び、世代 g の所有にします。直前の重みを教師として保存します。
2. `train_generation(data)` で、各 epoch について例を先頭から順に処理します。
   - 新例は二乗誤差 `(y - t)^2` の勾配で更新します。
   - 続けて、凍結済みの世代の標本庫から再生標本を `replay_batch_size` 件、巡回して取り出します。各標本は `(y - t_r) + λ (y - y_teacher)` の勾配で更新します。
   - 更新できるのは、未所有の重みと学習中の世代の重みだけです。
3. 学習後、各例を世代の標本庫へ一度だけ入れます（Algorithm R による一様抽出）。
4. `end_generation()` で世代を凍結します。以後その所有重みは、どの世代の学習でも変わりません。

### 学習の停止（時間制限・取り消し、#557）

- `train_generation(data, control)` の `control` は、期限（`deadline`）と取り消しフラグ（`cancel`）を持ちます。既定値は両方無効で、学習は最後まで走ります（#557）。
- 停止の判定は各例の始まる前だけに行います。そのため、重みは例ごとに整合した状態で止まります（#557）。
- 途中で止まった場合、`completed=false` を返します。標本庫へは何も入れず、世代は学習中のまま残ります。取り消しを解除して同じ例で再度呼べば、最初から学習し直して完了します（#557）。
- 対局中の時間制御（Engine の思考時間）は、Engine 接続の残件です。この節は学習の核の停止だけを扱います（#557）。

## 既定値と根拠

| 項目 | 既定値 | 根拠 |
| --- | --- | --- |
| 世代ごとの再生容量 | 256 件（#557） | 1世代の例を全件保つと、世代数に比例して増えるため、容量で打ち切ります。容量の最適値は未検証です（#557）。上限は設けず、容量は利用者が決めます。世代を開始する `begin_generation` の中で容量ぶんの領域を確保する（`reserve`）ため、大きすぎる値は `begin_generation` で例外になります。例外は std::length_error（確保できない大きさ）または std::bad_alloc（メモリ不足）です（#557）。単体試験の 200 件は全件保持されます。 |
| 再生バッチ | 新例 1 件ごとに 8 件（#557） | 新例の更新を再生が上回らないよう、少数で巡回します。この値は単体試験でも同じ 8 を使います（#557）。 |
| 学習率 | 0.01（#557） | 既定値です。単体試験は学習率 0.05 を使い（`test_learning`、`test_isolation`、`test_distillation_reduces_forgetting`）、既定値 0.01 では試験していません（#557）。 |
| 蒸留の重み λ | 0.5 | 蒸留を使う側の中庸な既定値です。単体試験は λ = 0 と λ = 2 を比べ、λ > 0 で旧世代の忘却が小さくなることを確かめました。λ = 0.5 の効果と最適値は未測定です（#557）。 |
| epochs | 5（#557） | 既定値です。単体試験は学習の確認で 20（`test_learning`）、凍結の確認で 5（`test_isolation`）、蒸留の確認で 10 を使います（#557）。既定の設定（学習率 0.01・epochs 5）で誤差が減ることは `test_default_config_learns` で確かめます。十分に減るかは試験していません（#557）。 |
| 新世代への割り当て数 | 呼び出し側が指定 | 割り当て比率の最適値は未検証です。運用では次元の 1/4 を候補にします（#557）。 |
| 乱数 seed | 1（#557）（世代ごとに seed + 世代番号） | 同じ設定と入力順で同じ標本を残すため。 |

乱数は標準ライブラリの分布を使わず、splitmix64 を使います。処理系によって標本が変わらないようにするためです。

## 忘却量の測り方

- 旧世代 holdout は、その世代の学習に使わなかった例です。
- 忘却量は `学習後の平均二乗誤差 − 学習前の平均二乗誤差` です。正なら忘却、負なら改善です。
- 同じ holdout で学習前後を測ります。新世代の棋力は、将棋の評価の対局（#557 の残件）で測ります。
- 未見相手の holdout は `split_unseen_opponents` で作ります。各例に相手の識別番号を付け、学習に使った相手の集合に含まれない例を unseen として分けます。入力の順序は保ちます。相手の識別番号を Engine や League からどう得るかは未定のため、この関数は識別番号を受け取るだけです（#557）。

## 完了条件の達成状況（Issue #557）

| 完了条件 | 状況 |
| --- | --- |
| 固有の学習核（replay、蒸留、parameter isolation） | 実装済み（`DormantLibrary`、`ReplayReservoir`） |
| 時間・取消（学習の核） | 実装済み（`TrainControl`、単体試験 `test_time_and_cancel`）。途中停止時の重みと標本庫の整合を確かめる。Engine の思考時間との接続は未実装（#557） |
| 固有手法除去ablation | 設定の作成のみ実装（`apply_ablation`。再生・蒸留を外した設定を作り、試験 `test_ablation_config`）。除去した学習の比較は未実施（#557）。parameter isolation の除去は、凍結の扱いの仕様が未定のため仕様不足（#557） |
| 凍結世代の重みが、以後の学習で変わらないこと | 実装済み（単体試験 `test_isolation`） |
| 蒸留の有無で旧世代の忘却量が変わること | 単体試験で確認（`test_distillation_reduces_forgetting`、単純な線形問題のみ） |
| 不正入力・状態の順序違いの拒否 | 実装済み（単体試験 `test_invalid_usage`） |
| 将棋の特徴量と教師（Core 由来のデータ） | 未実装。Core 由来の特徴量の仕様が未定のため仕様不足（#557） |
| Engine 接続（時間・取り消し・合法手 fallback） | 未実装（#557） |
| 設定とモデル版 | 版番号を実装（`model_version`、試験 `test_model_version`）。設定・重み・所有・教師・凍結・標本庫の内容から FNV-1a で求める。乱数の内部状態は公開していないため含めない（#557） |
| League 登録、独立データ recipe | 未実装（#557）。League の登録先と recipe の出所は仕様不足（#557） |
| `pure_continual_learning` との同予算比較、固有手法の除去 ablation の学習比較 | 未実装（#557） |
| 未見相手の holdout 分割 | 純粋関数のみ実装（`split_unseen_opponents`、試験 `test_unseen_split`）。対局の相手の識別番号の出所は仕様不足（#557） |
| 先後交換、速度・メモリ・棋力の測定 | 未実装（#557）。先後交換は将棋の特徴量の仕様が未定のため仕様不足（#557） |
| 既存の名前付きAIとの重複の照合（本文・コード） | 照合済み（#557、下記「重複の照合」）。既存の Engine 実装は変えていません |

## 仕様不足（#557）

次の項目は、他の仕様が決まるまで実装できません。推測の値は置いていません。

- 将棋の特徴量と教師（Core 由来のデータ）: 依存: Core の特徴量の仕様（未定）。
- 先後交換: 依存: 将棋の特徴量の仕様（未定）と Engine の対局の手順。
- Engine 接続（思考時間・取り消し・合法手 fallback）: 依存: Engine の思考時間と合法手 fallback の仕様（未定）。
- League 登録、独立データ recipe: 依存: League の登録先と recipe の出所（未定）。
- 未見相手の識別番号: 依存: 対局の相手の識別番号を Engine や League からどう得るか（未定）。
- parameter isolation の除去 ablation: 依存: 凍結の扱いの仕様（未定）。
- 棋力・速度・メモリの測定: 依存: 将棋の評価の対局（Engine 接続）と League の登録。

## 重複の照合（#557）

本文と既存の文書・コードを、継続学習・忘却・replay・蒸留・parameter isolation の語で照合しました（2026-12-25 時点）。

- `pure_continual_learning`（#473 台帳、`doc/development/PURE_TECHNIQUE_AI_QUEUE.md` など）: 比較基準です。本個体とは別で、重複ではありません。
- #392 の意図的忘却 AI（`doc/ai_catalog/ISSUES_428-357.md`）: 忘却を目的とする逆向きの個体です。本個体は忘却を減らす目的で、重複ではありません。
- `tools/learning_core/`（light replay ratio）と `tools/training_recipe/`（replay の語）: 学習データの配合の仕組みで、名前付きAIではありません。世代の再生標本庫とは別の仕組みです。
- 蒸留（distillation）の語は、`doc/ai_catalog/ISSUES_356-302.md` の教師蒸留の一般的な学習手法の列挙に現れるだけで、名前付きAIではありません。
- parameter isolation を中核にする既存の名前付きAIは見つかりませんでした。

照合の範囲は文書と `tools`・`engine` の検索までです。すべての名前付きAIの本文を読んだわけではないため、未検出の重複の可能性は残ります（#557）。

## 検証

- 単体試験: `kadoka_dormant_library_test`。標本庫の容量・再現性、設定の範囲、学習の減少、凍結の不変性、蒸留による忘却の低減、取り消しと期限による停止と再開、未見相手の分割、版番号の決定性と状態による変化（`test_model_version`）、不正入力を確かめます。
- 実行: `cmake --build <build-dir> --target kadoka_dormant_library_test -j2` のあと、`ctest -R kadoka_dormant_library_test` で確かめます。
- 文書の検査: `python3 tools/check_docs.py doc` と `python3 tools/check_links.py doc/ai/DORMANT_LIBRARY_CL_V1.md`。

## 関連

- [Issue #557](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/557)（親の要件）
- [名前なし手法単体AIの構築キュー](../development/PURE_TECHNIQUE_AI_QUEUE.md)（`pure_continual_learning`、#473 台帳）
- [名前なし43候補の実装着手仕様と共通契約](../development/PURE_43_CANDIDATE_SPEC.md)
- [シーソー v1](SEESAW_V1.md)（既存の公式AIの設計の書き方の参照）
