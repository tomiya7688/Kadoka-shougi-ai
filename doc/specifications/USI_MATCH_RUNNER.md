# USI 対局ランナー（外部 USI エンジン勝率測定）

- 目的: 外部の USI エンジン（例: やねうら王＋水匠5、やねうら王＋水匠 petite）同士を対局させ、勝率と信頼区間を測る検査ツールの仕様を定めます。
- 状態: 実装済み（外部エンジンでの実測は未実施）
- 最終確認日: 2026-12-24

> 要約: この文書は、USI に対応する 2 つの外部エンジンを、先後入れ替え・固定の開始局面・固定のノード数で対局させ、勝率と 95% 信頼区間を出すランナーの仕様を定めます。評価関数や実行ファイルはリポジトリに含めず、設定ファイルのパスで指定します。既存の [ヘッドレス対局 Runtime](HEADLESS_MATCH_RUNTIME.md) は Kadoka の `Engine` 専用であり、このランナーは別物です。

この文書の日本語版が正本です。

## 適用範囲

- 対象: USI プロトコルで標準入出力を話す外部プロセスのエンジン 2 つの対局です。
- 非対象: Kadoka エンジンの USI 化、GUI、棋譜の公開、評価関数の同梱。
- 将来: Kadoka の AI（賢者メリースライム、湯のみコウモリ、かたいやつ、公式モデル）を USI アダプタとして登録すれば、同じ設定形式で比べられる想定です。

## 設定ファイル

設定は JSON で書きます。例は `tools/usi_match/configs/suisho5_vs_petite.example.json` にあり、パスは `<ENGINE_DIR>` などの仮の値です。

```json
{
  "engines": {
    "a": {"name": "suisho5", "command": "<ENGINE_DIR>/YaneuraOu-by-gcc", "options": {"EvalDir": "<EVAL_DIR_SUISHO5>", "Threads": 1, "USI_Hash": 256}},
    "b": {"name": "suisho_petite", "command": "<ENGINE_DIR>/YaneuraOu-by-gcc", "options": {"EvalDir": "<EVAL_DIR_PETITE>", "Threads": 1, "USI_Hash": 256}}
  },
  "match": {
    "games": 100,
    "seed": 1,
    "go": {"nodes": 20000},
    "max_plies": 320,
    "opening_plies": 8,
    "jobs": 4,
    "timeout_margin_ms": 5000,
    "pass_threshold": 0.55
  }
}
```

- `games` は偶数に限ります。同じ開始局面を先後入れ替えて 2 局指すためです。
- `go` は時間制を決めます。`time_control` は `per_move`（一手時間制）か `main_time_only`（持ち手制）で、省略時は `main_time_ms` があれば `main_time_only`、なければ `per_move` とみなします。
  - `per_move` は `nodes` または `byoyomi_ms` のどちらか一方です（`go nodes <n>` / `go byoyomi <ms>`）。既定は `nodes` で、Threads = 1 のもとでは再現性が高くなります。`main_time_ms` は指定できません。
  - `main_time_only` は `main_time_ms`（1 以上の整数、対局開始時の各手番の持ち時間）と `stop_margin_ms`（1 以上の整数）が必須です。`nodes` は併用できますが、`byoyomi_ms` は指定できません。`go` には `wtime <白の残り> btime <黒の残り>` を送ります。`stop_margin_ms` は、手番側の残りがこの値になった時点で、ランナーが `stop` を送る余裕です（残りが `stop_margin_ms` 以下なら `go` の直後に送ります）。エンジンが残りを超えて考え続けても、時間切れを防げます。`per_move` では指定できません。
  - やねうら王系のエンジンは、既定のままだと秒単位の切り上げ（`RoundUpToFullSecond`）と、`NetworkDelay2` 1120・`MinimumThinkingTime` 2000 の控えで、1 手 1.9〜2.9 秒を使います。持ち手制で使う時は、エンジンの `options` に `RoundUpToFullSecond` false、`NetworkDelay` 0、`NetworkDelay2` 0、`MinimumThinkingTime` 1 を指定することを勧めます（設定の値はエンジンごとの設計判断のため、ランナーは補いません）。
  - 設定例は `tools/usi_match/configs/main_time_only.example.json` です。
- `jobs` は同時に進める対局数です。
- `fluctuation`（省略可）は、学習時の分岐の揺らぎです。省略時は決定的に指します（評価の既定）。指定する時は次の 3 項目がすべて必要で、未知の項目は拒否します。
  - `root_randomization`（0 以上 1 以下の数）: 揺らぎの手で、上位候補から散らす確率です。0 なら揺らぎません。
  - `top_k`（1 以上の整数）: 散らす時に選ぶ候補の数です。手番エンジンを `MultiPV = top_k` にして候補を取ります。
  - `branch_depth`（0 以上の整数）: 開始局面の後から、揺らぎを入れる手数です。この手数の間だけ `MultiPV` を `top_k` にし、以後は 1 に戻します。
  - 値は仮の値（#202）です。既定値は持たず、呼び出し側が実測後に決めて指定します。乱数は対局ごとに `seed` と局番号から作るので、同じ設定なら同じ揺らぎになります（エンジンの思考の揺れは除く）。
  - 既定値を持たない理由: 仮の値を既定にすると実測前に固定され、評価（決定的に指す既定）と学習の設定が混ざるためです（#510・#202）。
  - 揺らぎの規則: 手数が `branch_depth` 以上の時は乱数を引きません（#510）。それ未満では、確率 `root_randomization` で乱数を引き、外れたら最善手、当たったら先頭 `top_k` 件から一様に選びます（#510）。
  - 乱数の種は `"{seed}:fluctuation:{局番号}"` から作ります。開始局面の乱数（`"{seed}:{組番号}"`）とは別の系列です（#510）。
  - 揺らぎの手数は `opening_plies` の後から数えます。開始局面は従来どおり MultiPV の乱数で作ります。
- エンジンの `args`（文字列のリスト、省略可）は、起動時のコマンドライン引数です。テスト用の偽エンジンにモードを渡すために使い、実エンジンでは通常省略します。
- `timeout_margin_ms` は、`go` の上限に加えて、エンジンが `bestmove` を返すまでの待ち時間の余裕です。超えた場合はそのエンジンの負けとして記録します。

## 開始局面

- 開始局面は、`opening_plies` 手の指し手で作ります。
- 各手は、手番のエンジンに `MultiPV` を指定して `go nodes 1000` を実行し、返った候補（`pv` の先頭手）の上位から、`seed` から決まる乱数で 1 手を選びます。
- エンジンが返した合法手だけを使うため、ランナー自身は合法手生成を持ちません。
- 同じ `seed` と設定では、同じ開始局面が作られます。開始局面の列は結果ファイルに記録します。

## 対局規則

- 1 つの開始局面につき 2 局指します。1 局目は `a` が先手、2 局目は `a` が後手です。
- 終局は次のとおりです。
  - 手番のエンジンが `bestmove resign` を返した場合、そのエンジンの負けです。
  - `bestmove win` を返した場合、そのエンジンの勝ちです（宣言勝ち）。
  - `bestmove none` を返した場合、そのエンジンの負けです（理由は `none`）。
  - `max_plies` に達した場合は千日手・持将棋とみなさず、引き分けとして記録します。
  - 規定時間内に `bestmove` が返らない場合、または不正な応答（クラッシュ・終了）の場合は、そのエンジンの負けとして理由（`timeout` / `crash`）を記録します。
  - `main_time_only` では、手番ごとの残り時間から、`go` を送ってから `bestmove` を受けるまでの実測ミリ秒を引きます。残りが 0 以下になった手番の負けとして、理由 `time_forfeit` を記録します。`stop_margin_ms` による `stop` を送った手は、手ごとの記録（`move_times`）の `stopped` が真になります。
- エンジンの千日手・入玉宣言などの判定は、エンジン自身の応答を信じます。ランナーは独自に局面の判定を持ちません。

## 結果と集計

- 対局ごとに、1 行の JSON を JSONL に追記します。項目は、局番号、開始局面の番号、先後、結果（`a_win` / `b_win` / `draw`）、理由（`resign` / `win` / `max_plies` / `timeout` / `crash` / `time_forfeit`）、手数です。
- 集計は、`a` の得点 = (勝ち + 0.5 × 引き分け) / 局数 です。
- 信頼区間は、得点の 95% Wilson 区間で求めます。
- 判定は次のとおりです。
  - 区間の下限が `pass_threshold` 以上なら「合格」です。
  - 区間の上限が `pass_threshold` 未満なら「不合格」です。
  - それ以外は「判定保留」です。局数を増やして再測定します。
- 集計結果は `summary.json` に書きます。

## 実行

```text
python3 tools/usi_match/usi_match.py --config <設定ファイル> --out <出力フォルダ> [--jobs N] [--require-pass]
```

- 終了コード: 0 は対局が完走したことを表します（判定が不合格でも 0）。1 は設定やエンジンの起動の失敗です。`--require-pass` を付けた場合だけ、判定が「合格」以外で 3 を返します。
- 出力フォルダには、`games.jsonl`、`summary.json`、起動したエンジンの標準エラー（長い場合は末尾だけ）を置きます。
- `games.jsonl` の 1 局分には、`game`・`opening`・`a_is_black`・`result`・`reason`・`plies`・`opening_moves`・`moves`・`move_times` を含みます。`moves` は開始局面の手から始まる全手列で、長さは `plies` と一致します（学習データの元になります。Issue #428）。

## 外部エンジンとライセンス

- エンジンの実行ファイル、評価関数、棋譜は、リポジトリに含めません。
- 評価関数（水匠5 など）は、ローカルでの対局検査だけに使います。配布やアプリへの同梱はしません。
- やねうら王（GPL-3.0）は、外部プロセスとして起動するだけで、このリポジトリのコードには取り込みません。

## テスト

- 通常 CI: 偽の USI エンジン（テスト用の小さな Python スクリプト）を使い、先後入れ替え、終局の判定（resign / win / max_plies / timeout / crash）、Wilson 区間と判定の境界、集計を検査します。
- 実エンジン: 水匠5 と水匠 petite の対局は、外部ファイルが必要なため、通常 CI には入れません。手元で実行し、結果（局数・得点・区間・判定）を報告します。

## 関連文書

- [ヘッドレス対局 Runtime](HEADLESS_MATCH_RUNTIME.md)（Kadoka エンジン専用の対局）
- [公式学習レシピ v1](../training/TRAINING_RECIPE_V1.md)
