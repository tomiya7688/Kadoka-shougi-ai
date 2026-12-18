#pragma once

// 役割: 経路つき学習sampleを Dataset Pool（保存先ディレクトリ）へ保存し、ID で読み戻し、別の Pool へ共有する（#58）。
// 概要: sample の JSON Lines 本体・内容ハッシュ付きの manifest・Dataset メタデータ（Registry）の3つを1つの Pool ルートに置く。
// 注意: Dataset Registry はメタデータだけを扱う既存の仕様で、本モジュールが実データの保存を担う（#58）。

#include "kadoka/dataset/dataset_registry.hpp"
#include "kadoka/training_sample/training_sample.hpp"

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace kadoka::training_sample::dataset_pool {

/*
{
  "責務": { "PoolEntry": "Pool に保存された1件の Dataset の出自・内容ハッシュ・sample 件数" },
  "フィールド": {
    "metadata": "Registry に登録された Dataset メタデータ",
    "sha256": "sample の JSON Lines 本体の SHA-256（小文字16進64桁）",
    "count": "sample の件数"
  }
}
*/
struct PoolEntry {
    kadoka::dataset::DatasetMetadata metadata{};
    std::string sha256{};
    std::size_t count{0};
};

/*
{
  "責務": { "LoadedDataset": "Pool から検証つきで読み戻した Dataset" },
  "フィールド": {
    "entry": "保存時の出自・ハッシュ・件数",
    "samples": "検証済みの sample の列"
  }
}
*/
struct LoadedDataset {
    PoolEntry entry{};
    std::vector<TrainingSample> samples{};
};

/*
{
  "責務": { "save": "sample の列と Dataset メタデータを Pool へ保存する。同じ ID・同じ内容での再保存は何もせず既存の記録を返す（冪等）" },
  "処理": "ID を検査し、JSON Lines を作ってハッシュを求める。既存 ID は内容とメタデータの一致を確かめ、一致すれば既存を返し、違えば拒否する。新規は Registry に登録し、sample と manifest を書き出す。途中で失敗したら Registry の登録を取り消す",
  "引数": {
    "root": "Pool のルートディレクトリ（無ければ作る）",
    "metadata": "保存する Dataset のメタデータ",
    "samples": "保存する sample の列"
  },
  "戻り値": { "PoolEntry": "保存された Dataset の記録" },
  "エラー": {
    "std::invalid_argument": "ID・メタデータ・sample のいずれかが不正な場合",
    "std::runtime_error": "同じ ID で内容・メタデータが異なる場合、または書き出しに失敗した場合"
  }
}
*/
[[nodiscard]] PoolEntry save(const std::filesystem::path& root, const kadoka::dataset::DatasetMetadata& metadata,
                             const std::vector<TrainingSample>& samples);

/*
{
  "責務": { "load": "Pool から ID の Dataset を読み、内容ハッシュと件数を検証してから返す" },
  "処理": "Registry でメタデータを引き、manifest のハッシュと JSON Lines 本体を照合する。件数も照合する",
  "引数": {
    "root": "Pool のルートディレクトリ",
    "dataset_id": "読む Dataset の ID"
  },
  "戻り値": { "LoadedDataset": "検証済みの記録と sample の列" },
  "エラー": {
    "std::invalid_argument": "ID が不正な場合",
    "std::runtime_error": "ID が無い・manifest が無い・ハッシュ or 件数が一致しない（改変）場合"
  }
}
*/
[[nodiscard]] LoadedDataset load(const std::filesystem::path& root, const std::string& dataset_id);

/*
{
  "責務": { "share": "別の Pool の Dataset を検証してから自分の Pool へ取り込む（共有）" },
  "処理": "load で送り元を検証して読み、同じ内容を save で送り先へ保存する。送り先に同じ ID で別内容があれば拒否する",
  "引数": {
    "source_root": "送り元 Pool のルート",
    "destination_root": "送り先 Pool のルート",
    "dataset_id": "共有する Dataset の ID"
  },
  "戻り値": { "PoolEntry": "送り先に保存された Dataset の記録" },
  "エラー": { "std::runtime_error": "送り元の検証に失敗した場合、または送り先で内容が衝突した場合" }
}
*/
[[nodiscard]] PoolEntry share(const std::filesystem::path& source_root, const std::filesystem::path& destination_root,
                              const std::string& dataset_id);

} // namespace kadoka::training_sample::dataset_pool
