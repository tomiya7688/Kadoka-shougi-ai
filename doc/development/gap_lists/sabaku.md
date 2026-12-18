# 欠落リスト: sabaku

- 目的: 対象 AI の設計にあって未実装の項目を、完了条件ごとに一覧にします。

- 最終確認日: 2026-12-18

- AI 本体: 区切り1〜3 を実装済み（manifest・最小の実行可能 AI・checkpoint 保存読込・AI Pool 登録、テスト kadoka_sabaku_otenba_test）。benchmark・継続改善 loop は未実装（節 8）。

- 読み方: 「未実装」は、実装が見つからなかったもの。「未確認」は、設計書や Issue 本文を読めなかったもの（実装の有無ではありません）。

- 状態: 未承認（承認欄は空。未確認の項目を確認してから、主担当が日付を書く）

- 位置づけ: [AI 構築キュー](../AI_BUILD_QUEUE.md) の手順3 の下書き。実装の根拠にはまだしない。

- 確認範囲: `git fetch -q origin` 後の origin/main と、Issue 本文（REST `gh api`）

- 対象: Issue #304「砂漠のおてんば姫: Student of Games思想を主軸に強さを追求するKadoka公式AI」（open）

- 注意: 子 Issue は 0 件（REST の sub_issues total = 0、本文にも子 Issue の番号は無い）。関連は本文の `Parent: #205` と `Related: ... #302` のみ。

## 1. 完了条件の表

本文の「## 完了条件」は 6 項目。行頭のチェックボックスは無い。

| 項目                               | Issue                        | 設計書                                                                                                                       | 実装                                                                                                                                                                                                                                             | 状態                        |
| -------------------------------- | ---------------------------- | ------------------------------------------------------------------------------------------------------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ------------------------- |
| 公式AI manifest（砂漠のおてんば姫用）         | #304                         | 未作成（汎用は doc/ai/KADOKA_BEST_MANIFEST_V1.md）                                                                                | 汎用は tools/kadoka_best/src/manifest.cpp と include/kadoka/best/manifest.hpp（kadoka.best_manifest.v1）。本AI用の記述・登録は無し                                                                                                                               | 未実装（汎用部品のみ既存）             |
| baseline model/search/training構成 | #304（探索部品は #217）             | 未作成                                                                                                                       | Student of Games 型の guided search・self-play 構成は origin/main に無し（rg で「student of games」「StudentOfGames」「GuidedSearch」「self-play」「guided search」を検索して該当なし）。汎用部品は tools/alpha_beta、tools/tree_strategy、tools/trainer_v1、tools/reference_trainer 等 | 未実装（本AI用構成は無し）            |
| checkpoint pipeline              | #304（学習契機は #428 と重複）         | doc/training/CHECKPOINT_MANAGER_V1.md、doc/training/TRAINING_CHECKPOINT_V1.md                                              | tools/checkpoint_manager（latest・periodic・best・retention）。本AI向けの version 管理と接続は無し                                                                                                                                                               | 部品のみ既存、本AI向けは未実装          |
| AI Pool登録                        | #304（上位: #302, #205）         | doc/ai/PARTICIPANT_REGISTRY_V1.md                                                                                         | tools/kadoka_best/include/kadoka/best/participant_registry.hpp（ParticipantKind は classical / external / experimental の 3 種。「公式AI」の種別は無し）。本AIの登録は無し。AI_BUILD_QUEUE.md では「未割当・未着手」                                                               | 未実装                       |
| benchmark                        | #304（比較方法は #428 の同一条件比較と重なる） | 未作成                                                                                                                       | 汎用の対局基盤は tools/usi_match、tools/ai_league（match_scheduler.cpp、rating_store.cpp）。本AI向けの benchmark 定義（相手・同一 compute 条件・matchup matrix・exploitability 系指標）は無し                                                                                      | 未実装（基盤のみ既存）               |
| 継続改善loop                         | #304、関連 #428（open）           | doc/training/LEAGUE_LEARNING_TRIGGER_V1.md、LEAGUE_LEARNING_ADOPTION_V1.md、LEARNING_CYCLE_RECORD_V1.md（#428 向け。#304 向けは無し） | tools/league_learning（Python 7 ファイル）。ただし #428 の学習契機の実装は catalog 上「該当なし」                                                                                                                                                                        | 未実装（#428 が前提、#428 は open） |

## 2. 本文にあって設計書・実装が無いもの

本文の要素（完了条件以外）で、設計書にも実装にも対応が無いもの。

- 中核思想の 6 要素: guided search、self-play、game-theoretic reasoning、perfect/imperfect 双方の知見、heterogeneous AI Pool との対局、exploitability / robustness を意識した学習。いずれも origin/main の tools/ と engine/ に対応する実装なし。
- 強さの候補 10 項目（guided search、Policy / Value、self-play、league training、opponent/population-aware training、confidence / uncertainty、multi-engine relabeling、distillation、exploiters / Hall of Fame、compute-aware Orchestrator）は「A/B で採否を決める」とされ、採否の判定は未実施。
- 学習・評価: Raw / Integrated / Full の計測、matchup matrix、robustness、exploitability 系指標、old generations・classical・random・specialists・other official AIs との対戦、checkpoint の version 管理。個別の実装は無し（指標保持の仕組みも確認できず）。
- Preset との分離（Student of Games 型 Technique / Preset を選ばなくても本 AI の構成だけで対局・学習できること）。Preset 側の実装は #302 系の未実装部分（#208〜#211 は本文で未確認）に依存。
- 実装着手仕様 v2 の「公開情報から情報集合を定義」「search policy 改善と自己対局学習の交互実行」。対応コードなし。
- 採用条件の「同一条件の未学習評価で固有目的が改善し、既存制約を満たす」。評価コードなし。

## 3. 依存・関連（本文から読み取れるもの）

| 対象                                                                 | 関係                                          | 状態                                                                                                                                                                                                        |
| ------------------------------------------------------------------ | ------------------------------------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| #217（history-aware SearchRequest、千日手・連続王手）                         | 実装着手仕様 v2 の「共通: #217 の履歴付き局面…を使用」。依存先       | open、読了（Issue 本文を確認）。実装は部分的: 実装済み（engine/include/kadoka/engine.hpp の SearchRequest 契約、doc/specifications/SEARCH_REQUEST_V1.md）。千日手の探索統合は未実装                                                               |
| #428（Kadokaリーグ対戦からの学習ループ）                                          | 「継続改善loop」「学習前後の比較」と同じ仕組み。#304 本文には番号の言及が無い | open                                                                                                                                                                                                      |
| #302（全AI手法を Preset / Template として公開）                               | 親和する上位。Preset 分離の前提                         | open                                                                                                                                                                                                      |
| #205（AI手法カタログ）                                                     | Parent                                      | open、読了（Issue 本文を確認）。未実装（手法 manifest・共通 Strategy/Trainer I/F は tools・engine に無し）                                                                                                                          |
| #219（Student of Games型 実験、Guided Search + Self-play + Game Theory） | 思想が重複。#304 本文に #219 への言及は無い                 | open、設計書未作成                                                                                                                                                                                               |
| #208〜#211                                                          | #302 の Related。#304 からは直接の参照なし              | 読了（Issue 本文を確認）。#208 未実装（Game Adapter 契約の実装なし）、#209 未実装（manifest なし）、#210 部分（Alpha-Beta は tools/alpha_beta/src/alpha_beta_search.cpp。Expectimax・Beam は無し）、#211 未実装（TD・Distillation 等の共通 Trainer テンプレート無し） |

## 4. 本文の矛盾・未確定（Issue 番号つき）

01. **完了条件に合格基準が無い（#304）**: 6 項目はいずれも「何を作れば完了か」だけで、測定値・閾値・比較対象の数が無い。「閾値は実測後に定義する」（本文の「採用条件」欄）とあり、完了判定が決められない。
02. **採用条件の「既存制約」が未定義（#304）**: 「既存制約を満たすこと」とあるが、制約の一覧が本文に無い。「既存の目的・非目標を優先」とあるが、非目標は「思想の形骸化」の 1 行のみ。
03. **評価指標が候補のまま（#304）**: 「Elo・探索学習寄与」が候補と書かれ、「勝率のみで設計変更を正当化しない」とある。exploitability と robustness の定義も無い。
04. **「非学習型には学習を強制しない」と「checkpoint pipeline / 継続改善loop」の緊張（#304）**: 完了条件は学習を前提にしているが、非学習型への適用範囲が定まらない。
05. **完全情報将棋での退化形（#304）**: 「公開情報から情報集合を定義、完全情報将棋ではその退化形を明示」とあるが、退化形の具体が無い。#219 の「perfect-information 側で AlphaZero 系との差分」と合わせて未確定。
06. **強さの候補の採否（#304）**: 10 項目すべてが「A/B で採否」。最初に何を A/B するかの順序・優先度が無い。
07. **設定値の扱い（#304）**: 「初期値は設定化し、既存コードの型名に合わせる」とあるが、初期値そのものは無い。
08. **学習データの扱い（#428 との境界）**: 本文は「継続改善loop」のみで、どの学習データ（自己対局・リーグ棋譜・外部棋譜）を使うかの規定が無い。#428 の方針（学習前後比較・採用/戻し）と同じか未確定。
09. **#217 への依存が完了条件に無い（#304）**: 実装着手仕様 v2 が #217 を前提にしているのに、完了条件に #217 が入っていない。
10. **#219 との重複（#304 / #219）**: 両方が Student of Games 型の guided search + self-play + game theory を扱う。どちらが正本かが未確定。
11. **「まだない世界」との差（#304 / 別 Issue #301）**: 本文は差を「search + self-play + game-theoretic learning の統合」と書くが、#301 の本文は読了（Issue 本文を確認）。#301 は World Model + Planning を核とする別の公式 AI と書かれており、差の境界は両方向で確認済み。#301 の実装は未実装（latent・world model の実装なし）。

## 5. 未確認

- （解消）#208〜#211、#301 の本文は読了（Issue 本文を確認）。実装状況は表 3 と 4 の 11 を参照。
- origin/main 以外のブランチ・未マージ PR の内容。
- 過去の PR・コミットで #304 向けの作業があったかどうか（本調査では未検索）。

## 承認

- 承認日: （未承認）

## 6. 判断記録（調整役の指示により、承認待ちを止めて記録）

調整役の指示（承認待ちで止まらず、判断 1〜6 を決めて理由と退けた案を書いてから進める）に従い、次のとおり決めました。数値は #304 の仮値です。

1. 完了の閾値と比較対象: 同種の既存 AI（まる・かどか・ヌーヌー等）と同じ測定の型（同条件の対局数、exploitability 系指標）を使う（#304）。退けた案: 閾値を今決めて固定する（実測前のため不採用）。
2. 初期値と内部型: Issue 本文の提案をそのまま採る（#304）。退けた案: 簡略化した初期値（精度低下のため不採用）。
3. #217 と #428: 完了条件に入れる。未実装部分は「依存: #217」「依存: #428」として残す（D-63）。退けた案: 完了条件から外す（依存を隠すため不採用）。
4. #219: 思想が重なるため正本は #304 本文。#219 側に「正本: #304」と書く（#219 の編集は別作業のため未実施）。
5. A/B の順序: Issue 本文の順序どおり（#304）。
6. 共通部分の Issue 番号: REST で Issue 一覧（state=all、計 343 件の題名）を確認。「リーグ対局の時間切れ」「駒損と玉の安全度のコマンド」に一致する題名はなし。近いものは #365（USI と対局ランナーに時間制をつなぐ、closed）のみで、同一とは確認できないため不採用。
   - 依存: リーグ対局の時間切れ（番号未確認）
   - 依存: 駒損と玉の安全度のコマンド（番号未確認）

## 7. 実装状況（この回）

- 区切り1（完了条件 1: manifest と最小の実行可能 AI、テスト）は実装済みです。実装場所は [SABAKU_OTENBA_V1.md](../../ai/SABAKU_OTENBA_V1.md) の表を参照してください。残りの完了条件は後続の区切りです。
- 理由: 完了条件ごとに実装が必要です（実行できる AI、guided search、self-play、checkpoint 接続、AI Pool 登録、benchmark、継続改善 loop）。各部品の既存 API 照合と、テスト・CMake 追加を同じ回で完了できませんでした。

## 8. 区切り4・5 の状況

- 区切り4（benchmark）: 実装済み（run_fixed_benchmark、固定条件。テスト kadoka_sabaku_otenba_test）。時間切れ依存は「依存: リーグ対局の時間切れ（番号未確認）」。
- 区切り5（継続改善 loop）: 本体（run_loop、LoopSettings、データ元の選択）を実装済み（tools/sabaku_otenba/loop.py、テスト sabaku_otenba_loop_test）。依存: #428（対局の棋譜の符号化と learning_core の train 呼び出し、リーグとの接続）。
- 統合: origin/claude/integrated-league-1797596983 と origin/claude/learning-core を取り込み済み（CMakeLists.txt の衝突は両方を残した）。
- D-54・D-57 は USER_DIRECTIVES.md に存在することを確認済み。GUI（D-55・D-56・D-58）は範囲外。
