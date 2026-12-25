# Training Checkpoint v1

- 目的: 学習の再開に必要な状態の保存・検証・再読込の仕様を定める。
- 状態: 現行（v1）。再開連続性テストと破損検出テストを含む。
- 最終確認日: 2026-12-24

## 目的

Training Checkpointは、学習処理を再開するための状態を保存し、読み込み時に学習設定とdatasetの互換性を確認します。特定のtensor libraryやtrainerには依存しません。trainerは重み、optimizer、scheduler、乱数生成器、dataset cursorの各状態をbyte列へencodeして渡します。

この層が保存する状態は、epoch、optimizer step、学習設定hash、dataset version、任意の数値metricsも含みます。optimizerを使わない場合など、不要なbyte列は空にできます。重み、config hash、dataset versionは必須です。

## API

- `save_checkpoint(path, state)` はtargetが存在しない場合だけ保存します。
- 保存先の親directoryは事前に存在する必要があります。
- checkpointはversion付きbinary形式で書き出し、checksumで偶発的な破損を検出します。
- 一時directoryはtargetと同じ親directoryに作り、全量を書いた後にhard linkで公開します。読み手には未完成ファイルを見せません。既存targetは置換しません。保存先のfilesystemがhard linkをサポートしない場合は保存に失敗します。
- `load_checkpoint(path, expected)` は必須field、format version、checksum、metricsを検証して状態を返します。
- expectedにconfig hashまたはdataset versionを指定した場合、不一致は読み込み失敗になります。空文字列の条件は照合しません。
- 1 checkpointの最大サイズは1 GiB、metrics数は最大100,000です。

Checksumは破損検出用であり、改ざん防止署名ではありません。公開の原子性は通常実行中の読み手に対する保証です。ファイル内容のflushは行いますが、電源断時の媒体永続性までは保証しません。保存・読込時は最大1 GiBのcheckpointに加えて復元用のbyte列をメモリに保持します。

## 保存形式

形式はlittle-endianの固定versionです。magic `KDKCKPT1`、u32 format version、u64 epoch、u64 step、u32長付きconfig hash、u32長付きdataset version、u64長付きbyte列5個（weights、optimizer、scheduler、RNG、dataset cursor）、u32 metrics個数、metrics map、u64 FNV-1a checksumの順です。各metricはu32長付き名前とIEEE 754 binary64値の組で、名前順に保存します。名前は非空、値は有限数のみです。checksumは末尾8 byteを除く全byteを対象にします。

## 境界

- モデルtensorの解釈、optimizer更新、schedulerの再構築はtrainer側の責務です。
- `latest` pointer、periodic save、best checkpoint、retentionはこのcoreに含めません。
- format versionを変更する場合は、新しいversionを読み取る移行方針と互換性テストを追加します。

## 確認

`checkpoint_store_test` は全stateのround-trip、既存targetを壊さないこと、config/dataset不一致、checksum破損、不正な必須fieldの拒否を確認します。

`checkpoint_store_test` 内の再開連続性は、同じ決定的な学習処理を連続6 stepで実行した基準と、3 stepで保存・再読込してから3 step進めた結果を比較して確認します。比較対象は重み、optimizer状態、scheduler状態、乱数生成器の次の出力、dataset cursor、stepです。乱数生成器の状態は標準出力表現で保存し、再開後の次の乱数が基準と一致することを確認します。

`checkpoint_resume_continuity_test` は、4 step後にcheckpointを保存してload後に6 step進めた結果が、中断なしの10 stepと重み・optimizer状態・乱数状態・dataset cursorまで一致することを確認します。乱数状態を復元しない場合は一致しないことも確認し、RNG継続の検査が有効であることを保証します。

`checkpoint_resume_continuity_test` は `CheckpointManager` の `save_latest` で保存した checkpoint を、新しい manager から `latest_path()` で読み直して6 step進めても、中断なしの10 stepと一致することも確認します（Issue #9 の latest pointer と resume state 復元）。

未対応（Issue #9 の非対象）: GUI pause button、best model選定、定期scheduler。`latest` pointer、periodic、best、retention は `CheckpointManager`（[Training Checkpoint Manager v1](CHECKPOINT_MANAGER_V1.md)）が担当します。

未完了（Issue #9、依存先あり）: 実trainerでの長時間学習の停止・再開は、学習用runner（`tools/heavy_job/run_heavy_slot.sh`）がmainに入るまで実行しません。runner未着のため、実学習での再開実測は本Issueの範囲で行っていません（依存先: runner の main 反映）。
