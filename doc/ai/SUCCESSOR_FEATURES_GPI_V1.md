# Successor Features / GPI v1（#259）

- 目的: 報酬を特徴と好みに分け、重みを変えて別の Policy を作る設計を記録します。
- 状態: 現行
- 最終確認日: 2026-12-23

## 要約

報酬を r(s, a) = φ(s, a) · w に分け、後継特徴 ψ(s, a) = E[Σ γ^t φ_t] を特徴の占有量として学習します。ψ は報酬の好み w を含まないので、同じ ψ から w を変えるだけで別の Q（Q = ψ · w）と別の Policy を作れます。GPI は、複数の ψ と複数の w から max を取って手を選びます。この文書は、依存なしで作れる核（`tools/successor_features/successor_features.py`）と、依存先が必要な部分を分けて書きます。

## 対象と分離

- 特徴は、抽象特徴（tempo、risk、mobility、resource、stability）とゲーム固有特徴に分けます（`FeatureSpec`）。
- 転移に使うのは抽象特徴の射影だけです（`abstract_projection`）。ゲーム固有特徴の変化が抽象だけの ψ に影響しないことをテストで確かめます。
- 報酬の好みのプリセット（`WEIGHT_PRESETS`）は、style_balanced、style_attack、risk_averse、tempo_fast です。抽象特徴だけを使うので、ゲームを変えても同じ意味で使えます。

## 学習と選択

- TD 更新（`SuccessorTable.td_update`）: 終局なら目標は φ、そうでなければ φ + γ ψ(s', a') です。学習率 α で ψ(s, a) をその目標へ近づけます。報酬 r = φ · w は使いません。
- 経験からの学習（`learn_from_transitions`）: 時系列の遷移の列で TD 更新を行い、件数と最大 TD 誤差を返します。
- 結果からの調整（`adjust_preference`）: 勝った対局と負けた対局の特徴平均の差で w を動かします。w = w + 学習率 × (勝ちの平均 − 負けの平均) です。ψ は変えません。
- GPI（`gpi_action`）: 合法手ごとに max_i max_j ψ_i(s, a) · w_j を求め、最大の手を選びます。同点は先に現れた手を残します（決定的）。
- 重みの違いの確認（`policy_disagreement`）: 同じ ψ で 2 つの w が選ぶ手の違う割合を返します。0 なら重みを変えても Policy は変わりません。

## 転移の評価

- `evaluate_choices` は、対象ゲームの教師付き局面で後悔（最善の期待リターンとの差）と最善手との一致率を測ります。
- `transfer_report` は、転移ありと転移なしを比べて、転移の利得 = 基準の後悔 − 転移の後悔 を求めます。利得が負なら `negative_transfer` を真にして記録します。

## 実装の場所

- 実装: `tools/successor_features/successor_features.py`（標準ライブラリのみ）
- 検査: `tests/successor_features_test.py`（unittest）。CMake の CTest に `successor_features_test` として登録し、`python3 -I` で実行します。

## 未実装（依存あり）

- 局面からの特徴抽出（ゲーム固有特徴と抽象特徴の具体的な定義）。依存: 抽象概念の転移の研究 [#258](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/258)。
- 将棋の対局での学習と、対局結果による w の調整の運用。依存: 対局評価とリーグの記録。
- AI Pool への登録（`pure_successor_features_gpi` の個体化）。依存: [AI構築キュー](../development/AI_BUILD_QUEUE.md) の承認と個別設計（台帳では番号 111 が未着手）。
- 別ゲームへの実際の転移評価（教師付きの局面と期待リターンの用意）。依存: 複数ゲームのデータ。

## 仕様不足（#259）

Issue #259 の本文には次の点が定義されていません。推測で決めず、この節に残します。

- 抽象特徴（tempo、risk、mobility、resource、stability）の、局面からの具体的な計算式と正規化。依存: [#258](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/258)。
- 完了条件（何を満たせば #259 を閉じるか）。本文は研究の目的と応用だけを書いています。
- 転移が有効と判定する閾値（転移の利得がどれだけ正なら採用するか）と、評価に使う教師付き局面の数と抽出方法。
- style、risk、tempo の重みのプリセット値（`WEIGHT_PRESETS`）の根拠。現在の値は暫定の初期値で、対局結果による裏付けがありません（#259）。
- 対局結果からの w の調整で使う学習率と更新の停止条件。

関連: [TRAINER_V1](../training/TRAINER_V1.md) は、学習の全体を扱います。
