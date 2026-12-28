# 公式モデル昇格ゲート

- 目的: 候補モデルを公式モデル（Champion）と比べ、昇格・据え置き・追加対局のどれにするかを純粋関数で決めます。
- 状態: 実装済み（CMake に登録済みで、CTest で実行します）
- 最終確認日: 2026-12-28
- 親ページ: 設計書の目次（[doc/README.md](../README.md)）
- 関連: Issue #50（関連 #14）、[マニフェスト](../../tools/kadoka_best/include/kadoka/best/manifest.hpp)、[レーティング](../../tools/ai_league/include/kadoka/league/rating_store.hpp)

## 要約

公式モデルを無条件に更新せず、候補の評価結果が昇格条件を満たす時だけ昇格させます。判定は次の順に行います。

1. 対局数が公式と候補の下限を満たすか確認します。満たさなければ `needs_more_games` です。
2. 得点率（勝ち1、引き分け0.5、負け0）と、候補から公式を引いた rating 差を、方針に従って昇格条件にします。
3. 指定した安全指標が許容した悪化幅を超えていないか確認します。
4. 2と3が揃えば `promote`、揃わなければ `keep_champion` です。

各判定項目は、合否・実測値・閾値・比較記号・理由を持ちます。決定は `kadoka.champion_gate_decision` の version 1 として保存でき、履歴は `kadoka.champion_gate_history` の version 1 として保存できます。履歴はファイルへ保存・読み込みもできます（Issue #50）。

直前の公式モデルだけに勝つ候補を昇格させないため、相手別の成績・回帰局面・資源・較正をまとめた昇格証拠の評価と、resource profile ごとの Champion role 台帳も提供します（[昇格証拠と台帳](#昇格証拠と-champion-role-台帳)、Issue #50）。

対局の生成、自動チューニング、既存の評価ストアへの書き込みは対象外です。

## 背景と範囲

- 解決する問題: 候補が一時的に強く見えても公式を置き換えてしまうこと、そして判断理由が残らないことを防ぎます。
- 対象: 評価結果の入力、昇格条件の設定、判定、決定の保存と復元、決定履歴の保存と復元、決定履歴のファイル保存と読み込みです（Issue #50）。
- 対象外: 対局の実行、対局結果の永続化、パラメータ探索です。

## 要件

- 同じ入力には常に同じ決定を返すこと。
- 非有限値（NaN・無限大）と不整合な入力は、構造化された問題として拒否すること。
- 昇格条件（得点率・rating 差・両者の組み合わせ）を設定で変えられること。
- 決定の文書は形式名と版を持ち、未知の版を読み込まないこと。
- 決定は入力から再計算できること。保存された決定を書き換えても、読み込み時に検出できること。

## 設計

### 構成要素と責務

| 要素                       | 役割                                                       |
| ------------------------ | -------------------------------------------------------- |
| `EvaluationSummary`      | 1モデルの評価結果（モデル識別子、対局内訳、rating、安全指標）                       |
| `GateThresholds`         | 対局数の下限、得点率の下限、rating 差の下限、安全指標の規則                        |
| `GatePolicy`             | 昇格条件の組み合わせ（`rule`）と、安全指標欠落時の扱い（`require_safety_metrics`） |
| `validate_gate_input`    | 入力の検査。問題を `GateIssue`（コード・項目の経路・説明）の一覧で返す                |
| `evaluate_champion_gate` | 入力を検証し、判定項目を作って決定を返す                                     |
| `ChampionGateHistory`    | 決定を追加順に保持する追記専用の履歴                                       |
| `tally_match_results`    | 先後の視点を変換して対局結果を集計する（`league::GameResult` を利用）            |

モデル識別子には既存の `best::ArtifactReference` を、対局結果には既存の `league::GameResult` を使います。既存のヘッダーは読むだけで、変更していません。

### 判定の定義

- 得点率: `(wins + 0.5 * draws) / games`。対局数が0の時は0とします。
- rating 差: `候補の rating - 公式の rating`。
- 安全指標の悪化幅: 良い方向が低い指標は `候補 - 公式`、高い指標は `公式 - 候補` です。正の値は悪化を表します。

### 昇格ルール

| ルール                                | 昇格に必要な条件      |
| ---------------------------------- | ------------- |
| `score_rate`                       | 得点率が下限以上      |
| `rating_margin`                    | rating 差が下限以上 |
| `score_rate_and_rating_margin`（既定） | 両方            |
| `score_rate_or_rating_margin`      | どちらか          |

安全指標は、ルールに関係なく全て合格する必要があります。

### 決定の優先順位

1. 公式または候補の対局数が下限未満なら `needs_more_games` です。
2. 昇格ルールと安全指標が揃えば `promote` です。
3. それ以外は `keep_champion` です。

### 既定値と根拠

`GateThresholds` と `GatePolicy` の既定値は、既定のまま入力を検証に通し、標準的な候補を判定へ進める値です。

| 項目                        | 既定値                                 | 根拠                                                     |
| ------------------------- | ----------------------------------- | ------------------------------------------------------ |
| `min_games_champion`      | 100（仮の値、Issue #50で仕様確認）         | 得点率0.5の標本比率の標準誤差が約0.05となる規模です。下限0は検証で拒否するため、既定値は1以上にします。 |
| `min_games_candidate`     | 100（仮の値、Issue #50で仕様確認）         | 公式と同じ規模で候補を比べます。                                       |
| `min_score_rate`          | 0.5                                 | 候補が公式と同等以上の得点率であることを求めます。                              |
| `min_rating_margin`       | 0.0                                 | 公式を下回る rating の候補を昇格させないことを意味します。                       |
| `safety_rules`            | 空                                   | 安全指標は呼び出し側が指定します。指定が無い時は安全指標の判定を含みません。                 |
| `rule`                    | `score_rate_and_rating_margin`      | 得点率と rating の両方を求め、片方だけの偶然で昇格させないためです。                 |
| `require_safety_metrics`  | `true`                              | 安全指標の欠落を合格扱いにしないためです。                                  |

既定値は `tests/champion_gate_test.cpp` で、検証を通ることと標準的な候補が昇格することを確認しています。

### 入力検証

次の場合は問題として返し、決定は作りません。

- モデルの id と version、または安全指標名が空、制御文字を含む、または UTF-8 として不正。
- rating・閾値・指標値が NaN または無限大。
- rating 差や安全指標の悪化幅が有限値にならない（オーバーフロー）。再計算の段階で `non_finite_value` として拒否する。
- 勝ち・負け・引き分けの合計が対局数と一致しない。
- 公式と候補が同じモデル識別子。
- 得点率の下限が0から1の範囲外、または悪化幅の許容が負。
- 同じ安全指標の規則が重複。
- 公式または候補の対局数の下限が0。対局数0の候補が規則次第で昇格しうるため、下限は1以上に限ります。

安全指標の値が欠落している場合は入力エラーにしません。方針の `require_safety_metrics` に従い、判定項目を不合格または合格にします。

### 文書形式

決定の文書は、キー順を固定した JSON です。主な項目は次のとおりです。

- `format`: `kadoka.champion_gate_decision`
- `version`: `1`（それ以外は読み込みで拒否します）
- `decision`: `promote`、`keep_champion`、`needs_more_games` のいずれか
- `primary_passed`・`safety_passed`・`games_sufficient`: 各判定の合否
- `champion`・`candidate`・`thresholds`・`policy`: 入力そのもの
- `criteria`: 判定項目の配列（`name`・`kind`・`passed`・`measured`・`threshold`・`comparison`・`reason`）

数値は往復可能な最短表記で出力します。`measured` は実測値が無い時に `null` です。

履歴の文書は `format`・`version`・`entries` を持ち、`entries` に決定を追加順に並べます。

`ChampionGateHistory::append` は追記時にも読み込みと同じ検証を行います。入力の検証に失敗する決定、または入力から再計算した決定と内容が一致しない決定は `std::invalid_argument` を送出し、履歴に残しません。

### 読み込み時の検証

読み込みでは次を確認します。

1. JSON の構文が正しいこと。重複キー、未知のキー、NaN、深すぎる入れ子を拒否します。
2. 形式名と版が一致すること。
3. 列挙値が既知の名前であること。
4. 入力の検証に通ること。
5. 同じ入力から `evaluate_champion_gate` で再計算した決定と、保存された決定の文書内容が一致すること。

最後の検証により、`decision` だけを書き換えた文書も拒否されます。

## 昇格証拠と Champion role 台帳

実装は `tools/kadoka_best/include/kadoka/best/promotion_evidence.hpp`、試験は `tests/promotion_evidence_test.cpp` です（Issue #50）。

### 証拠と判定

`PromotionEvidence` は、基本ゲートの入力（AI固有指標は `safety_rules`）、相手別の成績（直前の公式・過去の公式・AI Pool・held-out、持ち時間ごと）、回帰局面の合否、資源使用量、較正誤差を持ちます。

- 相手ごとの差は、直接対局では `候補の得点率 - 0.5`、他の相手では `候補の得点率 - 公式の得点率` です。
- 総合差は相手ごとの差の単純平均です。不確かさは標準誤差です（全勝でも0にならないよう、分散の計算だけ勝敗0.5局ずつを足します）。
- 必須区分・持ち時間の種類・局数・回帰局面・資源の項目が足りなければ `needs_more_evidence`、不合格の条件があれば `reject`、なければ `promote` です。
- 結果には総合差、不確かさ、最悪の相手の差と位置、回帰数と最大重大度、資源の相対増減、較正の増減、理由を保存します。

### 案の比較

| 論点 | 採用 | 退けた案と理由 |
| --- | --- | --- |
| 版の扱い | 決定文書 v1 は変えず、台帳を別形式にします | v1 へ項目を足す案は、既存の利用者と保存済み文書を壊します |
| 総合差の重み | 相手ごとに等しい重み | 局数の重みは、直接対局を増やすほど狙い撃ちが有利になります |
| 合格の統計条件 | 点推定の下限と片側下限の下限を併用します | 片側下限が0超の条件は、小さな改善の検出に多くの局数が必要です |
| 保存 | 操作の履歴を再生して復元します | 現在の状態だけの保存は、改ざんと経緯を確認できません |
| 公式 default | role を指す別の pointer を明示操作で変えます | 登録や昇格で自動的に切り替える案は、意図しない切り替えが起こります |

### 既定値と推定

`tools/kadoka_best/estimate_promotion_thresholds.py` は、6相手・各200局・引き分け率0.1の合成データ（改善・同等・悪化・狙い撃ち・1相手の崩れ）で閾値の組を比べます。局数200、平均差の下限0.01、最悪の相手の許容0.10を採りました（改善の昇格率約0.94、悪化約0.00、狙い撃ち約0.13、崩れ約0.02）。最上位の組との指標差は0.005で、悪化幅の許容に余裕がある組を選びました。同等の候補の昇格率は約0.33です。

持ち時間2種類、片側下限 -0.03（z=1.645）、minor の回帰2件まで、回帰局面1件以上、資源増加10%まで、較正悪化0.02まで、profile の区別10%は仮の値です（Issue #50）。major と critical の回帰は0件とします。

### Champion role と公式 default

`PromotionLedger` は role（例: CPU版・低memory版）ごとに保持者を持ちます。登録時は、他の role と資源 profile が区別でき、Pareto 支配されていないことを求めます。支配の比較は、資源の項目が同じ role の間だけで行います。昇格後に支配された role は `dominated_roles` で報告し、自動では削除しません。過去の保持者がいる role の評価では、その保持者との対局も必須です。

公式 default は `set_official_default` で指定する role への pointer です。その role で昇格すると、公式モデルも新しい保持者になります。

### 接続していない部分

対局結果からの成績の作成（世代比較・League、Issue #323）と、かたいやつの防御指標（Issue #201）の受け渡しは未接続です。呼び出し側が `PromotionEvidence` に値を入れます。

### 失敗時

不正な入力は `std::invalid_argument`、壊れた台帳や改ざんされた台帳は `std::runtime_error` です。台帳のファイル入出力は持たず、文字列の保存と読み込みまでです。

## 動作フロー

```mermaid
flowchart TD
    A[GateInput] --> B{入力検証}
    B -- 問題あり --> E[GateIssue一覧を返す]
    B -- 問題なし --> C{対局数は下限以上か}
    C -- いいえ --> N[needs_more_games]
    C -- はい --> D{昇格ルールと安全指標は揃うか}
    D -- はい --> P[promote]
    D -- いいえ --> K[keep_champion]
```

## インターフェース

- 呼び出し元: 将来の公式モデル更新処理（本作業の範囲外）です。
- 呼び出し先: 既存の `ArtifactReference`、`league::GameResult` です。
- 永続化: `serialize_champion_gate_decision` と `serialize_champion_gate_history` が文字列を返します。履歴のファイル保存は `save_champion_gate_history` が行い、一時ファイルを作ってから置き換えます（Issue #50）。`load_champion_gate_history` は保存済みのファイルを検証して復元します。保存先のパスは呼び出し側が決めます。
- 互換性: 文書の版は1です。項目を変える時は版を上げます。

## 失敗時・運用

- 入力が不正な時: `GateEvaluation::issues` に構造化された問題が入ります。決定は作られません。
- 文書が壊れている時: `std::runtime_error` を送出します。履歴は途中まで読まず、全体を拒否します。
- 保存時の不正: `std::invalid_argument` を送出します。
- 決定の再計算が一致しない時: 改ざんまたは実装の差異とみなし、読み込みを拒否します。
- 履歴ファイルの保存に失敗した時: `std::runtime_error` を送出し、一時ファイルを削除します。既存の保存先は変更しません（Issue #50）。
- 履歴ファイルが無い、または壊れている時: `load_champion_gate_history` は `std::runtime_error` を送出します。空の履歴から始めるかは呼び出し側が決めます（Issue #50）。
- 電源断への耐性: fsync は行わないため、保存中の電源断に対する耐性は未対応です（Issue #50 の後続で扱います）。

## 検証

- テスト: `tests/champion_gate_test.cpp`（境界値・追記検証・対局数0の拒否・履歴ファイルの保存と読み込みを含む）
- 履歴ファイル: 保存後に一時ファイルが残らないこと、置き換え、途中で切れたファイルと改ざんの拒否、存在しないファイルの拒否、保存先フォルダが無い時に既存ファイルと一時ファイルを作らないこと（Issue #50）。
- 正常系: 昇格、据え置き、追加対局、各昇格ルール、安全指標の許容内外、欠落時の扱い、履歴の往復。
- 異常系: NaN・無限大、対局内訳の不整合、同一モデル、範囲外の閾値、重複規則、制御文字、不正な UTF-8、未知の版、形式名の違い、改ざん、壊れた JSON、重複キー、NaN の JSON 値。
- 境界: 対局数・得点率・rating差・安全指標の悪化幅について、ちょうどの値は合格、わずかに下回る値（または超える値）は不合格。
- 追記: 改ざんされた決定、対局数の下限0を含む不正な決定の追記は拒否し、履歴を変えない。
- 読み込み: 外部入力の失敗（JSON の不正、改ざん、対局数の下限0を含む不正な入力）は、単体の読み込みでも履歴の読み込みでも `runtime_error` で拒否します。追記の直接呼び出しの不正は `invalid_argument` です。
- 確認コマンド: `g++ -std=c++20 -Wall -Wextra -Werror -I tools/kadoka_best/include -I tools/ai_league/include tests/champion_gate_test.cpp tools/kadoka_best/src/champion_gate.cpp`（AddressSanitizer と UBSan でも実行し、問題はありませんでした）

## 関連資料

- 実装: `tools/kadoka_best/include/kadoka/best/champion_gate.hpp`、`tools/kadoka_best/src/champion_gate.cpp`
- テスト: `tests/champion_gate_test.cpp`
- 目次への登録: 済みです（doc/README.md から参照しています）
