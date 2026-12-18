# つめるやつ 設計 v1

- 目的: つめるやつの子タスク（#191〜#196）の設計、採否理由、実験結果、完了条件の照合を記録します。
- 状態: 実装中（v1。#193 の専用 fixture、#195 の勝ち切り率の決定的な結果、#196 の公式リーグ登録が未達）
- 最終確認日: 2026-12-18
- 関連: [親ページ](README.md)、[Issue #190](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/190)、[#191](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/191)、[#192](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/192)、[#193](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/193)、[#194](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/194)、[#195](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/195)、[#196](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/196)

## 要約

この文書は、つめるやつの実装の設計と、実験の結果を記録します。本番の詰み証明は `mate_proof.hpp` の `prove_mate_in`（王手限定の AND/OR 探索）で、結論は「証明済み・不詰・未確定・予算切れ」の4つです。`df_pn.hpp` の df-pn は比較用の参照実装で、本番には使いません（循環を不詰として扱うため。下の #191 を参照）。根の評価は `root_scoring.hpp`、教師データは `label_dataset.hpp`、Dataset Recipe と Registry 登録は `tsumeru_dataset.hpp`、攻撃の測定は `attack_metrics.hpp`、Engine と USI は `tsumeru_engine.hpp` と `tsumeru_usi.hpp`、共通 Registry 用の個体は `tsumeru_participant.hpp` にあります。実装場所は `tools/tsumeru/` です。

## 依存順

親ページの依存順に従います。#191 の証明木を #192・#193・#194 が使い、#193 の Engine を #196 が使います。#195 の測定仕様は #196 の確認の前提です。

## 固定 SFEN 集合と fixture の作り方（#191・#195）

- 作成: `kadoka_tsumeru_fixture_gen` の出力を使います。乱数の列は seed で決まるため、同じ引数なら同じ局面になります。
  - 3手詰: `mate 3 300000 7` の先頭3件（最短が3手で、2手では詰まないことを確かめたもの）
  - 5手詰: `mate 5 400000 11` の先頭5件（最短が5手で、4手では詰まないことを確かめたもの）
  - 循環: `cycle 5 5 0` の先頭2件（5手以内で循環により Unknown になるもの）
  - 平手からの局面: `playout 20 10 3` と `playout 40 10 5`
- 固定 SFEN 集合: [fixed_sfen_v1.txt](../../../tools/tsumeru/fixtures/fixed_sfen_v1.txt) の32局面（平手1、1手詰1、3手詰3、5手詰5、循環2、平手からの局面20）。
- 注記: 王手限定の最短手数は、本番の証明の結果（N-1 手で NoMateWithinDepth）で確かめています。循環の fixture は、本番が Unknown を返すことを確かめています。
- 採否理由: 棋譜ではなく生成した局面を使いました。外部棋譜は権利と出典の確認が要るため、今回の固定集合には入れません（#194 の出典管理）。

## #191 詰み証明

- 設計: 攻め側の手番で王手だけを試す OR 探索と、防御側の全応手を調べる AND 探索を、深さ（攻め側の手数）つきで再帰します（`prove_mate_in`）。
- 全応手: 防御側の合法手を `generate_legal_moves` で全部列挙し、証明木の枝と一対一に対応させます。
- 再検証: `verify_mate_proof` は王手の合法性、全応手の網羅、手数の上限を、証明探索とは別に確かめます。
- 循環: 探索経路に同じ局面（盤面・持ち駒・手番）が戻った場合は `Unknown` にし、詰みにも不詰にもしません。
- 予算: 展開した局面の数をノード上限と比べ、超えたら `BudgetExhausted` にします（既定 200000。仮の値 #191）。
- 王手限定の採否: 王手を限定すると、攻め側の候補が少なく木が小さくなります。退けた案は、非王手を含む全合法手の探索です（防御側の詰みの前提が広がり、#192 の必至の判定と重なるため）。
- df-pn の採否: 本番は `prove_mate_in` のままにします。df-pn（`prove_mate_dfpn`）は循環を不詰（pn=∞）として扱うため、固定 SFEN 集合の循環の fixture で N=4 と N=5 の結論が本番の Unknown と違い、未確定を不詰と誤って返します（精度を優先。D-50）。退けた案は df-pn の本番採用です。展開数と時間は df-pn の方が少なく速いため、循環を未確定として扱う変更を入れてから採用を再検討します。

### df-pn との比較（実測）

測定は `kadoka_tsumeru_mate_bench fixed_sfen_v1.txt <N> 200000` で行いました。展開数は、`prove_mate_in` が関数の呼び出し回数、df-pn が探索関数の呼び出し回数です（定義が違うため、数の比は目安です）。時間は `steady_clock` の実測で、環境に依存します（この環境の値。df-pn の置換表は SFEN の文字列を鍵にしているため、時間が増えている面があります）。

| 名前 | N | 本番 結論 | 本番 展開 | 本番 us | df-pn 結論 | df-pn 展開 | df-pn us |
| --- | --- | --- | --- | --- | --- | --- | --- |
| mate1 | 3 | Proved | 2 | 152 | Proved | 1 | 247 |
| mate3_1 | 3 | Proved | 602 | 55766 | Proved | 22 | 14731 |
| mate3_2 | 3 | Proved | 650 | 58459 | Proved | 145 | 33814 |
| mate3_3 | 3 | Proved | 128 | 13744 | Proved | 17 | 6754 |
| mate3_1 | 5 | Proved | 11161 | 646062 | Proved | 22 | 2349 |
| mate5_1 | 5 | Proved | 24434 | 1740235 | Proved | 705 | 273241 |
| mate5_2 | 5 | Proved | 7772 | 452762 | Proved | 866 | 232644 |
| mate5_3 | 5 | Proved | 76211 | 3236084 | Proved | 1364 | 397760 |
| mate5_4 | 5 | Proved | 51981 | 2925410 | Proved | 718 | 192594 |
| mate5_5 | 5 | Proved | 49979 | 4379987 | Proved | 775 | 272593 |
| cycle5_1 | 5 | Unknown | 3649 | 184521 | NoMate（誤り） | 339 | 74361 |
| cycle5_2 | 5 | Unknown | 3226 | 208961 | NoMate（誤り） | 392 | 79296 |

- 結論の一致: N=3 は32局面すべて一致、N=5 は32局面中30局面が一致し、不一致は循環の2局面だけです。
- 循環の差: 循環の fixture（`8k/6R2/9/6G2/9/9/9/9/K8 b - 1`）では、N=4 で本番は Unknown、df-pn は NoMate を返します。`kadoka_tsumeru_fixture_test` が、この既知の差を記録として検査します。
- 証明木の全応手の再検証: `verify_mate_proof` で全証明を確かめています（fixture 生成と `label_position` の内部で実行）。

## #192 必至・詰めろ

- 必至: 非王手の手の後で、防御側の全応手に対して N 手以内の詰みが証明できること（`prove_after_move`）。
- 詰めろ: 防御側がパスした局面（`null_move`、手番だけを入れ替えた局面）で N 手以内の詰みが証明できること（`prove_mate_in`）。
- 分類: 必至 > 詰めろ > なし の順に判定し、途中に未確定があれば `Unknown` にします。証明木の再検証に失敗した場合も `Unknown` にします。
- パスの制限: 防御側が王手されている局面ではパスできないため、`null_move` は拒否します（相手玉を取れてしまうため）。
- 採否理由: 脅威を評価値で近似せず、証明だけで決めます（証明とヒューリスティックを分離する #190 の方針）。
- fixture（`tests/tsumeru_threat_test.cpp`）: 必至（`mate1` の `1b2b`、N=3）、詰めろ（`mate1` の `8c7b`、N=3。防御側がパスすれば詰む）、反撃で受かる例（固定集合 `po20_3` の `4h4g`。防御側に王手の応手があり、必至にも詰めろにもならない）、未確定（固定集合 `mate5_3` の `3c6c+`、N=3 で循環により未確定）。
- 反撃の例（達成）: `8k/9/4B1g1K/9/9/9/9/9/9 b - 1` で、攻め側の `5c3a` は N=3 の必至ではありません。防御側の `3c2c`（金による王手）で攻め側の詰みが崩れるためです。金を除いた `8k/9/4B3K/9/9/9/9/9/9 b - 1` では `5c3a` が必至になります。走査は `kadoka_tsumeru_fixture_scan counter 4000 11` で、候補 11 件から選びました。テストは `test_counter_check_breaks_inevitable`（`kadoka_tsumeru_threat_test`）です。
- 未達: SPH・TDSS などの脅威列の調査は未実施です（別の Issue が必要。#192）。

## #193 根の評価

- 層: 証明済みの勝ち（`Proven`）、詰めろ（`MateThreat`）、それ以外（`Unproven`）の順です。層の幅は `kTierWidth`（10000000。仮の値 #193）。
- 駒の価値: `alpha_beta::MaterialEvaluator` の差を、手番側の視点で使います。層の中で、差は ±(幅/2 - 1) に clamp します。
- 測り方（`MaterialMode`）: `None`（駒の価値なし）、`AfterMove`（1手先の駒の差）、`WorstReply`（防御側の応手の後の、攻め側に最も不利な駒の差）の3通りを比べました。
- 重みの比較実験: `kadoka_tsumeru_weight_bench fixed_sfen_v1.txt 3 2000` で、固定集合の32局面について、根の手を各測り方で選び、3手先の基準（防御側の応手ごとに攻め側の最善を選ぶ最小最大の値）との後悔値を比べました。

| 測り方 | 局面 | 基準の最良手と一致 | 平均後悔値 |
| --- | --- | --- | --- |
| None（駒の価値なし） | 32 | 10 | 312697 |
| AfterMove（1手先） | 32 | 17 | 178.125 |
| WorstReply（2手先の最悪値） | 32 | 17 | 118.75 |

- 採用: `WorstReply` を既定にします（平均後悔値が最小）。退けた案は `AfterMove` と `None` です。`None` は駒の差を見ないため、後悔値が最も大きくなります（詰みの値を含む局面の影響を含みます。内訳は未分析です）。
- 重みの扱い: 正の定数を掛けても選ぶ手（argmax）は変わらないため、重みの候補は測り方の3通りで比べました。
- 証明の順: 証明済みの手は、どの測り方でも未証明の手より上の層に入ります（テスト `test_proven_mate_in_three_is_chosen` などで確認）。
- fixture（`tests/tsumeru_scoring_test.cpp`）: 非王手の寄せ（必至の `1b2b` が証明済みの層に入る）、初期局面（詰みがなく、手を返し、証明済みの層は出ない）、全候補が未確定の局面（循環の局面で、証明できない手は証明済みの層に入らない）、証明済みの詰みの選択（N=3 の詰みの局面で、選んだ手が証明できる）、同点（同じ seed で同じ手）、None の測り方（未証明の手の評価値は0）。
- 未達: 「王手の連発で逃がす例」と「駒捨て」の専用の fixture は作っていません。層の順の検査で代替していますが、専用の局面は未作成です（#193）。駒捨ての走査（`kadoka_tsumeru_fixture_scan sacrifice`、ランダムと玉の近傍で計 41,500 局面）では、証明済みの手が駒を取られない真の駒捨ては 0 件でした。

## #194 教師データ

- ラベル: 証明できたものは `Positive`（再検証済み）、王手限定で不詰なら `Negative`、それ以外は `Unknown`。未確定（循環・予算切れ）は負にも正にもしません。
- 負のラベルの意味: 王手限定の探索で N 手以内の詰みが無いことです。一般の不詰ではありません。
- 証明木の記録: Positive の記録に、証明木を1行の文字列で入れます（`serialize_mate_proof`）。形式は「攻め側の手(USI)(防御応手(USI):子の節,…)」です。読み戻しは `parse_mate_proof`（局面が必要。形式が崩れていれば空）で、読み戻した証明木は `verify_mate_proof` で再検証します。採否理由: 既存の USI 変換だけで書け、依存を増やさないためです。退けた案は JSON（新しい依存が要る）です。
- 出自: 局面（SFEN）、対局 ID、出自（provenance）、判定の手数、証明に使ったノード数を記録します。
- 分割: 対局 ID と seed から決まる番号で、対局単位に学習・検証・テストへ分けます（同じ対局は1つの分割にだけ入ります）。
- 誤判定の収集: 再検証に失敗した記録を `collect_verification_failures` で集めます。
- 専用 recipe: `default_tsumeru_recipe()`（`tsumeru_positive` 1.0、`tsumeru_negative` 0.5。仮の値 #194）。`validate_tsumeru_recipe` は未確定の ID・負や非有限の重み・全部0を拒否します。
- Registry 登録: `make_tsumeru_dataset_metadata` で、`DatasetRegistry` に登録する metadata を作ります（source_type は self_play、生成モデルは tsumeru の v1、license は Apache-2.0）。テストで登録と読み直しを確かめます。
- 未達: 学習の効果（重みの比較）は測っていません。

## #195 攻撃の測定

- 集計: 攻撃側の勝ち・負け・引き分け・未確定を数え、未確定は分母から除きます。
- 信頼区間: Wilson の 95% 区間（z = 1.959963984540054）を使います。
- 指標: 詰み証明の結論の一致（本番と基準の df-pn）、展開数、時間を、固定 SFEN 集合ごとに表にします（`kadoka_tsumeru_mate_bench`）。
- 基準探索: 基準は df-pn です。ただし循環の局面では基準が誤るため、一致の集計から循環の局面を分けて読みます。
- 合格閾値: 未決定です。対局の勝ち切り率は、#196 の通常対局で測ってから決めます（初回測定の後。#195）。今回の測定は証明の正しさと展開量だけで、閾値の根拠にはなりません。
- 再現コマンド: `cmake --build build --target kadoka_tsumeru_mate_bench` の後、`build/kadoka_tsumeru_mate_bench tools/tsumeru/fixtures/fixed_sfen_v1.txt 3 200000`（N=5 も同様）。
- 勝ち切り率（固定集合・予算 200000、確認 N=5、対局の上限 60 手、ノード上限 2000、1 スレッド）: 確認済みの 9 局面（32 件中）を対象に、`kadoka_tsumeru_katai_match finish tools/tsumeru/fixtures/fixed_sfen_v1.txt 5 60 2000` で測りました。結果は 勝ち 5、負け 4（対局が決着しなかった 4 局は負けとして数えました。理由は `NoLegalMoves`）、引き分け 0、信頼区間は [0.267, 0.811] です。
- かたいやつとの対戦（#195、#196）: `kadoka_tsumeru_katai_match match 40 300 2000` で、色を入れ替えた 40 局（開始局面は平手）を行いました。全 40 局が千日手（`GameEndReason::Repetition`、結果 `ReplayRequired`）で終わり、決着した対局は 0 件でした。千日手は runtime では勝敗にならないため、未確定として数えています。この対局条件では勝ち切り率を測れていません。
- 合格閾値: 未決定です（#195）。決着した対局が無いため、今回の測定から閾値を決める根拠はありません。

## #196 Engine 統合

- 境界: `TsumeruEngine` は `shogi::Engine` を実装します。`SearchLimits` の node_limit と time_limit を予算へ写し、停止理由・ノード数・seed・version を `SearchResult.info` に出します。
- 着手: 候補がない場合は先頭の合法手を返します（fallback。仮の値 #196）。合法手が無ければ投了を返します。着手は `run_headless_match`（TurnRunner）が検証します。
- 設定（仮の値）: seed 既定 1、版 `tsumeru-v1`、N=3（#193）、ノード上限 2000（#196）。
- USI: `run_tsumeru_usi` は usi・isready・usinewgame・setoption・position（startpos と sfen、moves の反映）・go（nodes と movetime）・stop・quit を扱います。不正な position は無視し、直前の局面を保ちます。実行ファイルは `kadoka_tsumeru_usi`（既定の設定）です。
- 共通 Registry: `make_tsumeru_participant` で、`ParticipantRegistry` に登録できる個体を作ります（種別 experimental、系統 tsumeru、層 raw）。設定のハッシュは `dataset::sha256_hex`（SHA-256）で、設定を変えると ID も変わります。保存して戻しても同じ ID で見つかることをテストします。採否理由: かたいやつの防御評価と混ざらない独立の個体として登録するためです（防御評価器は含みません）。
- テスト: 通常対局（headless）で合法着手と再現性を確かめる既存のテスト（`kadoka_tsumeru_engine_match_test`）、USI の応答と合法な bestmove（`kadoka_tsumeru_usi_test`）。
- 実時間の打切り（達成）: `ProofBudget` に実時間の期限（`deadline`）を加え、証明の各段で確認します。`TsumeruEngine` は `time_limit` を期限に渡します。テストは `kadoka_tsumeru_realtime_test`（証明の期限 30ms、エンジンの時間制限 50ms。どちらも 5 秒未満で `BudgetExhausted` / `time_budget_exhausted` になる）です。
- Registry の永続化（達成）: `tools/tsumeru/registry/participants.v1.tsv`（`kadoka.participant_registry.v1`）を `kadoka_tsumeru_write_registry` で生成しました。テストは `kadoka_tsumeru_registry_file_test`（ファイルを読んで、再度書いても同じバイト列になることを確認）です。
- 公式リーグへの登録（未達。#196）: リポジトリには公式のリーグ名簿の仕組みがありません（`official/` は利用条件の別フォルダです）。このため、登録は Registry ファイルへの永続化で代えています。公式リーグの仕様が決まるまで未達です。
- かたいやつとの対戦: 上の #195 の項のとおり、40 局は全て千日手で、決着は 0 件です（未達）。

## 完了条件の照合

| 子 | 完了条件 | 状態 | 根拠 |
| --- | --- | --- | --- |
| #191 | 日本語正本に設計・採否理由を記録 | 達成 | 本書 #191 |
| #191 | 1手詰・3手詰・5手詰・不詰・予算切れ・循環・違法手・証明木の全応手再検証の fixture | 達成 | `kadoka_tsumeru_fixture_test`、`kadoka_tsumeru_mate_proof_test` |
| #191 | df-pn との比較と、ノード・時間の計測 | 達成（循環で結論が違う既知の差を記録） | 本書の比較表、`kadoka_tsumeru_mate_bench` |
| #191 | CTest 登録と再現手順 | 達成 | `kadoka_tsumeru_fixture_test`、親ページの再現手順 |
| #192 | 日本語正本に設計・採否理由を記録 | 達成 | 本書 #192 |
| #192 | 必至・詰めろ・詰めろだが受かる・反撃で受かる・非王手の正解・unknown の fixture | 達成 | `kadoka_tsumeru_threat_test` |
| #192 | 反撃で攻め側が負ける例（防御側の王手で必至が崩れる例） | 達成（金による王手の例） | `kadoka_tsumeru_threat_test`（`test_counter_check_breaks_inevitable`）、`kadoka_tsumeru_fixture_scan` |
| #192 | CTest 登録と再現手順 | 達成 | `kadoka_tsumeru_threat_test` |
| #193 | 日本語正本に設計・採否理由を記録 | 達成 | 本書 #193 |
| #193 | 証明済み勝ちの優先、非王手の寄せ、初期局面、同点、全候補 unknown | 達成 | `kadoka_tsumeru_scoring_test` |
| #193 | 王手の連発で逃がす例・駒捨ての fixture | 未達（専用の局面は未作成） | - |
| #193 | 評価器の重みを比較実験で決める | 達成（測り方 3 通りの比較。WorstReply を採用） | 本書の重み比較表、`kadoka_tsumeru_weight_bench` |
| #194 | 日本語正本に設計・採否理由を記録 | 達成 | 本書 #194 |
| #194 | 正負 unknown、証明根拠（証明木の記録）、provenance、再現可能な分割、誤判定収集 | 達成 | `kadoka_tsumeru_label_metrics_test`、`kadoka_tsumeru_fixture_test` |
| #194 | 専用 recipe と dataset_registry への登録 | 達成 | `kadoka_tsumeru_usi_test`（Recipe と登録の検査） |
| #195 | 固定 SFEN 集合・集計テスト・信頼区間・基準との比較・再現コマンド | 一部（固定集合・基準比較・再現コマンドは達成。合格閾値は未決定） | `fixed_sfen_v1.txt`、`kadoka_tsumeru_fixture_test`、`kadoka_tsumeru_label_metrics_test` |
| #195 | 勝ち切り率と、かたいやつとの対戦 | 未達（固定集合の勝ち切り率は 5 勝 4 敗・信頼区間 [0.267, 0.811]。かたいやつとの 40 局は全て千日手で決着 0 件） | `tools/tsumeru/bench/katai_match.cpp`（finish・match） |
| #196 | 固定 seed の通常対局・合法着手・時間/ノード打切り | 達成（実時間の期限を証明探索に反映） | `kadoka_tsumeru_engine_match_test`、`kadoka_tsumeru_usi_test`、`kadoka_tsumeru_realtime_test` |
| #196 | 独立した登録・USI・再現手順 | 達成（ParticipantRegistry への登録と復元、USI 実行ファイル、Registry ファイルへの永続化） | `kadoka_tsumeru_usi_test`、`kadoka_tsumeru_registry_file_test`、親ページの再現手順 |
| #196 | 公式リーグへの登録 | 未達（公式リーグの仕組みが未定。Registry ファイルへの永続化で代替） | `tools/tsumeru/registry/participants.v1.tsv` |
| #196 | かたいやつとの対戦（通常対局） | 未達（40 局が全て千日手で決着 0 件） | `kadoka_tsumeru_katai_match match` |

## 未解決事項

- 王手の連発で逃がす例、駒捨ての fixture（#193）。反撃の例は達成済みです（#192）。
- 合格閾値（#195）。かたいやつとの対局が千日手で決着しないため、対局条件の見直しが必要です（#196）。
- 循環を未確定として扱う df-pn（本番採用の再検討）。
- 仮の値の決定: 証明の予算（#191）、層の幅（#193）、N=3（#193）、Engine のノード上限 2000（#196）、既定 seed（#196）。今回の測定では、予算 200000 で全件が予算内に収まりました。
- 公式リーグへの登録（#196）。
