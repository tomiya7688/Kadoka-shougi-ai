# 全公式AIの接続・登録計画（AI別）

- 目的: 公式AI（名前付き103体、名前なし手法単体59体）ごとに、設計の照合結果、Engine 接続、ParticipantRegistry 登録、固有 fixture、学習プロファイルを定めます。
- 状態: 草案（全体未承認）
- 最終確認日: 2026-12-28
- 関連: [実装接続仕様と設計欠落レビュー](AI_IMPLEMENTATION_CONNECTION_REVIEW.md)、[欠落リストの一覧（先頭10体）](GAP_LISTS.md)、[AI構築キュー](AI_BUILD_QUEUE.md)、[競技個体Registry v1](../ai/PARTICIPANT_REGISTRY_V1.md)

> **本ページは日本語正本（canonical document）です。** 内容の正は本ページとします。承認は主担当が行います。

## 要約

[#498](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/498) の完了条件に対し、AI ごとの計画を162行で示します。共通部分は第2章と第3章の規則にまとめ、表には AI ごとに違う値だけを書きます。

名前付きAIの行は、[第1次リーグの名簿](FIRST_LEAGUE_ROSTER.md) の Issue 本文にある「#498 実装接続」「#428 目的」の節を基にした要約です。節が無い Issue（#57・#203・#216・#362）は、本文から要約しました。学習区分、履歴の要否、fixture の一部は本ページの提案です。実装、テスト、承認は済んでいません。先頭10体の詳しい項目は、欠落リストが正本です。

## 1. 照合の結果

| 対象   | 件数       | 結果                                                                                                                     |
| ---- | -------- | ---------------------------------------------------------------------------------------------------------------------- |
| 名前付き | 103      | 全件が Issue 本文に固有の設計を持ちます。参加個体の重複はありません。部品や共通設計を共有する行は、照合の列に書きます。                                                        |
| 名前なし | 59       | 43件は [43候補の着手仕様](PURE_43_CANDIDATE_SPEC.md)、16件は [Reference AIの個別設計](PURE_REFERENCE_AI_DESIGN.md) にあります。設計の無い候補はありません。 |
| 対象外  | 第2回リーグ候補 | #550〜#559 は第1次リーグの名簿にありません。                                                                                            |

[接続レビュー](AI_IMPLEMENTATION_CONNECTION_REVIEW.md) の欠落のうち、次の5件は本ページで解消します。

- K-07（family の対応表）: 第3章の規則と第5章・第6章の family 列です。
- K-08（件数の不一致）: 手法単体は、台帳の59件が正です。
- K-09（台帳に無い18識別子）: テスト名、対局ツール名、内部モジュール名です。参加個体ではないため対象外です。
- K-10（個別設計が無い42件）: [#493](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/493) の43候補の仕様で解消しています。
- K-12（#493・#428 の未確認）: 両方の内容を、本ページの接続と指標に反映しました。

学習区分の内訳は次のとおりです。名前付きは 学習型 56、非学習 12、未確定 35 です。名前なしは 学習型 37、非学習 21、未確定 1 です。

## 2. 全AI共通の欠落項目

欠落リストに必要な項目のうち、全 AI で同じ値になるものは次のとおりです。

| 項目         | 内容                                                                                                                                                            |
| ---------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| 既存のファイルと型  | `engine/include/kadoka/engine.hpp` の `Engine`・`SearchRequest`・`SearchResult`、`tools/kadoka_best/include/kadoka/best/participant_registry.hpp` の `Participant` |
| 追加予定のモジュール | `tools/<family>/`（名前なしの既存モジュールは、その場所を使います）                                                                                                                    |
| データ形式      | 学習型は `runtime/include/kadoka/runtime/training_record.hpp` の TrainingRecord v1 に、固有の項目を別ファイルで足します。非学習は学習データを持ちません。                                             |
| 予算停止       | 予算の開始前に合法手を1つ確保します。`SearchLimits` を超えず、最後に完了した結果を返します。違法手を提案する AI は、候補の拒否の契約と有限回の試行で停止します。                                                                    |
| リーグ登録      | 第3章の規則で `ParticipantRegistry` に登録します。固有 fixture の合格前は登録しません。                                                                                                  |

## 3. 接続と登録の規則

採用した案と、退けた案を示します。どれも承認前の提案です。

| 項目                         | 規則                                                                                                                            | 退けた案と理由                                             |
| -------------------------- | ----------------------------------------------------------------------------------------------------------------------------- | --------------------------------------------------- |
| 接続                         | 原則は `Engine` 派生です。表に別の接続があるAIだけ違います。                                                                                          | 全AIを外部 adapter にする案。プロセスの通信が増え、履歴を渡す経路を別に作る必要があります。 |
| 履歴                         | 「必須」は `search(const SearchRequest&)` を override し、`history_aware()` を true にします。「記述なし」は false で始め、探索で履歴を使う実装にする時に true へ変えます。 | 全AIを必須にする案。使わない履歴を理由に、対応可否を誤って示します。                 |
| family                     | 名前付きは `tomiya_named_<Issue番号>`（#361 は `_lv1`〜`_lv4` を付けます）。名前なしは台帳の識別子です。                                                     | 名前のローマ字表記。表記が割れ、改名で個体の系統が変わります。                     |
| kind                       | 外部 adapter は `external`、学習型は `experimental`、非学習と未確定は `classical` です。未確定が学習型に決まった時は、登録の前に変えます。                                 | 全件を `experimental` にする案。古典手法と区別できません。               |
| layer                      | 名前付きは `full`、名前なしは `raw` です。同じAIの別の層を測る時は、別の個体にします。                                                                           | 全件を `full` にする案。単独の手法と独自構成の比較ができません。                |
| model_id・model_version     | 学習型は Model Registry の checkpoint の ID と version です。非学習は `builtin-<family>` と `1` です。                                          | 空のままにする案。`validate_participant` が拒否します。             |
| search・time_control の hash | 正規化した preset と時間制御の設定の SHA-256 です。                                                                                            | なし                                                  |
| orchestrator の hash        | 単独のAIは `{"orchestrator":"none"}` の SHA-256 です。複数の部品を統合するAIは、その設定の SHA-256 です。                                                 | 任意の固定文字列。設定の hash の形式に合いません。                        |

## 4. 学習プロファイルの定義

`tools/league_learning/learning_profile.py` の項目に合わせます。

| 項目                                      | 学習型の値                                                                      |
| --------------------------------------- | -------------------------------------------------------------------------- |
| `ai_id`                                 | 表の family                                                                  |
| `purpose`・固有指標                          | 表の固有指標の列です。勝率だけで置き換えません。                                                   |
| `target_metric`・`comparison`・`adoption` | `adoption_gate.METRICS` に固有指標がある場合だけ、実測の後に埋めます。無い指標の追加は第7章の下書きに分けます。       |
| `data`                                  | 自己対局、生成リーグ、外部棋譜の由来を分けます。Shougi man（#361）は、人間同士の棋譜だけです。まる（#203）は、継続学習をしません。 |
| `learner.kind`                          | `undecided` です（#498）。検査は不合格になるため、学習器を決めるまで学習を実行できません。                      |

非学習のAIには、学習プロファイルを作りません。「未確定」は、担当が欠落リストで学習の有無を決めるまで、学習を実行しません。

## 5. 名前付きAI（103体）

| 順   | AI                  | Issue   | family                 | 照合                                  | 接続                        | kind         | 履歴   | 学習  | 依存(Issue本文)              | 固有fixture                                       | 固有指標                    |
| --- | ------------------- | ------- | ---------------------- | ----------------------------------- | ------------------------- | ------------ | ---- | --- | ------------------------ | ----------------------------------------------- | ----------------------- |
| 1   | かたいやつ               | #200    | `tomiya_named_200`     | 個別(#15・#52〜54・#70〜72は構成部品)          | Engine派生                  | classical    | 記述なし | 未確定 | #15                      | 強制勝ち・唯一応手・全危険時のleast-bad・異常・中断                  | 敗率・安全勝ち切り率              |
| 2   | 湯のみコウモリ             | #57・#58 | `tomiya_named_57`      | 個別。#58(経路付きSample/exporter)は同じAIの構成 | Engine派生                  | experimental | 必須   | 学習型 | #17                      | empty-model fallback、経路有無の順位比較、同局面異履歴           | 経路寄与・棋力                 |
| 3   | つめるやつ               | #190    | `tomiya_named_190`     | 個別(#191〜196は構成部品)                   | Engine派生                  | classical    | 必須   | 未確定 | 記載なし                     | 合駒・逆王手・打歩詰・偽必至、未展開はunknown                      | 詰み証明精度・寄せ成功率            |
| 4   | 願いの大樹               | #197    | `tomiya_named_197`     | 個別                                  | Engine派生                  | experimental | 記述なし | 学習型 | 記載なし                     | 空木・二重加算(game_id+dataset_id)・破損保存                | 同予算Elo・木再利用・調整効果        |
| 5   | 番犬ヌーヌー              | #202    | `tomiya_named_202`     | 個別                                  | Engine派生                  | experimental | 必須   | 学習型 | #74、#16、#34、#37、#98      | 手順前後・再合流・未知anchor                               | 対象領域勝率                  |
| 6   | おばけ まる              | #203    | `tomiya_named_203`     | 個別                                  | Player境界adapter(違法手提案を許す) | classical    | 記述なし | 非学習 | #84、#85、#87、#22、#6       | 違法手の拒否後の再試行が有限停止、対局ごとの状態reset                   | キャラ整合・対局完遂・意図的弱さ        |
| 7   | おばけ かどか             | #216    | `tomiya_named_216`     | 個別                                  | Player境界adapter(違法手提案を許す) | classical    | 記述なし | 非学習 | #84、#87、#203、#6、#8       | 違法手拒否でcanonical state不変、一局内記憶の対局開始reset         | まる・完全ランダムへの勝ち越し目標とキャラ整合 |
| 8   | まだない世界              | #301    | `tomiya_named_301`     | 個別                                  | Engine派生                  | experimental | 記述なし | 学習型 | #205                     | latent drift・終局・根手mask・モデル切替                    | Elo・予測精度・計画寄与           |
| 9   | 砂漠のおてんば姫            | #304    | `tomiya_named_304`     | 個別                                  | Engine派生                  | experimental | 記述なし | 学習型 | #205、#302                | 相手population別の成績、最悪相手層の退行検出                     | Elo・探索学習寄与              |
| 10  | 雪の村の死神ユキムラ          | #305    | `tomiya_named_305`     | 個別                                  | Engine派生                  | experimental | 記述なし | 学習型 | #205、#16、#302            | 差分accumulatorと全再計算の一致(持駒・成り・捕獲・玉移動)             | 同時間Elo・探索速度             |
| 11  | トラップネズミ             | #307    | `tomiya_named_307`     | 個別                                  | Engine派生                  | experimental | 記述なし | 学習型 | #205、#16、#302            | 未知相手・相手方策変更・罠失敗、標本不足時のprior復帰                   | 対相手勝率・未知相手成績            |
| 12  | 真昼のほうき星             | #308    | `tomiya_named_308`     | 個別                                  | Engine派生                  | experimental | 記述なし | 学習型 | #205、#16、#302            | 同平均で分布が異なる小例、証明終局の優先                            | Elo・分布校正・下振れ            |
| 13  | 涙のハートゴーレム           | #309    | `tomiya_named_309`     | 個別                                  | Engine派生                  | experimental | 記述なし | 学習型 | #205、#16、#302            | 小規模完全木のreach重み、未探索代替は欠損                         | Elo・後悔指標                |
| 14  | トレーニングセンターのライムちゃん   | #310    | `tomiya_named_310`     | 個別                                  | Engine派生                  | experimental | 必須   | 学習型 | #205、#16、#302            | 失敗局面の履歴付き変種、親単位のsplit                           | 弱点改善・全体Elo              |
| 15  | エゴギターマシーン           | #312    | `tomiya_named_312`     | 個別                                  | Engine派生                  | experimental | 記述なし | 学習型 | #205、#16、#302            | 予算が候補数未満の時の候補縮小、未評価手を劣位確定しない                    | 少simulation時Elo・改善量     |
| 16  | だから僕は将棋をやめた         | #313    | `tomiya_named_313`     | 個別                                  | Engine派生                  | experimental | 記述なし | 学習型 | #205、#16、#302            | IterationManifestの再現、固定教師蒸留との対照                 | 反復ごとのElo                |
| 17  | ピピ、ガガガ...ポカン        | #314    | `tomiya_named_314`     | 個別                                  | Engine派生                  | experimental | 必須   | 学習型 | #205、#16、#302            | 空index fallback、近傍手の合法再確認、親棋譜split              | 検索寄与・Elo                |
| 18  | ヒトモドキ               | #315    | `tomiya_named_315`     | 個別                                  | Engine派生                  | experimental | 必須   | 学習型 | #205、#16、#302            | causal mask・KV cache reset・同局面異履歴               | Elo・履歴寄与                |
| 19  | 神意ゼミの劣等生 ユナ         | #316    | `tomiya_named_316`     | 個別                                  | Engine派生                  | experimental | 記述なし | 学習型 | #205、#16、#302            | 教師なしで推論可能、特権列の漏洩検査                              | 生徒Elo・蒸留効果・リーク検査        |
| 20  | タダシサノウタ             | #318    | `tomiya_named_318`     | 個別                                  | Player境界adapter(違法手提案を許す) | experimental | 記述なし | 学習型 | #205、#302、#317           | 未見駒配置の合法提案率、合法一覧を入力しない、拒否の有限停止                  | 合法率・未知局面一般化             |
| 21  | 不気味な種               | #319    | `tomiya_named_319`     | 個別                                  | Engine派生                  | experimental | 記述なし | 学習型 | #205、#302、#317           | 保護演算・非有限値・canonical hash重複排除                    | 世代別棋力・評価品質              |
| 22  | Doorsへようこそ          | #320    | `tomiya_named_320`     | 個別                                  | Engine派生                  | experimental | 記述なし | 学習型 | #205、#302、#317、#319      | 手作り特徴の不使用、合法mask                                | Elo・同予算比較               |
| 23  | あなたはhejkrfikfですか？   | #322    | `tomiya_named_322`     | 個別                                  | Engine派生                  | experimental | 記述なし | 学習型 | #205、#302、#317           | 全NO後の閾値緩和、期限fallbackと通常YESの区別                   | 受理精度・評価回数・棋力            |
| 24  | アリの巣                | #324    | `tomiya_named_324`     | 個別                                  | Engine派生                  | experimental | 記述なし | 学習型 | #205、#302、#317、#323      | 合法手と餌IDの全単射、餌配置反転                               | 集団適応・棋力                 |
| 25  | 酒酔いアメーバ             | #325    | `tomiya_named_325`     | 個別                                  | Engine派生                  | classical    | 記述なし | 未確定 | #205、#302、#317、#323      | 打ち・成りで駒数が増えない、捕獲と再捕獲                            | 駒数・増殖率                  |
| 26  | 迷宮の入口               | #326    | `tomiya_named_326`     | 個別                                  | Engine派生                  | classical    | 記述なし | 未確定 | #205、#16、#302、#317、#323  | 分岐数指標の再現、棋力許容帯外の手を選ばない                          | 相手探索負荷・敗率               |
| 27  | 新幹線トビウオ             | #327    | `tomiya_named_327`     | 個別                                  | Engine派生                  | experimental | 記述なし | 学習型 | #205、#16、#302、#317、#323  | 勝率許容帯の維持、費用予測の校正                                | 探索負荷・時間・棋力              |
| 28  | 愉快なヒーロー             | #330    | `tomiya_named_330`     | 個別                                  | Engine派生                  | experimental | 必須   | 学習型 | #328、#205、#302、#317、#318 | 合法一覧を隠した仮説検証、競合仮説の区別                            | ルール発見精度・適応速度・勝率         |
| 29  | 危ない筋肉               | #331    | `tomiya_named_331`     | 個別                                  | Engine派生                  | experimental | 必須   | 学習型 | #328、#205、#302、#317、#323 | 拒否の記録、未知領域の短rollout                             | 合法率・適応速度・勝率             |
| 30  | 司法裁判所               | #333    | `tomiya_named_333`     | 個別                                  | Engine派生                  | classical    | 記述なし | 未確定 | #332、#205、#302、#317、#323 | 反例PVのCore再生、審理回数上限と期限fallback                   | 誤判断訂正率・勝率               |
| 31  | 探索者                 | #335    | `tomiya_named_335`     | 個別                                  | Engine派生                  | classical    | 記述なし | 未確定 | #205、#302、#317、#323、#16  | 技能判定seedの再現、失敗時も違法手を確定しない                       | 技能判定遵守・行動多様性            |
| 32  | たつまき                | #337    | `tomiya_named_337`     | 個別                                  | Engine派生                  | experimental | 必須   | 学習型 | #205、#202、#302、#317、#323 | 到達履歴・相手逸脱・再合流                                   | 対象領域勝率                  |
| 33  | 地下鉄言霊線              | #338    | `tomiya_named_338`     | 個別                                  | Engine派生                  | classical    | 記述なし | 未確定 | #205、#202、#302、#317、#323 | 路線遮蔽・出口の合法遷移検証                                  | 転線・攻撃成功率                |
| 34  | 炭素呼吸                | #339    | `tomiya_named_339`     | 個別                                  | Engine派生                  | classical    | 記述なし | 未確定 | #205、#202、#297、#298、#299 | 完成前の急襲・結合崩壊・守備駒放出                               | 囲い維持・防御成功               |
| 35  | 隣の席の秋沢愛菜            | #340    | `tomiya_named_340`     | 個別                                  | Engine派生                  | classical    | 記述なし | 未確定 | #205、#202、#302、#317、#323 | 相手応手後の逃走路閉塞                                     | 安全圏維持・生存率               |
| 36  | 夕焼けガニ               | #341    | `tomiya_named_341`     | 個別                                  | Engine派生                  | classical    | 記述なし | 未確定 | #205、#202、#302、#317、#323 | 中央封鎖時の側面転換・居玉反撃                                 | 対象領域勝率                  |
| 37  | フンコロガシ              | #342    | `tomiya_named_342`     | 個別                                  | Engine派生                  | experimental | 記述なし | 学習型 | #205、#202、#302、#317、#323 | 入玉達成と勝利の分離、宣言はCore ruleset                      | 入玉成功率・戦法内勝率             |
| 38  | 特急レモン号              | #343    | `tomiya_named_343`     | 個別                                  | Engine派生                  | experimental | 記述なし | 学習型 | #205、#302、#317、#323、#16  | 打切りは欠損、敗北短縮を報酬にしない                              | 勝利までの時間・勝率              |
| 39  | ゆっくりこっくりカタツムリ       | #344    | `tomiya_named_344`     | 個別                                  | Engine派生                  | classical    | 必須   | 未確定 | #205、#302、#317、#323、#343 | 反復・時計・引分リスクの制約                                  | 対局長・勝率                  |
| 40  | リーグデータベースゴー         | #345    | `tomiya_named_345`     | 個別(#346・#351と同じsnapshotを使うが選択規則が別)  | Engine派生                  | classical    | 必須   | 非学習 | #205、#36、#302、#317、#323  | 時点固定snapshot、exact keyと履歴の照合、未来棋譜除外             | 記憶命中率・棋力・リーク検査          |
| 41  | リーグデータベースインデックス     | #346    | `tomiya_named_346`     | 個別(#345との差は未知局面の扱い)                 | Engine派生                  | classical    | 記述なし | 非学習 | #205、#36、#302、#317、#323  | 未知局面fallback、合法mask後の再正規化                       | 集合分布との距離                |
| 42  | 今年は不作だなあ            | #347    | `tomiya_named_347`     | 個別                                  | Engine派生                  | classical    | 必須   | 未確定 | #205、#202、#302、#317、#323 | 千日手・連続王手の裁定はCoreに委譲                             | 対象戦法での成績                |
| 43  | ハイパーアルコール           | #348    | `tomiya_named_348`     | 個別                                  | Engine派生                  | experimental | 記述なし | 学習型 | #205、#202、#302、#317、#323 | branch ID別の反例、急襲不成立時の変形                         | 対策相手への勝率                |
| 44  | 空中庭園ロールランド          | #349    | `tomiya_named_349`     | 個別                                  | Engine派生                  | experimental | 必須   | 学習型 | #205、#202、#302、#317、#323 | 手順転置anchor、未見対策                                 | 対象領域勝率                  |
| 45  | 最後の生娘               | #350    | `tomiya_named_350`     | 個別                                  | Engine派生                  | experimental | 記述なし | 学習型 | #205、#36、#207、#302、#317  | 標本不足と未観測の区別、強手許容帯                               | 希少手率・新規経路               |
| 46  | リーグデータベースマイナー       | #351    | `tomiya_named_351`     | 個別(#345との差は最小頻度の選択)                 | Engine派生                  | classical    | 記述なし | 非学習 | #205、#36、#207、#302、#317  | 未観測手は0件、同点規則の固定                                 | 新規局面・手のcoverage         |
| 47  | 猫の手                 | #353    | `tomiya_named_353`     | 個別                                  | Engine派生                  | classical    | 記述なし | 非学習 | #352、#207、#317、#323、#350 | 重複なしK抽出、K=0は設定エラー、seed再現                        | 候補内最適率・多様性              |
| 48  | 一揆千日                | #356    | `tomiya_named_356`     | 個別                                  | Engine派生                  | classical    | 必須   | 未確定 | #205、#16、#202、#305、#317  | 先後別の目的切替、千日手と連続王手負けの区別                          | 先手勝率・後手千日手率             |
| 49  | 鳴                   | #357    | `tomiya_named_357`     | 個別                                  | Engine派生                  | classical    | 記述なし | 未確定 | #205、#206、#204、#302、#317 | 不成有利局面・成駒即捕獲・強制成り                               | 成り率・侵入率・連鎖              |
| 50  | ノットマイナス             | #358    | `tomiya_named_358`     | 個別                                  | Engine派生                  | classical    | 記述なし | 非学習 | #352、#206、#204、#305、#317 | 全負・予算切れ・同点0のfallback、未完了boundを確定値にしない           | 採用までの評価回数・条件遵守          |
| 51  | ダイナミックマシン           | #359    | `tomiya_named_359`     | 個別。#360と差分抽出を共有し選択方向が逆              | Engine派生                  | classical    | 記述なし | 非学習 | #205、#206、#302、#317、#323 | 手番反転だけで変化量が増えない                                 | 変化量                     |
| 52  | スタティックマシン           | #360    | `tomiya_named_360`     | 個別。#359と差分抽出を共有し選択方向が逆              | Engine派生                  | classical    | 記述なし | 非学習 | #205、#206、#302、#317、#323 | 全候補同値・捕獲・成り・打ち・反復局面の鏡像性(#359と対)                 | 変化量                     |
| 53  | Shougi man Lv1      | #361    | `tomiya_named_361_lv1` | 個別(Lv1〜Lv4は#361の共通設計、checkpointは別)  | Engine派生                  | experimental | 記述なし | 学習型 | 記載なし                     | 帯別棋譜の由来検査、合法mask、人間分布との比較(Lv1)                  | 帯別一致率・分布距離              |
| 54  | Shougi man Lv2      | #361    | `tomiya_named_361_lv2` | 個別(同上)                              | Engine派生                  | experimental | 記述なし | 学習型 | 記載なし                     | 帯別棋譜の由来検査、合法mask、人間分布との比較(Lv2)                  | 帯別一致率・分布距離              |
| 55  | Shougi man Lv3      | #361    | `tomiya_named_361_lv3` | 個別(同上)                              | Engine派生                  | experimental | 記述なし | 学習型 | 記載なし                     | 帯別棋譜の由来検査、合法mask、人間分布との比較(Lv3)                  | 帯別一致率・分布距離              |
| 56  | Shougi man Lv4      | #361    | `tomiya_named_361_lv4` | 個別(同上)                              | Engine派生                  | experimental | 記述なし | 学習型 | 記載なし                     | 帯別棋譜の由来検査、合法mask、人間分布との比較(Lv4)                  | 帯別一致率・分布距離              |
| 57  | 音楽AI                | #362    | `tomiya_named_362`     | 個別                                  | Engine派生                  | experimental | 必須   | 学習型 | #205、#302、#317、#323、#16  | 同一棋譜で同一MusicScore、勝敗ラベル不要                       | 音楽評価・曲の完成度              |
| 58  | シーソー                | #369    | `tomiya_named_369`     | 個別                                  | Engine派生                  | classical    | 記述なし | 非学習 | #205、#302、#317、#323、#16  | 左右鏡映二回の一致、反転局面のscore一致                          | 対称性・修復率                 |
| 59  | Gaka                | #370    | `tomiya_named_370`     | 個別                                  | Engine派生                  | classical    | 記述なし | 未確定 | #205、#302、#317、#323、#16  | 固定rendererの再現、画像評価の同点規則                         | 美的評価・構図達成               |
| 60  | 未来人                 | #371    | `tomiya_named_371`     | 個別                                  | Engine派生                  | classical    | 必須   | 未確定 | #205、#302、#317、#323、#16  | 反実仮想を同一相手方策・複数seedで比較                           | 長期寄与・伏線回収率              |
| 61  | 流砂の番人               | #372    | `tomiya_named_372`     | 個別                                  | Engine派生                  | classical    | 必須   | 未確定 | #205、#302、#317、#323、#16  | 対局開始時のFlowState reset、同局面異履歴                    | 履歴依存性・棋力の観測             |
| 62  | 若者よ、前だけ向いて歩け        | #374    | `tomiya_named_374`     | 個別                                  | Engine派生                  | classical    | 記述なし | 未確定 | #205、#302、#317、#323、#16  | 最大後悔と最悪値が異なる小行列、欠損をゼロ補完しない                      | 最大後悔・勝率                 |
| 63  | 諸葛亮二世               | #375    | `tomiya_named_375`     | 個別                                  | Engine派生                  | classical    | 必須   | 未確定 | #205、#302、#317、#323、#16  | PlanStateは実着手のみcommit、探索枝は隔離                    | 計画達成率・変更頻度              |
| 64  | 逃げるは恥だが役に立つ         | #376    | `tomiya_named_376`     | 個別                                  | Engine派生                  | classical    | 記述なし | 未確定 | #15、#52、#53、#54、#70      | 偽の脅威・犠牲・逃げ道消失                                   | 危険回避率・敗率                |
| 65  | 大工の血税               | #377    | `tomiya_named_377`     | 個別                                  | Engine派生                  | classical    | 記述なし | 未確定 | #190、#191、#192、#193、#194 | 非負辺の保証、障害再配置で再計算                                | 経路完成率・費用・攻撃成功           |
| 66  | 運命の案内人              | #387    | `tomiya_named_387`     | 個別                                  | Engine派生                  | classical    | 記述なし | 未確定 | #205、#302、#317、#323、#371 | 複数侵入経路・前提復活・誤仮説                                 | 計画阻止率                   |
| 67  | 十字架のロザリオ            | #388    | `tomiya_named_388`     | 個別                                  | Engine派生                  | classical    | 記述なし | 未確定 | #205、#302、#317、#323、#308 | 逃走路消失・偽反撃・複数事故                                  | 復旧率・コスト                 |
| 68  | エッグラ銀行              | #389    | `tomiya_named_389`     | 個別                                  | Engine派生                  | classical    | 必須   | 未確定 | #205、#302、#317、#323、#343 | 帳簿の探索枝コピー、二重返済の禁止                               | 返済成功率・勝率                |
| 69  | 震度レーダー              | #390    | `tomiya_named_390`     | 個別                                  | Engine派生                  | classical    | 記述なし | 未確定 | #205、#302、#317、#323、#326 | 摂動でCore局面を改変しない                                 | 崩壊予測精度                  |
| 70  | 命絆                  | #391    | `tomiya_named_391`     | 個別                                  | Engine派生                  | experimental | 必須   | 学習型 | #16、#205、#302、#317、#323  | 個体数上限・固定seed、探索枝の更新隔離                           | 多様性・世代適応・棋力             |
| 71  | あの日見た灯火はもうここにはない    | #392    | `tomiya_named_392`     | 個別                                  | Engine派生                  | experimental | 記述なし | 学習型 | #16、#205、#302、#314、#315  | 欠損とゼロの区別、全情報baseline                            | 忘却前後の性能差                |
| 72  | Who is your father？ | #393    | `tomiya_named_393`     | 個別                                  | Engine派生                  | experimental | 記述なし | 学習型 | #16、#197、#205、#302、#317  | 世代ごとのseed・親ID再現、対局中Champion固定                   | 世代別Elo・多様性              |
| 73  | ボウケンシャA             | #394    | `tomiya_named_394`     | 個別                                  | Engine派生                  | classical    | 記述なし | 未確定 | #16、#205、#206、#302、#317  | 予約予算とhard deadline、skill中断時の復帰                  | 時間切れ率・資源効率・勝率           |
| 74  | メタルスライムのロム          | #395    | `tomiya_named_395`     | 個別                                  | Engine派生                  | classical    | 記述なし | 未確定 | #15、#16、#52、#53、#54      | 無償飛車取り・毒駒・追撃・互角交換・逃走不能                          | 交戦頻度・生存率・敗率             |
| 75  | 泉のクリスタルスライム         | #397    | `tomiya_named_397`     | 個別                                  | Engine派生                  | experimental | 記述なし | 学習型 | #16、#205、#206、#302、#304  | action codec往復、Raw/Integrated/Fullで同一checkpoint | Elo・同予算比較               |
| 76  | ウィードスライム            | #398    | `tomiya_named_398`     | 個別                                  | Engine派生                  | experimental | 記述なし | 学習型 | #16、#205、#302、#305、#315  | 9x9端padding、layout変換前後の一致                       | Elo・同予算比較               |
| 77  | 山の上のプロペラスライム        | #399    | `tomiya_named_399`     | 個別                                  | Engine派生                  | experimental | 記述なし | 学習型 | #16、#205、#302、#305、#315  | x86実機batch1の遅延、同予算Pareto比較                      | 計算量対Elo                 |
| 78  | リリカルスライム            | #400    | `tomiya_named_400`     | 個別                                  | Engine派生                  | experimental | 記述なし | 学習型 | #16、#205、#302、#315、#317  | 量子化前後の一致、固定node対照                               | 同時間探索量・Elo              |
| 79  | おばけのゆゆる君            | #401    | `tomiya_named_401`     | 個別                                  | Engine派生                  | experimental | 記述なし | 学習型 | #16、#205、#302、#315、#317  | 出力Cへの切り詰め、通常conv対照                              | 遅延・メモリ・Elo              |
| 80  | 魔女ヒヒル               | #402    | `tomiya_named_402`     | 個別                                  | Engine派生                  | experimental | 記述なし | 学習型 | #16、#205、#302、#304、#305  | 81升tokenの座標、局所のみ・attentionのみの対照                 | Elo・融合寄与                |
| 81  | 熊のリン                | #403    | `tomiya_named_403`     | 個別                                  | Engine派生                  | experimental | 記述なし | 学習型 | #16、#205、#302、#315、#317  | 遮蔽物・成り・持駒・王手のedge                               | 同予算Elo・関係表現の寄与          |
| 82  | 案山子のユキナ             | #404    | `tomiya_named_404`     | 個別                                  | Engine派生                  | experimental | 記述なし | 学習型 | #16、#205、#302、#315、#317  | 片branch欠損時のfallback                             | 同予算Elo・融合アブレーション        |
| 83  | ブザービーター             | #405    | `tomiya_named_405`     | 個別                                  | Engine派生                  | experimental | 記述なし | 学習型 | #16、#205、#302、#317、#323  | 正常終局と時間打切りの区別                                   | 終局までの手数・終局率             |
| 84  | 図書委員のリンネ            | #406    | `tomiya_named_406`     | 個別                                  | Engine派生                  | classical    | 必須   | 未確定 | #16、#205、#302、#314、#317  | 古い評価・矛盾bound・破損・同局面異履歴                          | 再利用率・探索節約・棋力            |
| 85  | 私だけの王子様             | #410    | `tomiya_named_410`     | 個別                                  | Engine派生                  | classical    | 記述なし | 未確定 | #205、#15、#297、#376、#387  | 王手回避率と敗率の分離、強制性は全応手検査が必要                        | 被王手率・危険局面率              |
| 86  | 将棋打ちのJS             | #412    | `tomiya_named_412`     | 個別                                  | 外部adapter(pure JSをUSIで接続) | external     | 記述なし | 未確定 | #205、#206、#204、#317、#323 | JSとCoreの合法手・遷移の共通fixture、期限管理                   | JS実行時間・メモリ・棋力           |
| 87  | ちょっといい頭脳            | #414    | `tomiya_named_414`     | 個別                                  | Engine派生                  | experimental | 記述なし | 学習型 | #205、#206、#204、#320、#402 | successor生成APIを呼ばない境界、現局面のみの出力                  | 静的評価精度・勝率               |
| 88  | トレンド-マシン            | #415    | `tomiya_named_415`     | 個別                                  | Engine派生                  | classical    | 必須   | 非学習 | #205、#307、#314、#345、#346 | 最新1件の優先、不合法時の一様合法fallback、同時commit、再起動          | 一致率・記憶命中率               |
| 89  | 地底探索機               | #416    | `tomiya_named_416`     | 個別                                  | Engine派生(RustはC ABIで内包)   | classical    | 必須   | 未確定 | #205、#197、#305、#312、#406 | 小木の全幅一致・再開・hash衝突・部分層・予算                        | 探索ノード数・キャッシュ再利用率・同時間の棋力 |
| 90  | どこか物憂げな少女           | #418    | `tomiya_named_418`     | 個別                                  | Engine派生                  | experimental | 記述なし | 学習型 | #205、#330、#333、#387、#301 | 誘い駒・見かけの玉安全・矛盾仮説・予算切れ                           | 反証成功率・誤仮説棄却率・勝率         |
| 91  | 松本陽菜生徒会長            | #419    | `tomiya_named_419`     | 個別                                  | Engine派生                  | experimental | 記述なし | 学習型 | #205、#206、#204、#333、#418 | 正しい反論・誤反論・反論循環・時間切れ                             | 反論による誤判断訂正率・同予算勝率       |
| 92  | 永遠に伸びるじゃがいもの芽       | #433    | `tomiya_named_433`     | 個別                                  | Engine派生                  | experimental | 記述なし | 学習型 | 記載なし                     | N=0・P=0・NaN・overflow・同点・式交換前後の再現                | 式の探索性能と棋力(本ページの提案)      |
| 93  | 龍門の三姉妹              | #435    | `tomiya_named_435`     | 個別                                  | Engine派生                  | experimental | 記述なし | 学習型 | 記載なし                     | 一専門家のみ・全欠損・重み極端・version混在拒否                     | 専門家の寄与と棋力(本ページの提案)      |
| 94  | 数学者エレメンダール          | #436    | `tomiya_named_436`     | 個別                                  | Engine派生                  | classical    | 必須   | 未確定 | 記載なし                     | OR一勝・AND全勝・未展開子・千日手・hash衝突・中断再開                 | 証明の正確性と棋力(本ページの提案)      |
| 95  | 桐川南                 | #439    | `tomiya_named_439`     | 個別                                  | Engine派生                  | experimental | 記述なし | 学習型 | 記載なし                     | 教師優位でloss減・同特徴・符号反転・量子化前後                       | 教師手の順位と棋力(本ページの提案)      |
| 96  | 長老ピヨル               | #440    | `tomiya_named_440`     | 個別                                  | Engine派生                  | classical    | 記述なし | 未確定 | 記載なし                     | 三角端点・重複・矛盾・空集合・未知特徴                             | 棋力と知識の質                 |
| 97  | 誰かのメモ帳              | #441    | `tomiya_named_441`     | 個別                                  | Engine派生                  | experimental | 必須   | 学習型 | 記載なし                     | coarse衝突・再訪失敗・archive上限・seed分離                  | 新規局面の到達率と棋力(本ページの提案)    |
| 98  | 誰も知らないせかい           | #444    | `tomiya_named_444`     | 個別                                  | Engine派生                  | experimental | 記述なし | 学習型 | 記載なし                     | token往復・打ち/成り・未来漏洩・全仮説無効・中断                     | 生成結果の品質と棋力(本ページの提案)     |
| 99  | 言霊の毒の沼              | #445    | `tomiya_named_445`     | 個別                                  | Engine派生                  | classical    | 記述なし | 未確定 | #205、#319、#440、#436、#419 | 例外・矛盾・欠損・循環・trace replay                        | 説明の再現性と棋力               |
| 100 | 夜のおばけ なな            | #467    | `tomiya_named_467`     | 個別                                  | Engine派生                  | classical    | 必須   | 未確定 | 記載なし                     | 帰宅不能・成り・捕獲・打ち・phase境界・対局reset                   | 帰宅の遵守と前進(本ページの提案)       |
| 101 | 川のおばけ きらりちゃん        | #469    | `tomiya_named_469`     | 個別                                  | Engine派生                  | experimental | 必須   | 学習型 | 記載なし                     | 履歴padding・先後反転・未来情報なし・同局面異履歴                    | まる・かどか・完全ランダムへの勝ち越し     |
| 102 | おばけのヒイラギ            | #470    | `tomiya_named_470`     | 個別                                  | Player境界adapter(違法手提案を許す) | classical    | 記述なし | 非学習 | 記載なし                     | 飛車遠距離/桂馬/金銀後退を提案しない、拒否時の有限停止                    | 誤認識の忠実性と桂馬回避率           |
| 162 | 賢者メリースライム           | #443    | `tomiya_named_443`     | 個別                                  | Engine派生                  | experimental | 必須   | 学習型 | #16、#55、#56、#73、#74      | expert timeout・異尺度・矛盾証明・全expert失敗・randomizer=0  | リーグ総合棋力                 |

## 6. 名前なし手法単体AI（59体）

全行の接続は `Engine` 派生です。合法手違反はゼロ、固定 seed で再現、同じ予算の基準との比較を共通の条件にします。指標は勝率、悪手率、p95 着手時間、メモリ、手法固有の探索数または予測誤差です。

| 順   | family                               | 個別設計                                     | 照合                                               | kind         | 学習  | 固有fixture                           |
| --- | ------------------------------------ | ---------------------------------------- | ------------------------------------------------ | ------------ | --- | ----------------------------------- |
| 1   | `pure_continual_learning`            | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別(発展型#557は別個体、第1回対象外)                           | experimental | 学習型 | 旧heldoutの忘却測定、checkpoint固定          |
| 2   | `pure_decision_transformer`          | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別                                               | experimental | 学習型 | 因果token順、目標return固定、合法mask          |
| 3   | `pure_trajectory_transformer`        | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別                                               | experimental | 学習型 | 生成列のCore再生、不合法系列の棄却                 |
| 4   | `pure_episodic_memory`               | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別                                               | experimental | 学習型 | 未知局面fallback、履歴key照合                |
| 5   | `pure_information_gain_search`       | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別(発展型#555は別個体、第1回対象外)                           | classical    | 未確定 | 不確実性減少の優先順、根は基準value                |
| 6   | `pure_meta_learning`                 | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別(発展型#558は別個体、第1回対象外)                           | experimental | 学習型 | support/queryの漏洩なし                  |
| 7   | `pure_novelty_search`                | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別                                               | experimental | 学習型 | 記述子とarchive距離、勝敗とは別集計               |
| 8   | `pure_quality_diversity`             | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別(発展型#556は別個体、第1回対象外)                           | experimental | 学習型 | bin別elite保存、固定選択方針                  |
| 9   | `pure_successor_features_gpi`        | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別(発展型#552は別個体、第1回対象外)                           | experimental | 学習型 | ψとwの内積、複数policyのmax                 |
| 10  | `pure_uniform_random`                | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 重複: #207 R0と同じ手法。参加個体はpure_uniform_randomのみ      | classical    | 非学習 | seed固定、χ²検定                         |
| 11  | `pure_softmax_move_sampling`         | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別                                               | classical    | 非学習 | T>0、温度の極限比較                         |
| 12  | `pure_epsilon_greedy`                | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別                                               | classical    | 非学習 | ε=0とε=1                             |
| 13  | `pure_genetic_programming_evaluator` | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別                                               | experimental | 学習型 | 型付きAST・保護演算、Champion固定              |
| 14  | `pure_minimax`                       | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別                                               | classical    | 非学習 | 小木の正解                               |
| 15  | `pure_alpha_beta`                    | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別                                               | classical    | 非学習 | minimaxと結果一致、node数比較                |
| 16  | `pure_mcts_uct`                      | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別                                               | classical    | 非学習 | 未訪問優先、根は最大訪問                        |
| 17  | `pure_mcts_puct`                     | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別                                               | experimental | 学習型 | prior再正規化、固定PV model                |
| 18  | `pure_proof_number_search`           | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別                                               | classical    | 非学習 | OR/ANDの更新、証明checker                 |
| 19  | `pure_evaluation`                    | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別                                               | classical    | 非学習 | 固定重みで全合法後継の負評価最大                    |
| 20  | `pure_policy`                        | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別                                               | experimental | 学習型 | 合法mask後argmax、同点seed                |
| 21  | `pure_value`                         | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別                                               | experimental | 学習型 | 後継valueの負値最大                        |
| 22  | `pure_policy_value`                  | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別                                               | experimental | 学習型 | policyで順序、valueで選択、探索なし             |
| 23  | `pure_tree`                          | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別                                               | experimental | 学習型 | 空木fallback、atomic保存                 |
| 24  | `pure_random_avoid`                  | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 重複: #207 R1と同じ手法。実装を1つにし参加個体はpure_random_avoidのみ | classical    | 非学習 | 閾値内一様、空なら最小badness                  |
| 25  | `pure_td_lambda`                     | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別                                               | experimental | 学習型 | eligibility trace、終局reset           |
| 26  | `pure_q_learning`                    | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別                                               | experimental | 学習型 | 相手番の負のmax Q、合法mask                  |
| 27  | `pure_sarsa`                         | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別                                               | experimental | 学習型 | 実選択の次手Qをtarget                      |
| 28  | `pure_dqn`                           | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別                                               | experimental | 学習型 | replay・target network・terminal mask |
| 29  | `pure_reinforce`                     | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別                                               | experimental | 学習型 | return×log policy勾配、合法mask          |
| 30  | `pure_actor_critic`                  | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別                                               | experimental | 学習型 | advantageとTD target                 |
| 31  | `pure_ppo`                           | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別                                               | experimental | 学習型 | ratio clip・GAE・固定rollout batch      |
| 32  | `pure_supervised_policy`             | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別                                               | experimental | 学習型 | 対局単位split、top-k精度                   |
| 33  | `pure_cfr`                           | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別(#229は共通Strategyの検討、参加個体ではない)                  | experimental | 学習型 | regret matchingと平均戦略(小規模完全木)        |
| 34  | `pure_muzero`                        | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別                                               | experimental | 学習型 | unroll損失、latent MCTS                |
| 35  | `pure_alphazero`                     | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別                                               | experimental | 学習型 | 訪問分布と終局結果の教師                        |
| 36  | `pure_expert_iteration`              | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別                                               | experimental | 学習型 | 固定expertで教師生成、世代更新                  |
| 37  | `pure_nnue`                          | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別(#244は研究Issue、参加個体ではない)                        | experimental | 学習型 | 差分更新と全再計算の一致                        |
| 38  | `pure_median_rank_random`            | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別。#354(順位中央帯)と選択部品を共有し、評価器が違うので別個体              | classical    | 非学習 | 偶数と同点の規約                            |
| 39  | `pure_median_score_random`           | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別(#354は順位基準、本候補は評価値距離基準)                        | classical    | 非学習 | 尺度固定、中央値距離                          |
| 40  | `pure_topk_random`                   | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別                                               | classical    | 非学習 | K=1と全手                              |
| 41  | `pure_rank_sampling`                 | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別                                               | classical    | 非学習 | 1/r重み、同順位は同重み                       |
| 42  | `pure_uncertainty_random`            | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別                                               | experimental | 学習型 | 全不確実性0の扱い                           |
| 43  | `pure_random_branch_point`           | [43候補](PURE_43_CANDIDATE_SPEC.md)        | 個別                                               | classical    | 非学習 | 指定plyの抽出、根選択と区別                     |
| 44  | `pure_beam_search`                   | [Reference](PURE_REFERENCE_AI_DESIGN.md) | 個別                                               | experimental | 学習型 | 固定seed再現、展開数の記録                     |
| 45  | `pure_flat_monte_carlo`              | [Reference](PURE_REFERENCE_AI_DESIGN.md) | 個別                                               | classical    | 非学習 | 固定seed再現、試行数の記録                     |
| 46  | `pure_decision_tree`                 | [Reference](PURE_REFERENCE_AI_DESIGN.md) | 個別                                               | experimental | 学習型 | 固定seed再現、予測誤差の記録                    |
| 47  | `pure_random_forest`                 | [Reference](PURE_REFERENCE_AI_DESIGN.md) | 個別                                               | experimental | 学習型 | 固定seed再現、予測誤差の記録                    |
| 48  | `pure_gradient_boosting`             | [Reference](PURE_REFERENCE_AI_DESIGN.md) | 個別(発展型#559は別個体、第1回対象外)                           | experimental | 学習型 | 固定seed再現、予測誤差の記録                    |
| 49  | `pure_svm`                           | [Reference](PURE_REFERENCE_AI_DESIGN.md) | 個別                                               | experimental | 学習型 | 固定seed再現、予測誤差の記録                    |
| 50  | `pure_knn`                           | [Reference](PURE_REFERENCE_AI_DESIGN.md) | 個別                                               | experimental | 学習型 | 固定seed再現、予測誤差の記録                    |
| 51  | `pure_naive_bayes`                   | [Reference](PURE_REFERENCE_AI_DESIGN.md) | 個別                                               | experimental | 学習型 | 固定seed再現、予測誤差の記録                    |
| 52  | `pure_best_first_search`             | [Reference](PURE_REFERENCE_AI_DESIGN.md) | 個別                                               | classical    | 非学習 | 固定seed再現、展開数と収束の記録                  |
| 53  | `pure_ssstar`                        | [Reference](PURE_REFERENCE_AI_DESIGN.md) | 個別                                               | classical    | 非学習 | 固定seed再現、同一評価器の探索結果と計算量             |
| 54  | `pure_simulated_annealing`           | [Reference](PURE_REFERENCE_AI_DESIGN.md) | 個別                                               | classical    | 非学習 | 固定seed再現、温度と収束の記録                   |
| 55  | `pure_tabu_search`                   | [Reference](PURE_REFERENCE_AI_DESIGN.md) | 個別                                               | classical    | 非学習 | 固定seed再現、tabu履歴と収束の記録               |
| 56  | `pure_cma_es`                        | [Reference](PURE_REFERENCE_AI_DESIGN.md) | 個別                                               | experimental | 学習型 | 固定seed再現、世代ごとの収束記録                  |
| 57  | `pure_cross_entropy_method`          | [Reference](PURE_REFERENCE_AI_DESIGN.md) | 個別                                               | experimental | 学習型 | 固定seed再現、elite分布の収束記録               |
| 58  | `pure_thompson_sampling`             | [Reference](PURE_REFERENCE_AI_DESIGN.md) | 個別                                               | classical    | 非学習 | 固定seed再現、事後分布の更新                    |
| 59  | `pure_exp3`                          | [Reference](PURE_REFERENCE_AI_DESIGN.md) | 個別                                               | classical    | 非学習 | 固定seed再現、確率下限と重み更新                  |

## 7. 分離する共通機能（Issue の下書き、未起票）

既存の Issue がある不足は、その番号を使います。

| 不足                                                               | 扱い                                                                    |
| ---------------------------------------------------------------- | --------------------------------------------------------------------- |
| 履歴つき探索要求（K-02・K-03）                                              | 既存の [#217](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/217) |
| 特殊目的AIの trace・Objective（K-04 の一部）                                | 既存の [#378](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/378) |
| 評価値の校正と `score_cp` 以外の score 種別（K-04）                            | 下書き A                                                                 |
| 予算開始前の合法 fallback の共通関数（K-05。`engine/include/kadoka/` には見つかりません） | 下書き B                                                                 |
| 固有指標を採用 gate に追加する仕組み                                            | 下書き C                                                                 |
| リーグ対局の時間切れと、駒損・玉の安全度のコマンド（K-01）                                  | [AI構築キュー](AI_BUILD_QUEUE.md) の共通部分で追跡中。個別の Issue は下書き D               |

- 下書き A「探索結果の score 種別と校正を共通化する」: `SearchResult` を壊さず、score の種別、視点、尺度を trace に記録する。完了条件は、型、往復の試験、`score_cp` へ変換できない場合の扱いです。
- 下書き B「予算開始前の合法 fallback を共通関数にする」: 履歴と終局を考慮して1手を返す。完了条件は、予算0、合法手なし、取消の試験です。
- 下書き C「採用 gate の指標を AI ごとに追加できるようにする」: `adoption_gate.METRICS` の拡張点を定める。完了条件は、未知の指標を拒否したまま、登録した指標を評価できることです。
- 下書き D「駒損と玉の安全度の外部コマンドを作る」: `--material-cmd` と `--king-safety-cmd` に渡せるコマンドと試験を用意します。

## 8. 未完了と承認

- 主担当の承認は済んでいません。承認前に実装を始めません。
- 第7章の下書きは起票していません。
- 学習区分の「未確定」と、学習器の選定は、各 AI の担当が決めます。

### 承認

- 承認日:
