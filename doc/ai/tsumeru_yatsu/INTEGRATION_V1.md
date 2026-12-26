# つめるやつ 独立AIパッケージ統合 v1

- 目的: 詰み・必至・寄せの専用評価を、攻撃目的の中で使う独立プレイヤー「つめるやつ」の統合方針と、依存せず作れる純粋部分の仕様を定めます。
- 状態: v1 実装中（純粋部分のみ実装済み。統合と通常対局の検証は依存先の完了後）
- 最終確認日: 2026-12-23
- 関連: [Issue #196](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/196)（親 #190）、[欠落リスト](../../development/gap_lists/tsumeru.md)、[競技個体 Registry v1](../PARTICIPANT_REGISTRY_V1.md)、[ENGINE_RUNTIME](../../specifications/ENGINE_RUNTIME.md)、[時間制御 v1](../../development/TIME_CONTROL_V1.md)

## 要約

つめるやつは、防御特化AI「かたいやつ」と対になる、攻撃専用の独立AIです。詰み・必至・寄せの評価を同じ攻撃目的の中で使い、通常対局で勝ち切ることを目指します。かたいやつの防御評価は混ぜません。

この v1 では、Core や対局 Runtime に依存しない純粋部分を実装します。対象は、探索の打切り条件（ノード数と時間）、合法 fallback、守備専用の依存の検査、登録情報です。実装は `tools/tsumeru_yatsu`（標準ライブラリのみ）にあり、CTest の `kadoka_tsumeru_yatsu_policy_test` で検証します。

## 範囲と対象外

- 対象（実装済み）: 打切り条件と停止理由、合法 fallback（番号順の最初の合法手）、守備専用依存の検査、登録情報（登録ID・非学習・予定する依存）。
- 対象外: 防御特化AIとの統合、無関係な Core の改変、出典未確認の外部コードの移植。

## 実装済みの純粋部分

| 項目          | 実装                                          | 内容                                                                                                  |
| ----------- | ------------------------------------------- | --------------------------------------------------------------------------------------------------- |
| 打切り条件       | `decide_stop`（`TsumeruLimits`、`StopReason`） | ノード上限を優先し、次に時間上限を見る。上限が1未満や使用量が負なら invalid_argument                                                 |
| 合法 fallback | `choose_legal_fallback`                     | 候補を番号順に調べ、最初の合法手の番号を返す。合法候補が無ければ空。王手を受けた局面では応手の候補だけを渡す                                              |
| 独立性の検査      | `check_independent_dependencies`            | 依存一覧に守備専用のタグ（katai・defense_only）が含まれれば検出する                                                          |
| 登録情報        | `make_tsumeru_registration`                 | 登録ID tsumeru_yatsu、非学習（requires_learning は false）、予定する依存（kadoka_shogi_core・kadoka_shogi_alpha_beta） |

## 既定値の決め方

- ノード上限 20000: 既存の pure_tabu_search（#485）の既定値に合わせました。#196 の完了条件（時間・ノードの打切り）を満たすための桁の合わせであり、強さの根拠ではありません。実測後に見直します。
- 時間上限 10000 ミリ秒: [時間制御 v1](../../development/TIME_CONTROL_V1.md) の既定（1手 10 秒）に合わせました。
- 学習は必須にしません（非学習型）。[Issue #190](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/190) の「非学習型には学習を強制しない」に従います。

## 未実装（依存先）

- 詰み証明探索（AND/OR）: 未実装（依存: [#191](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/191)）
- 必至・詰めろ判定: 未実装（依存: [#192](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/192)）
- 寄せ専用評価器と着手選択 I/F: 未実装（依存: [#193](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/193)）
- 専用教師データと学習: 未実装（依存: [#194](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/194)）
- 攻撃性能の Metrics と対局ベンチマーク: 未実装（依存: [#195](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/195)）
- 履歴付き局面・合法手・終局判定を探索で使うこと: 未確認（依存: [#217](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/217)）
- Player API の観測から盤面を復元し、Core で合法手を検証する経路: 未実装（依存: Core と USI・PlayerObservation の境界。[ENGINE_RUNTIME](../../specifications/ENGINE_RUNTIME.md) を参照）
- Engine 派生と Registry への実登録: 未実装（依存: #191〜#195 と Core の統合）
- 固定 seed の通常対局、USI での再現手順、時間・ノード打切りでの対局検証: 未実装（依存: 上記すべて。リーグ対局の検証）

## 採否理由

- 防御評価の混入を、依存タグの検査（`check_independent_dependencies`）で機械的に検出します。#196 の非対象に対応します。
- 合法性の判定は Core に任せ、本モジュールは Core に依存しません。Core の変更が不要なので、依存先の完了を待たずに検証できます。
- 既存の pure_tabu_search の打切りと fallback の形に合わせ、設計の差を減らします。

## 検証

- `kadoka_tsumeru_yatsu_policy_test`（CTest 登録）: 打切りの順序、不正な上限、fallback の順序と空の場合、守備専用依存の検出、登録情報の整合を確かめます。

### 再現手順

作業ディレクトリの外にビルド先を作り、対象だけをビルドして CTest で実行します（`<ソース>` はリポジトリの直下、`<ビルド>` はリポジトリの外のディレクトリ）。

```
cmake -S <ソース> -B <ビルド> -G Ninja -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS=-g0
cmake --build <ビルド> --target kadoka_tsumeru_yatsu_policy_test -j1
ctest --test-dir <ビルド> -R kadoka_tsumeru_yatsu_policy_test --output-on-failure
```

- 結果: 2026-12-26 の実行で、ビルドの終了コード 0、CTest の終了コード 0（1件成功）を確認しました。
- 固定 seed の通常対局、時間・ノード打切りでの対局検証、USI での再現は未実装です（依存: #191〜#195。上の「未実装（依存先）」を参照）。
