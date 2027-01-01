#pragma once

/* {
  "責務": {"latent_jepa_provenance": "JEPA型潜在予測器の独立学習 recipe を正規化し、設定 hash と固定 seed の記録（provenance）を作る・照合する"},
  "依存": ["kadoka_shogi_latent_jepa", "kadoka_shogi_dataset_transformer（sha256_hex）"]
} */

#include "kadoka/latent_jepa/jepa_core.hpp"

#include <cstddef>
#include <cstdint>
#include <string>

namespace kadoka::latent_jepa {

/* {
  "責務": {"LatentJepaRecipe": "独立学習の手順（recipe 名・構成・学習 step 数）を保持する"},
  "フィールド": {
    "recipe_id": "recipe の識別名（空でない文字列。例: JEPA_LINEAR_V1）",
    "config": "学習器の構成。seed を含む",
    "steps": "学習 step 数（1以上）"
  },
  "補足": ["step 数は provenance に記録し、同じ構成でも学習量が違う結果を区別する"]
} */
struct LatentJepaRecipe {
    std::string recipe_id{};
    LatentJepaConfig config{};
    std::size_t steps = 0;
};

/* {
  "責務": {"LatentJepaProvenance": "recipe から作る出自の記録（設定 hash・seed・step 数・スキーマ版）を保持する"},
  "フィールド": {
    "schema_version": "provenance のスキーマ版（現在は latent_jepa_provenance/v1）",
    "recipe_id": "recipe の識別名",
    "config_hash": "正規化した設定 JSON の SHA-256。sha256: の後ろに小文字16進64桁",
    "seed": "固定 seed（config.seed の写し）",
    "steps": "学習 step 数"
  }
} */
struct LatentJepaProvenance {
    std::string schema_version{};
    std::string recipe_id{};
    std::string config_hash{};
    std::uint64_t seed = 0;
    std::size_t steps = 0;
};

/* {
  "責務": {"canonical_config_json": "構成を、キー順固定・空白なし・数値を %.17g で書いた JSON 文字列に直す（同じ構成なら常に同じ文字列）"},
  "処理": ["キーを辞書順に並べて書く", "整数は十進表記、実数は %.17g で書く", "空白と改行を入れない"],
  "引数": {"config": "正規化する学習器の構成"},
  "戻り値": {"json": "正規化された JSON 文字列"},
  "副作用": {"なし": "純粋関数"},
  "エラー": {"なし": "例外を投げない"}
} */
[[nodiscard]] std::string canonical_config_json(const LatentJepaConfig& config);

/* {
  "責務": {"config_hash": "構成の正規化 JSON に対する SHA-256 を sha256: 接頭辞付きで返す"},
  "処理": ["canonical_config_json で正規化する", "sha256_hex で digest を求める", "sha256: を前に付ける"],
  "引数": {"config": "ハッシュする学習器の構成"},
  "戻り値": {"hash": "sha256: + 小文字16進64桁"},
  "副作用": {"なし": "純粋関数"},
  "エラー": {"なし": "例外を投げない"}
} */
[[nodiscard]] std::string config_hash(const LatentJepaConfig& config);

/* {
  "責務": {"make_provenance": "recipe を検証し、出自の記録を作る"},
  "処理": [
    "recipe_id が空でないことと steps が1以上であることを検査する",
    "構成を LatentJepa の構成検査に通す（値域外は例外）",
    "config_hash と seed を記録する"
  ],
  "引数": {"recipe": "記録する学習 recipe"},
  "戻り値": {"provenance": "作成した出自の記録"},
  "副作用": {"なし": "純粋関数"},
  "エラー": {"invalid_argument": "recipe_id が空、steps が0、または構成が値域外"}
} */
[[nodiscard]] LatentJepaProvenance make_provenance(const LatentJepaRecipe& recipe);

/* {
  "責務": {"verify_provenance": "recipe から作り直した出自の記録と、保存された記録が一致するかを判定する"},
  "処理": ["make_provenance で recipe から記録を作り直す", "スキーマ版・recipe_id・config_hash・seed・steps の全てを比較する"],
  "引数": {
    "recipe": "照合する学習 recipe",
    "saved": "保存されている出自の記録"
  },
  "戻り値": {"matches": "全項目が一致すれば true、一つでも違えば false"},
  "副作用": {"なし": "純粋関数"},
  "エラー": {"invalid_argument": "recipe が make_provenance の検査に通らない場合"}
} */
[[nodiscard]] bool verify_provenance(const LatentJepaRecipe& recipe, const LatentJepaProvenance& saved);

} // namespace kadoka::latent_jepa
