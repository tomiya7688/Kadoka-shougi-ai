# 欠落リスト: 真昼のほうき星

- 目的: 対象 AI の設計にあって未実装の項目を、完了条件ごとに一覧にします。

- 最終確認日: 2026-12-18

- 対象: Issue #308（親 #205、関連 #16 #302。実装着手仕様 v2 は #217、#428、#498、#500 を参照）

- AI 本体: 未作成（着手時点）。このリストの「未実装」が実装の全体を指します。

- 読み方: 「未実装」は、実装が見つからなかったもの。「未確認」は、設計書や Issue 本文に値・仕様が無く、実装時に決めたもの（実装の有無ではありません）。

- 状態: 未承認（承認欄は空。未確認の項目は、本作業で Issue 番号つきの仮値として決めた）

- 確認: `gh api repos/tomiya7688/Kadoka-shougi-ai/issues/308 --jq .body` の全文、`rg` による既存実装の探索（`tools/risk_search` の固定 CVaR のみ、分布型 Value は無し）

## 1. 完了条件の表（本文の 14 件）

| 完了条件                                    | 設計書                                                      | 実装（着手時点）                              | 状態           |
| --------------------------------------- | -------------------------------------------------------- | ------------------------------------- | ------------ |
| 公式AI manifest                           | `doc/ai/HIRUMAE_HOUKIBOSHI_V1.md`（本作業で作成）                | なし                                    | 未実装          |
| Distributional Value model              | 本文「Value表現候補」                                            | なし（NN 学習の基盤なし）                        | 未実装          |
| 複数distribution representationのbenchmark | 本文「Value表現候補」                                            | なし                                    | 未実装          |
| calibrated win/return distribution      | 本文「Calibration」                                          | なし                                    | 未実装          |
| adaptive risk decision                  | 本文「Decision Policy」「Risk Context」                        | `tools/risk_search` の固定 CVaR のみ（適応なし） | 未実装          |
| 優勢/互角/劣勢でのrisk policy検証                 | 本文「「守るAI」ではない」                                           | なし                                    | 未実装          |
| search integration                      | 本文「Searchとの統合」                                           | なし                                    | 未実装          |
| same-compute scalar baseline A/B        | 本文「Strength-first昇格条件」                                   | なし（対局基盤 `tools/usi_match` は既存）        | 未実装          |
| AI Pool / League登録                      | `doc/development/AI_BUILD_QUEUE.md` 行 12                 | なし                                    | 未実装          |
| held-out opponent benchmark             | 本文「Strength-first昇格条件」                                   | なし                                    | 未実装          |
| latency/memory/strength Pareto評価        | 本文「Pareto評価」                                             | なし                                    | 未実装          |
| checkpoint/versioning                   | 本文「Calibration」（model version と calibration version の分離） | 汎用の `tools/checkpoint_store/` のみ      | 未実装（本 AI 向け） |
| 賢者メリースライムRisk-aware Expert I/F          | 本文「賢者メリースライムとの関係」                                        | なし                                    | 未実装          |
| 汎用Distributional/Risk Presetとの分離        | 本文「中核思想」「完了条件」                                           | なし                                    | 未実装          |

## 2. 設計にあるが値・仕様が無い項目（未確認）

| 項目                  | 本文の記述        | 本作業での扱い                                                      |
| ------------------- | ------------ | ------------------------------------------------------------ |
| Value 表現の採用         | 候補 A/B の列挙のみ | categorical（W/D/L 相当の支持点）と quantile の 2 種を実装し、benchmark で比べる |
| quantile 数・支持点      | 記載なし         | 既定 9 分位（0.1〜0.9）。#308 で実測後に定める                               |
| 勝ち・負けの閾値            | 記載なし         | 値域 [-1, 1] の 0.5 超を勝ち、-0.5 未満を負けとする（#308）                    |
| 優勢・劣勢の境界            | 記載なし         | 期待値 ±0.25 を境界とする（#308）                                       |
| 残り時間の境界             | 記載なし         | 残り 1 秒未満で分布計算を省く（#308）                                       |
| 不確実性の閾値             | 記載なし         | 分散 0.25 以上を追加探索の候補とする（#308）                                  |
| risk policy の重み     | 記載なし         | ev / safe / upside の固定重みを実装し、学習での決定は未実装（#308）                |
| calibration の bin 数 | 記載なし         | ECE は 10 bin（#308）                                           |
| 採用条件の数値             | 「閾値は実測後に定義」  | 未定。実測が無いため採用判定は行わない（#308）                                    |

## 3. 本文の矛盾・未確定（Issue 番号つき）

1. **学習対象と本作業の範囲が一致しない（#308）**: 完了条件は NN の学習と League 対局を含むが、学習データ（AI Pool 対局、深い探索による relabel）と学習基盤は本リポジトリの作業範囲外で、本作業では推論・選択の純粋ロジックと検証器までを扱う。
2. **Distributional Value の学習器が未定（#308、#217）**: 出力層、損失、学習データの形式が決まっていない。
3. **「実装着手仕様 v2」の内部型名は既存コードに合わせる指示（#308）**: 既存の `tools/risk_search` の型名に合わせる必要があるが、対応する分布型は無い。
4. **risk-sensitive backup の採否（#308）**: 全ノード適用は独立 A/B 後に採る方針のみで、A/B の実施条件が無い。
5. **AI Pool / League 登録の手続き（#308、#428）**: 登録先の形式が本文に無い。`doc/development/AI_BUILD_QUEUE.md` の手順に従う。
6. **「未学習評価」の意味（#308、#428）**: 初期重みか前世代かが未定。
7. **メリースライムの Expert I/F の正本（#308、#16、#443）**: #16 の Meta-AI 設計と #443 のどちらを正とするか未確定。
8. **教師の循環（#308、#302）**: 他公式 AI の出力を教師にする場合の上限と循環の扱いが未定。
9. **関連 Issue の記載不足（#308）**: #217、#428、#498、#500 は本文の後段にのみ書かれている。

## 4. 本作業の到達範囲

- 実装する: 分布型（categorical、quantile）、共通の指標 I/F、calibration 指標、risk policy と選択、root reranking、追加探索候補、manifest と version 分離、メリースライム向け Expert の報告形式、表現の benchmark（合成データ）、単体テスト。
- 実装しない（未達として報告する）: NN の学習、AI Pool 対局、same-compute A/B の実対局、held-out opponent の実測、latency / memory の実測、League 登録、メリースライムへの実接続。

## 5. 関連

- [AI 構築キューと並列担当の手順](../AI_BUILD_QUEUE.md)
- [欠落リストの一覧](../GAP_LISTS.md)
