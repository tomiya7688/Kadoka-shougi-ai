# 欠落リスト: mada-nai

- 目的: 対象 AI の設計にあって未実装の項目を、完了条件ごとに一覧にします。

- 最終確認日: 2026-12-18

- AI 本体: 未作成（キュー未着手のため、このリストの「未実装」が実装の全体になります）

- 読み方: 「未実装」は、実装が見つからなかったもの。「未確認」は、設計書や Issue 本文を読めなかったもの（実装の有無ではありません）。

- 状態: 未承認（承認欄は空。未確認の項目を確認してから、主担当が日付を書く）

- 位置づけ: [AI 構築キュー](../AI_BUILD_QUEUE.md) の手順3 の下書き。実装の根拠にはまだしない。

- 対象: origin/main（`git fetch -q origin` 後）。Issue は REST（`gh api`）で確認。

- 確認日: 2026-12-18

- 注意: 本文に子 Issue の列挙はなく、`sub_issues` API も 0 件でした。下表の関連 Issue は本文・コメント・カタログ（`doc/ai_catalog/ISSUES_301-252.md`）から拾った参照です。

- 本文のコメント（3件、2026-12-15〜16）に設計深掘りがあります。「予測精度ではなく Planning 後の勝率を最適化する」「Model Error を第一級 failure にする」「promotion gate」など。

## 1. 完了条件（本文の「完了条件」7項目）

| 項目                                 | Issue                                                                         | 設計書                                                                                                                                   | 実装（origin/main）                                                                                                                       | 状態                                                                                                                 |
| ---------------------------------- | ----------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------ |
| 汎用 World Model preset とは独立した公式AI定義 | #301（定義）、#205（親）                                                              | `doc/ai/PRESET_CONTRACT_V1.md` は契約として「まだない世界」を公式AIと定義。個体の設計書は未作成（`doc/ai/` に #301 用なし）                                                | `ai_package/include/kadoka/ai_package/preset_manifest.hpp`（汎用 preset）。公式AI個体の定義ファイルは見つからず                                             | 未実装                                                                                                                |
| 学習 / 推論 / checkpoint 設定            | #301、#221（MuZero系 representation/dynamics/prediction の分離）、#226（想像ロールアウト）      | `doc/training/TRAINING_RECIPE_V1.md`、`doc/training/CHECKPOINT_MANAGER_V1.md`、`doc/training/TRAINING_CHECKPOINT_V1.md`                 | `tools/training_recipe/`、`tools/checkpoint_manager/`、`tools/checkpoint_store/`、`tools/preset_checkpoint/`（すべて汎用。World Model 固有の設定は無し） | 未実装（汎用基盤のみ）                                                                                                        |
| Standard baseline（GTX1080級）        | #301、#312（Gumbel 系の GTX1080 Standard）、#331（潜在 World Model の Standard profile） | 該当する #301 用の設計書は無し。`doc/ai_catalog/ISSUES_356-302.md` に Standard 候補の記述あり                                                              | 無し                                                                                                                                    | 未実装。Standard の具体値（VRAM・時間・サイズ）は本文に無し                                                                               |
| League 登録                          | #301、#323（League GUI）、#428（対戦からの学習）                                           | `doc/ai/PARTICIPANT_REGISTRY_V1.md`、`doc/ai/LEAGUE_MATCH_SCHEDULER_V1.md`、`doc/ai/LEAGUE_RATING_STORE_V1.md`                          | `tools/kadoka_best/include/kadoka/best/participant_registry.hpp`、`tools/ai_league/`（汎用）。#301 個体の登録は無し                                 | 汎用の登録口のみ。個体の登録は未実装                                                                                                 |
| benchmark                          | #301（本文の評価指標）、#428（GTX1080 benchmark）、#323                                    | `doc/specifications/HEADLESS_MATCH_RUNTIME.md`、`doc/specifications/USI_MATCH_RUNNER.md`                                               | `tools/usi_match/usi_match.py`（汎用の対局実行）。World Model 固有の計測（inference latency、search efficiency、calibration）は無し                         | 未実装                                                                                                                |
| 強さ改善 loop                          | #301、#428                                                                     | `doc/training/LEARNING_CYCLE_RECORD_V1.md`、`doc/training/LEAGUE_LEARNING_TRIGGER_V1.md`、`doc/training/LEAGUE_LEARNING_ADOPTION_V1.md` | `tools/league_learning/`（learning_trigger.py、adoption_gate.py、learning_cycle_record.py。汎用）                                            | 汎用基盤のみ。#301 個体への接続は無し                                                                                              |
| manifest / versioning              | #301、#217（履歴付き局面の共通基盤）                                                        | `doc/ai/KADOKA_BEST_MANIFEST_V1.md`、`doc/specifications/CHAMPION_GATE.md`                                                             | `tools/kadoka_best/include/kadoka/best/manifest.hpp`、`tools/kadoka_best/src/champion_gate.cpp`（汎用）                                    | 汎用基盤のみ。checkpoint identity（本文コメント: representation/dynamics/prediction の重み＋planner 設定＋budget＋dataset recipe）を持つ型は無し |

補足（本文にある指標・評価の対応）:

- League rating / matchup matrix → `tools/ai_league/src/rating_store.cpp`（汎用）。#301 用の集計は無し。
- 同一 compute での勝率 / inference latency / search efficiency / calibration → 読了（Issue 本文を確認）。計測の実装は未実装（`git grep` で latency・calibration の一致は無し。汎用の信頼度部品 `tools/confidence_scorer/` はあるが World Model 用の接続は無し）。
- old-generation regression / heterogeneous held-out robustness → 読了（Issue 本文を確認）。実装は未実装（`git grep` で regression・held-out の一致は無し。`tools/league_dataset/export_games.py` は manifest の generation 欄のみ、`tools/league_learning/` は汎用の採用 gate）。

## 2. 設計にあるが未実装（Issue 番号つき）

- 設計書そのものが未作成: `doc/ai_catalog/ISSUES_301-252.md` は「設計書: 未作成」。本文の「実装着手仕様 v2」（encoder → action-conditioned latent transition → reward/value → 有限 horizon planning）が唯一の設計素材（#301）。
- World Model 本体（representation / latent dynamics / reward / policy+value / planning / uncertainty / Orchestrator）の実装は origin/main に無し（`tools/`・`engine/` を grep して「latent」「world model」「muzero」「gumbel」の一致は、カタログと doc のみ）。関連 Issue: #221（MuZero 系・研究枠、未実装）、#226（DreamerV3 系・研究枠、未実装）、#331（潜在 World Model の公式AI・未実装）。
- 依存: #217（履歴付き局面・合法手・終局判定の共通基盤、open）。本文の「共通」に指定あり。
- 依存: #323（League GUI、open）・#428（リーグ対戦からの学習、open）。コメントの「#323で比較」は #323 の完了が前提。
- 探索の比較（PUCT / Gumbel / latent MCTS / sampled actions / hybrid verification）: #312（Gumbel 公式AI）と #222（Sampled MuZero）の範囲。いずれも未実装。
- Promotion gate（previous best・historical checkpoints・heterogeneous league・hard/failure positions・held-out opponents・model-error suite・time controls）: 汎用の `tools/kadoka_best/src/champion_gate.cpp` はあるが、model-error suite は無し。
- Model error の計測（1-step / k-step / value / ranking consistency、failure taxonomy、model exploitation の監視）: 未実装。関連 Issue はコメント記載のみ（独立 Issue なし）。
- Reanalysis（old games を新 World Model で再解析）: `tools/relabeler/`、`tools/bad_move_label/` などは汎用。World Model 版は無し。

## 3. 本文の矛盾・未確定（Issue 番号つき）

1. 評価指標の矛盾（#301 本文）: 上部の「評価」は League rating・同一 compute 勝率・latency など。下の「AIの存在目的・改善判定（#428 対応）」は「Elo・予測精度・計画寄与」。さらに 2026-12-16 のコメントは「予測精度ではなく Planning 後の勝率を最適化」。3 つの定義が揃っていない。
2. 閾値未定（#301）: 採用条件「閾値は実測後に定義」。改善判定の数値が無い。
3. 失敗時の扱い未記載（#301）: カタログも「本文に記載なし」。
4. Standard 構成の具体値未定（#301）: 「GTX1080級で扱える Standard」とあるが、VRAM・時間・latent 次元・rollout 深さの値は無い。
5. Orchestrator の定義なし（#301）: 想定構成に出てくるが、役割・入出力の記述は無い。
6. 「モデルを使わない探索」は非目標（#301）だが、「非学習型には学習を強制しない」とも書いてある。非学習型の扱い（Standard に含めるか）が不明。
7. 「強さに有効なら他の共通部品も組み込む」（#301）と、「固有の目的を満たす」採用条件の関係が不明。共通部品（Gumbel・replay 等）の採否基準は「実測で決める」のみ。
8. 重複の可能性: #331（潜在 World Model の公式AI）も「未知ゲームで強くなる公式AI」で、World Model を核にした公式AI。#301 と役割（Shougi 専用か汎用か）の線引きが本文に無い。
9. 「まだない世界」の位置づけ: 本文は「手法名ではない」と明記。PRESET_CONTRACT_V1 の「World Model は誰でも使える」と整合。ただし #221 が「強さ以外」（研究枠）に分類されているため、#301 との関係（同じ World Model を研究枠と強さ枠で二重に扱う）が未確定。

## 4. 確認できなかったもの（未確認）

- 子 Issue: 読了（Issue 本文を確認）。本文・`sub_issues` とも無し。コメントに子 Issue の番号は無し（#323・#428 は参照のみ）。
- `ai_package/` の公式AI 定義ファイル: 未実装。`git ls-tree` の `ai_package/` 25 ファイルに公式AI 個体の定義は無く、`preset_manifest.hpp` の official_reference は汎用の種別名のみ。
- 計測系（inference latency / calibration の実測）: 未実装。`git grep` で latency・calibration の一致は `tools/confidence_scorer/`・`tools/ai_league/`・`tools/usi_match/` のいずれにも無し。

## 承認

- 承認日: （未承認）

## 5. 実装結果（2026-12-18）

- 実装した完了条件: 個体定義（`tools/mada_nai/mada_nai_definition.py`）、Standard 構成（`mada_nai_baseline.py`、値は #301 の仮）、計測（`mada_nai_benchmark.py`）、改善 loop（`mada_nai_loop.py`、`league_learning` の既存部品を利用）、manifest/versioning（`checkpoint_identity`）。単体テストは `tests/mada_nai/mada_nai_test.py`。設計は `doc/ai/MADA_NAI_V1.md`。
- 未実装のまま残した項目と理由:
  - World Model 本体（representation・dynamics・reward・policy/value・planning・confidence・Orchestrator）: #301 の実装着手仕様 v2 は #217 の共通基盤に依存し、未完了のため。
  - League 登録の実処理: 登録口は C++ の participant registry にあり、Python の範囲外のため。`league_entry` は登録用の記録だけを作る。
  - 研究枠 #221（MuZero 系の分離）・#226（想像ロールアウト）・#312（Gumbel 系）・#222（Sampled MuZero）: 研究枠のため本体は実装せず、本欄で理由を残す。
  - World Model 公式AI #331: #301 と役割の線引きが本文に無いため、本体は実装しない。
  - Standard の具体値、探索効率・ECE の区間数、model-error suite: 本文に値が無いため、#301 の仮の値のまま。
