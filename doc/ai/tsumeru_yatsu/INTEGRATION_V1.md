# つめるやつ 独立AIパッケージ統合 v1

- 目的: 詰み・必至・寄せの専用評価を、攻撃目的の中で使う独立プレイヤー「つめるやつ」の統合方針と、依存せず作れる純粋部分の仕様を定めます。
- 状態: v1 実装済み（証明探索と評価器は接続口のみ）
- 最終確認日: 2026-12-28
- 関連: [Issue #196](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/196)（親 #190）、[欠落リスト](../../development/gap_lists/tsumeru.md)、[競技個体 Registry v1](../PARTICIPANT_REGISTRY_V1.md)、[ENGINE_RUNTIME](../../specifications/ENGINE_RUNTIME.md)、[時間制御 v1](../../development/TIME_CONTROL_V1.md)

## 要約

つめるやつは、防御特化AI「かたいやつ」と対になる、攻撃専用の独立AIです。詰み・必至・寄せの評価を同じ攻撃目的の中で使い、通常対局で勝ち切ることを目指します。かたいやつの防御評価は混ぜません。

この v1 は、打切り条件などの純粋部分（`tsumeru_policy`）と、独立プレイヤー（`tsumeru_player`）を実装します。詰み証明、必至・詰めろ判定、寄せ評価器は接続口だけを持ちます。接続口が空の間は合法 fallback で指すため、強さは評価しません。

## 範囲と対象外

- 対象（実装済み）: 独立プレイヤー、観測 JSON の境界、固定 seed の対局、メタデータ、打切り条件と停止理由、合法 fallback（番号順の最初の合法手）、守備専用依存の検査、登録情報（登録ID・非学習・予定する依存）。
- 対象外: 防御特化AIとの統合、無関係な Core の改変、出典未確認の外部コードの移植。

## 実装

| 項目          | 実装                                          | 内容                                                                                                  |
| ----------- | ------------------------------------------- | --------------------------------------------------------------------------------------------------- |
| 打切り条件       | `decide_stop`（`TsumeruLimits`、`StopReason`） | ノード上限を優先し、次に時間上限を見る。上限が1未満や使用量が負なら invalid_argument                                                 |
| 合法 fallback | `choose_legal_fallback`                     | 候補を番号順に調べ、最初の合法手の番号を返す。合法候補が無ければ空。王手を受けた局面では応手の候補だけを渡す                                              |
| 独立性の検査      | `check_independent_dependencies`            | 依存一覧に守備専用のタグ（katai・defense_only）が含まれれば検出する                                                          |
| 登録情報        | `make_tsumeru_registration`                 | 登録ID tsumeru_yatsu、非学習（requires_learning は false）、予定する依存（kadoka_shogi_core・kadoka_shogi_runtime・kadoka_shogi_ai_package・kadoka_shogi_best_manifest） |

プレイヤーの本体は `TsumeruEngine`（`decide`、`search`）です。観測の境界は `respond_to_observation`、登録は `make_tsumeru_participant`、メタデータは `make_tsumeru_metadata_json` です。

## 既定値の決め方

- ノード上限 20000: 既存の pure_tabu_search（#485）の既定値に合わせました。#196 の完了条件（時間・ノードの打切り）を満たすための桁の合わせであり、強さの根拠ではありません。実測後に見直します。
- 時間上限 10000 ミリ秒: [時間制御 v1](../../development/TIME_CONTROL_V1.md) の既定（1手 10 秒）に合わせました。
- 学習は必須にしません（非学習型）。[Issue #190](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/190) の「非学習型には学習を強制しない」に従います。

## 未接続（依存先）

| 接続口 | 依存 |
| ------ | ---- |
| `TsumeruPorts::mate` | [#191](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/191) |
| `TsumeruPorts::brinkmate` | [#192](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/192) |
| `TsumeruPorts::scorer` | [#193](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/193) |

学習（[#194](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/194)）は必須にしません。攻撃性能の測定は [#195](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/195) で扱います。

## 採否理由

- 防御評価の混入を、依存タグの検査（`check_independent_dependencies`）で機械的に検出します。#196 の非対象に対応します。
- 純粋部分は Core に依存せず、プレイヤーが合法性の判定を Core に任せます。Core の変更が不要なので、依存先の完了を待たずに検証できます。
- 既存の pure_tabu_search の打切りと fallback の形に合わせ、設計の差を減らします。

## 検証

- `kadoka_tsumeru_yatsu_policy_test`: 打切りの順序、不正な上限、fallback、依存タグ、登録情報。
- `kadoka_tsumeru_yatsu_player_test`: 接続口の優先順、打切り、王手の fallback、観測境界、固定 seed の対局、登録とメタデータ。
- `kadoka_tsumeru_yatsu_match_test`: seed 1、80手、20000 ノードの自己対局で非合法出力が無いこと。

再現手順（作業場のルートで実行します）:

```sh
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build --target kadoka_tsumeru_yatsu_policy_test kadoka_tsumeru_yatsu_player_test kadoka_tsumeru_yatsu_match -j1
ctest --test-dir build -R tsumeru_yatsu -j1 --output-on-failure
```

固定 seed の対局（引数は seed、手数上限、ノード上限。時間上限は使いません）:

```sh
./build/kadoka_tsumeru_yatsu_match 1 80 20000
```

パッケージ境界（標準入力の `kadoka.player_observation` JSON に、`PlayerAction` の JSON を返します。解析できない時の終了コードは 3 です）:

```sh
./build/kadoka_tsumeru_yatsu_match observe < observation.json
```
