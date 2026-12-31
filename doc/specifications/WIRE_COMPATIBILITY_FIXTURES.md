# Wire Compatibility Fixtures

- 状態: 現行（v1）
- 最終確認日: 2026-12-31

## 要約

v1 の fixture は固定です。配布候補の verifier が読み書きの互換性を確かめ、通常 CI が既存 fixture の書き換えを拒否します。fixture の追加はできます。

## 目的

Player API、GameHistory、AI Package parser の wire compatibility を
通常CIで継続的に固定する。

この検証は単なるunit testではなく、CMake install後の配布候補を対象にする。

```text
source
  ↓ configure/build
build tree
  ↓ cmake --install
distribution candidate
  ├─ bin/kadoka_shogi
  ├─ bin/kadoka_wire_compat
  └─ share/kadoka/wire_v1/*
            ↓
      installed verifier
```

CIはsource treeのfixtureパスをverifierへ直接渡さない。

## v1 fixtures

`tests/fixtures/wire_v1/` を正本とする。

- `player_observation.json`
- `player_observation_full_clock.json`（加算時間・秒読み・1手上限の非0値）
- `player_observation_unknown_optional.json`
- `player_observation_unsupported_version.json`
- `player_action_move.json`
- `player_action_resign.json`
- `player_action_unsupported_version.json`
- `player_action_unknown_optional.json`
- `action_result_accepted.json`
- `action_result_illegal.json`
- `action_result_unknown_optional.json`
- `action_result_unsupported_version.json`
- `board_state.jsonl`
- `board_state_unsupported_version.json`
- `board_state_unknown_optional.json`
- `board_state_full_clock.json`（秒読み・加算時間・1手上限の非0値）
- `game_aux.jsonl`
- `game_aux_unsupported_version.json`
- `game_aux_unknown_optional.json`

CMake installではこれらを:

```text
share/kadoka/wire_v1/
```

へコピーする。

## verifier

配布候補には `kadoka_wire_compat` を含める。

使用例:

```text
kadoka_wire_compat <fixture-directory>
```

検証内容:

### PlayerObservation

- schema/version
- canonical encode/decode round-trip
- SFEN
- side-to-move
- visible clock（加算時間・秒読み・1手上限の非0値を含む往復）
- unknown optional field tolerance
- unsupported version rejection
- AI Package reference parserとの一致

### PlayerAction / ActionResult

- move
- resign
- accepted
- illegal + reason
- canonical round-trip
- unknown optional field tolerance
- unsupported version rejection

### BoardState / GameAux JSONL

- JSONL round-trip
- fixed game_id
- `game_id + ply` join
- `event_index` 単調増加
- visible clock round-trip（非0値を含む）
- unknown optional field tolerance
- unsupported version rejection
- illegal actionがplyを進めない
- accepted moveのみ次BoardStateを生成
- resign action
- terminal result + reason

fixtureのaction prefixは `GameHistoryRecorder` でも再実行し、
違法手でcanonical履歴が変化しないことと、合法手後のSFENが
fixtureの次BoardStateと一致することを確認する。

## compatibility policy

v1 fixtureはcompatibility contractであり、既存実装に合わせるためだけに
気軽に書き換えない。

互換な変更:

- readerが未知optional fieldを受け入れる
- producerが既存required fieldの意味を維持する
- internal implementationを変更して同じwireを生成する

breaking change例:

- required field削除
- field型変更
- enum意味変更
- SFEN/USI以外への非互換置換
- `game_id + ply` join意味変更
- illegal actionでplyが進むような変更

breaking changeが必要な場合は:

1. schema versionを更新
2. 旧version reader継続可否を明示
3. 新version fixtureを別ディレクトリで追加
4. migration / compatibility方針を文書化

既存v1 fixtureを単純上書きしてCIを通すことはしない。

## fixture の固定

canonical round-trip だけでは、serializer と fixture を同時に書き換えると CI を通ります。
そこで `tools/check_wire_fixtures.py` が基点との差分を調べ、`tests/fixtures/wire_v1/` の既存ファイルの変更・削除・改名を失敗にします。追加は通します。
判定の動作は CTest の `wire_fixtures_check_test` で確かめます。

```text
python3 tools/check_wire_fixtures.py --base origin/main --head HEAD
```

| 案                   | 内容               | 判定                                  |
| ------------------- | ---------------- | ----------------------------------- |
| 基点との git 差分を調べる     | 追加だけを許可する        | 採用。管理する値が増えず、同じ PR 内では許可の書き換えができません |
| ハッシュ一覧を置いて照合する      | 一覧と fixture を比べる | 不採用。一覧も同時に書き換えられます                  |
| verifier にハッシュを埋め込む | 実行時に照合する         | 不採用。コードと同時に書き換えられ、破損の検出は内容の検査で足ります  |
| レビューだけに任せる          | 運用で守る            | 不採用。自動の回帰検査になりません                   |

v1 の fixture を直す必要がある場合は、この検査を外さず、上の compatibility policy に従って新しい version のディレクトリを追加します。

## CI

Linux:

1. 固定 fixture の書き換え検査（Linux のみ。差分の判定は OS に依存しません）
2. Release configure
3. build
4. CTest
5. `cmake --install ... --prefix build/stage`
6. installed `kadoka_wire_compat`
7. installed `kadoka_shogi` smoke

Windows:

1. `build.bat`
2. `cmake --install ... --prefix build\stage`
3. installed `kadoka_wire_compat.exe`
4. installed `kadoka_shogi.exe` smoke
5. `build/stage` 全体をdeveloper distribution candidateとしてartifact upload

これにより、source treeだけ正常でinstall/package結果が壊れている状態も検出する。
