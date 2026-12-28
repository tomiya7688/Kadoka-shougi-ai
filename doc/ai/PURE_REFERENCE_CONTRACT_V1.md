# Pure / Reference AI 契約 v1

- 目的: 単体 Technique の AI を、同じ manifest、個体ID、登録、比較、出所の規則で扱えるようにします。
- 状態: 一部実装（Issue #317）
- 最終確認日: 2026-12-28

> 要約: Pure / Reference AI は、公式名を持たず、1つの Technique の働きを観測する実験個体です。manifest、安定した個体ID、League 登録、学習専用 Technique の対照、計算条件の比較、Dataset の出所を実装しました。初期の一括投入、比較 dashboard、回帰監視は未実装です。

この文書の日本語版が正本です。

## Pure と Reference の定義

- Pure は、主要な貢献が1つの Technique である個体の総称です。論文の完全再現や、他の要素が無いことは意味しません。
- 合法手、Game Adapter、最低限の model と search の基盤は使えます。それ以外の補助部品は `helper_components` に書きます。使わない部品は `disabled_components` に書きます。同じ部品を両方に書けません。
- 層は次の3つです。Reference は層の名前で、Pure の中の標準実装を指します。

| 層          | 意味                    | League 常設        |
| ---------- | --------------------- | ---------------- |
| Minimal    | 最小構成で思想を確認する          | 不可（benchmark 専用） |
| Reference  | 標準的で妥当な実装             | 可                |
| Tuned Pure | Technique の範囲内だけで調整する | 可                |

## manifest と命名

型は `kadoka::technique_reference::ReferenceManifest` です（`tools/technique_reference/`）。Issue の必須項目をすべて持ちます。

- 機械名は `pure_<technique_id>[_v<版>][_<suffix>]` です。`_v<版>` を付ける場合は `implementation_version` と一致させます。
- 推論予算は `node_limit` と `time_limit_ms` で、どちらかが必要です。
- checkpoint が `none` の場合、学習の項目は空（`none` と 0）にします。学習専用 Technique には checkpoint が必要です。

## 個体ID

既存の [競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md) の `Participant` を使います。`family` は `pure_<technique_id>`、`model_id` は機械名、層は `raw` です。model、設定、seed、学習条件、層、部品、時間制御のどれかが変わると別の ID になります。部品の順序と `lineage` は ID に影響しません。

## League 登録と到達段階

`register_league_reference` は Minimal と重複 ID を拒否します。`technique_status` は、minimal、reference、学習済み checkpoint、League 登録、tuned pure の有無を返します。全部が無い状態が research only です。

## 学習専用 Technique の比較

Quality-Diversity、Novelty Search、Continual Learning などは、「その Technique だけを主な学習差分にした checkpoint と標準の推論」を Pure AI とします。対照の `technique_id` は `standard_training` です。`check_training_only_comparison` は次を要求します。

- 双方が `training_only` で、対照は Technique を `disabled_components` に書く。
- game、backend、hardware、資源区分、推論予算、学習データ量、学習 step 数が同じ。
- 推論設定、seed、helper、学習データの出所が同じで、checkpoint は違う。

## 計算条件の対照

`fair_compute_mismatches` は、2個体の計算条件の違う項目を返します。空の場合だけ「条件を揃えた比較」と記録します。推論型の比較では、違いがあっても登録と対局は拒否しません。

## Dataset の出所

`kadoka.technique_provenance` v1 の JSON は、`schema`、`schema_version`、`source_family`（固定値 `technique_reference`）、`technique_id`、`implementation_version`、`config_hash`、`participant_id` の7項目です。未知の項目は拒否します。対局出力への自動付与は未実装です。

## Preset との接続

`check_preset_binding` は、`technique_id` と同じ ID の Preset が [Preset カタログ](PRESET_CONTRACT_V1.md) にあり、game に対応することを確認します。全手法の Preset 登録は #302 の残りの作業です。

## 採用した案と退けた案

| 論点                  | 採用                                      | 退けた案と理由                                                                                         |
| ------------------- | --------------------------------------- | ----------------------------------------------------------------------------------------------- |
| manifest の置き場       | Pure AI 専用の型を足し、`technique_id` を結合キーにする | #209 の Technique Manifest を先に作る案は、別 Issue の範囲を決めてしまう。Preset manifest の拡張は、v1 が未知の項目を拒否するため互換を壊す |
| 個体ID                | 既存の `Participant` に写す                   | 専用の ID は、Rating と対局予定が使えなくなる                                                                    |
| 機械名の版               | `_v<版>` は任意で、付けたら一致が必要                  | 必須にすると、#474〜#489 の ID（`pure_beam_search` など）と合わない                                               |
| Minimal の League 登録 | 拒否する                                    | 任意で許す案は、常設の個体と benchmark の個体が混ざる                                                                |
| 計算条件の違い             | 項目を返す（学習専用の比較だけ必須）                      | 全比較で拒否する案は、Issue の「可能な限り」と、弱い手法も残す方針に反する                                                        |

## 未実装と依存

| 完了条件                     | 状態        | 必要なもの                                                                                          |
| ------------------------ | --------- | ---------------------------------------------------------------------------------------------- |
| #205 配下 Technique への適用   | 未実装       | #208（Strategy / Trainer 契約）、#209（Technique Manifest）、#210（探索ファミリ）、#212（再評価部品）。親は #205          |
| #302 との接続                | 一部（対応の検査） | #302 の全手法の Preset 登録                                                                           |
| 初期 Pure AI の League 一括投入 | 未実装       | 既存の個体（#475、#482、#484〜#486、#488）は独自の登録関数を持ちます。この manifest へ移すと個体ID が変わるため、手法ごとの移行と対局の実行を後続で行います |
| 公式 AI との比較 dashboard     | 未実装       | 初期投入の対局結果と #323（League GUI）                                                                    |
| 回帰監視                     | 未実装       | 初期投入の基準値と継続して回る League                                                                         |
