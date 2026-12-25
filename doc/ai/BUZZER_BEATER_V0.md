# ブザービーター v0 設計

- 目的: 勝敗とは独立に「終局へ近づくこと」を評価する部品（終了理由の分類・Endability・終局圧力・プリセットと Outcome Floor・手数の平均と中央値・残り手数の記録）と、その選択規則を定める。
- 状態: v0 部品実装（Issue #405 の一部）。純粋関数と分析器は実装済み。探索からの証拠抽出・実対局の計測・Registry 登録・Pure/Reference 登録・Dashboard は後続単位（下の未解決事項）。
- 最終確認日: 2026-12-25
- 関連文書: [ISSUES_428-357（#405 の完了条件）](../ai_catalog/ISSUES_428-357.md)、[Specialty 共通骨組み](../../tools/specialty)、[REPETITION_ADJUDICATION](../specifications/REPETITION_ADJUDICATION.md)、[IMPASSE_ADJUDICATION](../specifications/IMPASSE_ADJUDICATION.md)

## 要約

ブザービーターは「勝敗だけでなく、このゲームを終局へ近づけること」を独立した目的として評価する公式AIです。本文書の v0 は、その評価に使う部品を定めます。終了理由はルール上の終了（詰み・合法手なし・千日手）と探索の打切りを区別します。探索の証拠から終局密度・強制応手の割合・Endability・期待残り手数・終局圧力を計算します。プリセット（SANE・BALANCED・END_IT・PURE_END_GAME）は勝敗の重みと終局性の重みを決めます。SANE は Outcome Floor で基準評価が最善から許容幅の外の候補を除きます。

## 範囲

- 対象: `tools/specialty/include/kadoka/specialty/termination.hpp`、`tools/specialty/src/termination.cpp`（ライブラリ `kadoka_shogi_termination`）、`tests/termination_test.cpp`（試験 `kadoka_termination_test`）。
- 実装済み: 終了理由の分類（`TerminalReason`、`classify_terminal_reason`）、プリセットの重み（`preset_weights`）、設定の検査（`validate_termination_config`）、分析器（`TerminationAnalyzer::analyze`）、候補の選択（`select_termination_candidate`、Outcome Floor を含む）、手数の平均と中央値（`summarize_game_lengths`）、早まりの判定の部品（`is_earlier_termination`）、残り手数の記録（`make_remaining_plies_records`）。
- 未実装: 下の「未解決事項」を参照。

## 終了理由

| 値 | 意味 | ルール上の終了 |
| --- | --- | --- |
| Ongoing | 終了していない | いいえ |
| Checkmate | 詰み | はい |
| NoLegalMoves | 合法手が無い | はい |
| Repetition | 千日手・連続王手の反則 | はい |
| SearchCutoff | 探索の打切り | いいえ（実際の終局ではない） |

`SearchCutoff` は残り手数の記録に使わない。記録は `is_rule_terminal` が真の終了理由に限る。

## 分析（Endability と終局圧力）

入力は探索の証拠（`SearchTerminationEvidence`）。出力は `TerminationAnalysis`。

- 終局密度 = 終局が見つかった節点数 / 探索節点数（P_terminal_within_H の代理値）
- 強制応手の割合 = 強制応手数 / 合法応手数（合法手が0なら0）
- 期待残り手数: 終局が見つかれば平均手数、見つからなければ H（打切り値であり真の残り手数ではない）
- Endability = 密度・強制応手の割合・(1 - 期待残り手数 / H) の均等平均
- 終局圧力 = alpha * 密度 - beta * (期待残り手数 / H)、[-1, 1] に収める

alpha・beta・H の初期値は実測前の提案（#405）。

## プリセット

| プリセット | 勝敗の重み | 終局性の重み | Outcome Floor | 選択 |
| --- | --- | --- | --- | --- |
| Sane | 1 | 1 | あり | 基準評価が最善から epsilon 以内の候補から終局圧力が最大のもの |
| Balanced | 1 | 1 | なし | 勝敗と終局圧力の加重和が最大のもの |
| EndIt | 0.25 | 1 | なし | 同上（勝敗の重みが小さい。0.25 は初期値。#405） |
| PureEndGame | 0 | 1 | なし | 終局圧力が最大のもの（参照用。負けでも短い終局を選び得る） |

同点は添字が小さい方を選ぶ。Outcome Floor の epsilon の初期値は 50 cp（#405）、基準評価の正規化幅は 1000 cp（#405）。

## 手数の統計と早まりの判定

- `summarize_game_lengths`: 平均と中央値（偶数個は中央2つの平均）。
- `is_earlier_termination`: 候補側の平均手数が基準側より厳密に小さい時だけ真。許容差は実測後に定義する（#405）。

## 残り手数の記録

`make_remaining_plies_records(total_plies, reason)` は `ply_index` 0 から `total_plies` までの各局面について、残り手数 `total_plies - ply_index` と終了理由を返す。終了理由がルール上の終了でなければ例外にする。

## 試験

`tests/termination_test.cpp` が次を検証する: 終了理由の分類、プリセットの重み、Endability と終局圧力の式、不正入力の拒否、SANE の Outcome Floor、PURE と END_IT の選択、同点の扱い、手数の平均と中央値、残り手数の記録、早まりの判定。

## 未解決事項（後続単位）

- 探索からの `SearchTerminationEvidence` の抽出（探索器の出力契約が未定。仕様不足 #405）。
- 実対局での Buzzer vs Snail の計測と、実測による alpha・beta・H・epsilon の決定（対局実行の仕組みに依存。#405）。
- 実対局の残り手数の記録の保存（対局の終了時の保存形式が未定。仕様不足 #405）。
- Pure/Reference の名前付き参照（`pure_termination_probability_v1` など。#317 の登録方式に依存）。未着手。
- Buzzer Dashboard（GUI。#323 に依存）。未着手。
- 学習型の残り手数の予測（#405 の Learned v1 以降。本 v0 の範囲外）。
- `make_remaining_plies_records` は `total_plies` が uint32 の最大値のとき、`ply_index` の繰り返しが上限で止まらない恐れがある（未修正・試験なし。#405）。
