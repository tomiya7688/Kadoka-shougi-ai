# Game Concept Ontology v1（抽象概念辞書）

- 目的: 5ゲームで共有できる抽象概念（例: 機動力・危険度）を、安定した英字IDと説明・対象ゲームの組として機械可読に定義し、ゲーム固有の要素から概念への写像を検査付きで扱える純粋部分を定めます。
- 状態: 一部実装済み（Issue #283）。辞書の登録、ID・重複・空の検査、ゲーム固有要素から概念への写像の検査、Adapterの推定器・教師ラベル源の有無の宣言と検査を実装しました。局面への接続と学習は未実装です（依存: Core / 学習基盤。Issue #283）。
- 最終確認日: 2026-12-25

> 要約: 概念は、ゲームごとの行動や局面の特徴に依存しない「思想の共通語」として登録します。各概念は英字のsnake_caseのIDを持ち、説明と対象ゲームを1つ以上宣言します。ゲーム固有の要素（例: 持ち駒を打つ手）は、そのゲームが対象とする概念へだけ写像できます。宣言に無い概念を使う写像、同じ要素の二重の写像、空の名前、同じIDの重複は拒否します。

この文書の日本語版が正本です。

## 範囲と対象外

- 対象（実装済み）: 概念の登録（ID・説明・対象ゲーム）、ID形式・重複・空の検査、ゲームごとの対象概念の列挙、ゲーム固有の要素から概念への写像の登録と検査、Adapterの推定器・教師ラベル源の有無の宣言（`declare_concept_support`）と、宣言に無い概念の判定（`is_declared_for_game`）。
- 対象外（未実装。依存: Core / 学習基盤。Issue #283）: 個々のゲームの局面への接続、概念の推定器（concept estimator）と教師ラベル（label source）の実装、学習（補助学習）への利用。
- 対象外（未実装。Issue #283）: 辞書の外部ファイル（JSON等）からの読込。現時点の辞書は C++ の定数（`kInitialConcepts`）と登録APIで扱います。
- 補助学習や分析で宣言をどう使うか（利用の規則）は仕様が未定のため、この文書では扱いません（仕様不足。Issue #283）。
- 5ゲームそれぞれの Adapter クラスとの接続は未実装です（Adapter の一覧が本リポジトリに無いため。Issue #283）。

## 初期概念（12種）

IDは外部データとの対応キーのため変更しません。対象ゲームは定数に含めず、登録時に呼び出し側が指定します（`register_initial_concepts`）。

| ID                        | 説明                    |
| ------------------------- | --------------------- |
| `optionality_mobility`    | 将来の選択肢の多さと駒の動きやすさ     |
| `initiative_tempo`        | 先手を取れているか、手番の勢い       |
| `risk`                    | 失敗したときに失うものの大きさ       |
| `uncertainty`             | 局面の評価や相手の意図がどれだけ不確かか  |
| `resource`                | 持ち駒・手札・時間などの使える資源     |
| `irreversible_commitment` | 取り消せない決断をどれだけ含むか      |
| `forcingness`             | 相手の応手を限定する強制性の高さ      |
| `stability`               | 局面が崩れにくく安定しているか       |
| `exposure`                | 自分の弱点や脆い部分が相手から狙える度合い |
| `local_global_tradeoff`   | 局所的な得と全体の方針との釣り合い     |
| `horizon`                 | 先の見通しを立てる範囲の長さ        |
| `recovery_potential`      | 不利になったときに立て直せる余地      |

## IDと検査の規則

- ID形式: 1文字以上64文字以下。先頭は英小文字、以降は英小文字・数字・アンダースコアのみ。
- 説明: 空でないこと。
- 対象ゲーム: 1つ以上で、空の名前と同じ名前の重複を含まないこと。
- 登録の重複: 同じIDの概念は2回登録できません。
- 写像: (ゲーム名, 要素名) の組は1つだけ持てます。両方とも空でないこと。写像先の概念は辞書に登録済みで、そのゲームが対象に含むこと。
- 推定器・教師ラベル源の宣言: (ゲーム名, 概念ID) の組は1つだけ持てます。ゲーム名は空でないこと。概念は辞書に登録済みで、そのゲームが対象に含むこと。推定器と教師ラベル源の有無は真偽値で持ちます。宣言に無い (ゲーム, 概念) は `is_declared_for_game` で false になります。
- 拒否の方法: 不正な入力は `std::invalid_argument` を送出し、辞書は変更しません。

## #258 の概念表との関係

Issue #258（Concept Transfer）の `Concept` 列挙（8種、ID例: `mobility_future_options`）は、現在の `origin/main` には入っていません（ブランチ `claude/ai-issue-258-w64-1798020808` にのみ存在）。そのため本実装では再利用せず、IDも一致させていません。#258 がマージされた後に、次の対応で統合する方針です（統合は Issue #283 の後続作業）。

| #258 の ID                 | 近い #283 の ID                                 |
| ------------------------- | -------------------------------------------- |
| `mobility_future_options` | `optionality_mobility`                       |
| `tempo_initiative`        | `initiative_tempo`                           |
| `risk`                    | `risk`                                       |
| `uncertainty`             | `uncertainty`                                |
| `resource_preservation`   | `resource`                                   |
| `irreversible_damage`     | `irreversible_commitment`（同一ではない。統合時に定義を見直す） |
| `tactical_forcing`        | `forcingness`                                |
| `long_term_stability`     | `stability`                                  |

#258 にだけ無い概念は `exposure`、`local_global_tradeoff`、`horizon`、`recovery_potential` の4種です。

## 実装の場所

- ヘッダ: `tools/concept_ontology/include/kadoka/concept_ontology/concept_ontology.hpp`
- 実装: `tools/concept_ontology/src/concept_ontology.cpp`
- CMake: ライブラリ `kadoka_shogi_concept_ontology`、テスト `kadoka_concept_ontology_test`
- テスト: `tests/concept_ontology_test.cpp`

## 未実装と後続

- 5ゲームの名前は本リポジトリに一覧が無いため、対象ゲームの確定は登録側に任せています（Issue #283）。
- 局面への接続、補助学習への利用、推定器・教師ラベル源の実体（依存: Core / 学習基盤。Issue #283）。
- 各 Game Adapter 実装からの宣言の呼び出し（Adapter 実装の後。Issue #283）。
- 外部ファイルからの辞書読込（Issue #283）。
- #258 の概念表との統合（#258 のマージ後。Issue #283）。

## 仕様不足（#283）

Issue #283 の本文だけでは決まらない点です。推測では決めず、次の既定値で進めています。

- 失敗時の扱い: 本文に記載がありません。既定値として、不正な入力は `std::invalid_argument` を送出し、辞書を変更しません。
- 5ゲームの名前と、各概念をどのゲームに割り当てるか: 本リポジトリに一覧がありません。登録側（呼び出し側）が指定します。
- Game Adapter の一覧と、宣言（`declare_concept_support`）を呼び出す場所: Adapter の一覧が本リポジトリに無いため未定です。
- 推定器（concept estimator）と教師ラベル源（label source）の実体、および補助学習や分析での宣言の利用規則: 未定です。
- 辞書の外部ファイル（JSON等）の形式: 未定です。
- `irreversible_commitment` と #258 の `irreversible_damage` の同一性: 本文と #258 の定義が一致しないため、統合時に定義を見直します。

## 関連

- [Issue #283 の要求（Issue カタログ）](../ai_catalog/ISSUES_301-252.md)
- 親Issue: #205（Cross-game Representation Transfer の親）
