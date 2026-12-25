# 図書委員のリンネ Library v0

- 目的: Issue #406 の図書委員のリンネ（探索知識を生成・収蔵・再利用する公式AI）のうち、永続 Library の最小部品と、完了条件ごとの達成状況を定めます。
- 状態: v0 部品実装（一部のみ。探索連携・学習・GUI は未実装）
- 最終確認日: 2026-12-25

## 要約

リンネの Library は、局面キーごとに版付きの資料（LibraryEntry）を持つ蔵書です。資料には top-K の候補手（評価値・深さ・PV・信頼度・上下限）を入れ、品質審査（QualityJudge）で収蔵の可否と棚（Verified・Strong・Working Notes）を決めます。同じ局面の矛盾する資料は、深い新資料だけが旧資料を置き換え、旧資料は revision 履歴に残します。蔵書は一行ずつの形式で保存と読込ができ、内容から snapshot identity を求めます。

現時点で実装したのは、蔵書の部品と、その上に載る純粋な判定・式です。探索を実際に回して資料を作る処理、対局による効果測定、評価器の再学習、GUI は未実装です。

## 目的と非目標

- 目的: 探索結果を版付きで保存し、局面キーで正確に再利用し、矛盾を消さずに記録すること。
- 非目標: 記憶を捨てた通常探索（#406 の AIの存在目的・改善判定）。LibraryGain の測定は #406 の対局条件が決まってから行います。
- 別の参照AIとの違い: リーグの棋譜統計（#345・#346・#351）は読むだけですが、リンネは自身の探索で資料を作ります。

## 構成

| 部品 | 場所 | 内容 |
| --- | --- | --- |
| LibraryEntry・CandidateEvidence | `tools/rinne_library/include/kadoka/rinne_library/rinne_library.hpp` | 版付きの資料と候補手の型、検査（validate_entry）、保存形式（serialize_entry・parse_entry） |
| QualityJudge・LibraryStore | 同上・`tools/rinne_library/src/rinne_library.cpp` | 品質スコア、棚、put・find_exact・revision 履歴、dashboard、snapshot_id、save・load |
| unexplored_moves | 同上 | 既知資料の候補に無い合法手（Library frontier）の抽出 |
| Active Research Scheduler・Raw/Library/Full | `tools/rinne_library/include/kadoka/rinne_library/research_scheduler.hpp` | ResearchPriority、調査順位、LibraryGain と SearchGain の差 |
| 自己確認防止 | `tools/rinne_library/include/kadoka/rinne_library/self_confirmation.hpp` | 由来の区分、学習候補の採用・除外、held-out 分割 |

試験は `tests/rinne_library_test.cpp`（CMake の `kadoka_rinne_library_test`）にあります。

## 品質審査と暫定値

QualityScore は正の要素の重み付き和から罰則を引いたものです。次の値はすべて #406 の暫定値で、実測後に見直します。

| 項目 | 暫定値 | 根拠の Issue |
| --- | --- | --- |
| top-K（候補手の上限） | 5 | #406 |
| 収蔵の下限（accept_threshold） | 0.5 | #406 |
| Strong の下限（strong_threshold） | 0.8 | #406 |
| 重み（信頼度 0.30・探索の強さ 0.20・新しさ 0.15・重要度 0.15・再利用 0.20、矛盾 0.20・費用 0.10 の罰則） | 上記の通り | #406 |
| 探索の強さが1になる深さ | 20 | #406 |
| 評価値の許容差（同じ手の重複判定） | 0.05 | #406 |
| 矛盾時の ContradictionRisk・Novelty | 0.5・0.5 | #406 |
| held-out の割合 | 10% | #406 |

## 完了条件の達成状況（#406）

| 完了条件 | 状態 | 内容と未達の理由 |
| --- | --- | --- |
| versioned LibraryEntry | 済 | schema 版 1。版が違う資料は収蔵も読込も拒否します。 |
| persistent store | 済 | 一時ファイルへ書いてから名前を変えて保存します。読込時に資料を検査し直します。 |
| exact retrieval | 済 | 局面キー・特徴量版・ルール版の三つ組が完全に一致する資料だけを返します。 |
| top-K search evidence | 済 | 候補は評価値の降順で top-K に絞り、順位を振り直します。2位以下の候補も保存するため、後から「なぜ2位を捨てたか」を調べられます。 |
| quality threshold | 済 | QualityScore が accept_threshold 未満の資料は収蔵しません。 |
| library snapshot identity | 済 | 蔵書の保存文字列から FNV-1a 64bit で求めます。同じ内容なら同じ値です。 |
| post-game research | 未着手 | 対局後の深い再解析。探索 Core の履歴と取り込み方法が #406 で未定義です（仕様不足 #406）。 |
| LibraryGain benchmark | 部分 | `compute_mode_gains` で差の式だけを実装しました。同一条件の対局測定は未実装です（対局条件の定義が #406 で未定義）。 |
| evaluator retraining | 部分 | `plan_training_samples` で学習と held-out の分割だけを実装しました。学習の実行と Dataset Registry への接続は未実装です（#406 依存先未達）。 |
| self-confirmation safeguards | 部分 | 判定の純粋関数を実装しました（終局の証明を優先、自己探索資料と外部資料を分離、同じ評価器の未証明資料を除外）。学習への接続は未実装です。 |
| revision history | 済 | 矛盾した資料は削除せず KnowledgeRevision に残します。置換は深い新資料だけです。 |
| active research scheduler | 部分 | 優先度の式と順位付けを実装しました。uncertainty・importance などの求め方は #406 で未定義です（仕様不足 #406）。 |
| Raw/Library/Full ratings | 部分 | ModeRatings と差の計算だけを実装しました。Rating の測定は未実装です。 |
| Pure/Reference | 未着手 | `pure_*` の登録先（Participant Registry）と Engine 接続が未実装です（#317 依存）。 |
| Rinne Library Dashboard | 部分 | `LibraryStore::dashboard` が総件数・棚別件数・revision の内訳・保存サイズ・snapshot id を返します。GUI（#323）は未実装です。ヒット率・LibraryGain・知識の年齢分布・日別増加は、利用履歴と集計の時間窓が #406 で未定義です（仕様不足 #406）。 |

## 検証

- 試験: `tests/rinne_library_test.cpp` が、品質審査、top-K、exact retrieval、矛盾と revision、snapshot と保存読込、資料の文字列形式、調査順位、LibraryGain、自己確認防止、held-out 分割、Dashboard の集計を確かめます。
- 実行: `kadoka_rinne_library_test` が終了コード 0 で終わることを完了条件とします。

## 未解決の論点（#406）

- 探索 Core からの資料の作り方（入力は局面・予算・seed・版、出力は着手・停止理由・trace）が未定義です。
- 対局条件（Raw・Library・Full の固定条件、対局数）が未定義です。
- 近似局面（near retrieval）と百万件規模の扱いは v0 の範囲外です。
