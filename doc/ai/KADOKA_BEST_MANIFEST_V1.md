# Kadoka Best 構成manifest v1

- 状態: v1 仕様
- 最終確認日: 2026-12-24

## 目的

`kadoka.best_manifest.v1` は、Raw Model、Integrated Model、Full Engineの構成と参照先を保存するJSON形式です。同じ構成から同じ `config_hash` を計算し、AIやpackageを再現する手掛かりを残します。

この3層はKadoka内部だけで対戦する仕組みを意味しません。Raw / Integrated / Fullはいずれも、古典AI、学習AI、外部AI、OSS AI、旧世代AI、実験AIなどを含む共通AI Poolの参加者候補です。対戦登録・組合せ生成・Ratingは別のLeague契約で扱います。

## 形式

```json
{
  "format": "kadoka.best_manifest.v1",
  "layer": "full",
  "package_version": "1.0.0",
  "model": null,
  "checkpoint": null,
  "source_layer": "raw",
  "target_layer": "integrated",
  "components": [
    {"role": "evaluation", "id": "kadoka.eval", "version": "1.2.0"},
    {"role": "search", "id": "kadoka.search", "version": "3.0.1"},
    {"role": "orchestrator", "id": "kadoka.orchestrator", "version": "1.0.0"}
  ],
  "config": {"deterministic": "true", "seed": "17"},
  "config_hash": "sha256:<64 lowercase hexadecimal digits>"
}
```

| Field                          | Meaning                                                       |
| ------------------------------ | ------------------------------------------------------------- |
| `format`                       | 固定値 `kadoka.best_manifest.v1`                                 |
| `layer`                        | `raw`、`integrated`、`full` のいずれか                               |
| `package_version`              | この構成packageの版                                                 |
| `model`                        | `id` と `version` を持つmodel参照。Rawでは必須                           |
| `checkpoint`                   | `id` と `version` を持つcheckpoint参照。指定時はmodel参照も必要               |
| `source_layer`, `target_layer` | 構成の移行元と移行先。指定するときは両方を書く                                       |
| `components`                   | evaluation、search、opening、endgame、orchestratorの参照。roleごとに1件まで |
| `config`                       | 再現に必要な設定値。v1ではkeyとstring値のobject                              |
| `config_hash`                  | `config` の正規化JSONに対するSHA-256                                  |

## 検証規則

- Rawにはmodel参照が必要です。
- Integratedにはmodelまたはcomponent参照が必要です。
- Fullにはorchestratorとevaluationまたはsearchのcomponentが必要です。
- すべての参照にIDとversionが必要です。checkpointはmodelを参照する構成に含めます。
- component roleは重複できません。未知のroleやmanifest fieldは拒否します。
- JSON文字列とC++ APIの文字列は正しいUTF-8を使用してください。不正なUTF-8は拒否します。
- source / target layerは同時に指定し、既知の3層名を使います。
- `config_hash` は、config keyをUTF-8 byte列の符号なし辞書順に並べ、空白なしのJSON objectを生成し、そのUTF-8 byte列をSHA-256で計算します。値は `sha256:` 接頭辞と小文字16進数64桁です。
  - 文字列中の `"` と `\` はそれぞれ `\"`、`\\` にします。
  - U+0008、U+000C、U+000A、U+000D、U+0009 はそれぞれ `\b`、`\f`、`\n`、`\r`、`\t` にします。その他の U+0000〜U+001F は小文字16進数の `\u00xx` にします。
  - `/` と U+0020 以上の文字はescapeせず、UTF-8のまま出力します。ただし `"` と `\` は上記のとおりescapeします。
  - 空config `{}` の値は `sha256:44136fa355b3678a1146ad16f7e8649e94fb4fc21fe77e8310c060f61caaff8a` です。

Hashは構成の再現性確認に使います。modelやpackageの内容完全性を保証する署名・trust情報ではありません。

## C++ API

`tools/kadoka_best/include/kadoka/best/manifest.hpp` がmanifest型とAPIを提供します。`refresh_config_hash()` で設定変更後にhashを更新し、`validate_manifest()` で検証し、`serialize_manifest()` / `deserialize_manifest()` でJSONとの変換を行います。不正な形式や参照は検証エラーとして拒否します。

## 学習器由来の参照の既定値（#211）

学習器（Trainer）から作る manifest の `model`、`checkpoint`、`package_version` は、Issue #211 の時点で命名規則が未定でした。以下を既定値とします。`make_trainer_manifest` は値の検査だけを行い、この既定値を自動では入れません。呼び出し側がこの規則に従って値を渡します。

| 項目 | 既定値 | 例（family が `td` の場合） |
| --- | --- | --- |
| `model.id` | `kadoka.model.` + 学習系統の識別名（`learning_family_name`） | `kadoka.model.td` |
| `model.version` | `package_version` と同じ値 | `1.0.0` |
| `checkpoint.id` | `kadoka.checkpoint.` + 学習系統の識別名 | `kadoka.checkpoint.td` |
| `checkpoint.version` | `model.version` と同じ値 | `1.0.0` |
| `package_version` | 呼び出し側が指定する（空不可）。ソースに版番号の定義がないため、固定値は置かない | `1.0.0` |

理由:

- 系統の識別名を id に含めると、同じ構成の中で TD と Policy の model を区別できます。
- model の version を package の版と揃えると、1つの package の版に1つの学習結果が対応し、再現の確認がしやすくなります。学習の内容の違いは `config` と `config_hash`（`trainer_config_hash`、`dataset_version`）で区別します。
- checkpoint は manifest で model を参照する必要があるため、同じ版の規則にそろえます。

退けた案:

- 連番の version（例: `1`、`2`）: 採番の状態を保存する場所が無く、別の作業場で同じ番号が衝突するため退けました。
- 設定の hash を version にする（例: `sha256:...`）: 値が長く、人が読めないため退けました。hash は `config_hash` と `trainer_config_hash` で既に残しています。
- dataset の版を version にする: 1つの model が複数の dataset の結果を含みうるため、対応が一意になりません。
- 系統の識別名を省く（例: `kadoka.model`）: 同じ構成に系統の違う model を入れたとき区別できないため退けました。

この既定値は #211 で決定しました（比べた案は上の「退けた案」）。Kadoka Best の登録の仕様を変える場合は、この節を同時に更新します。
