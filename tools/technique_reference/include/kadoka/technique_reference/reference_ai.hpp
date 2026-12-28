#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/preset_catalog/preset_catalog.hpp"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::technique_reference {

// Dataset provenance の source_family の固定値。
inline constexpr std::string_view kSourceFamily = "technique_reference";
// 学習専用 Technique の対照（通常学習）の technique_id。
inline constexpr std::string_view kStandardTrainingTechniqueId = "standard_training";

/* {
  "責務": "[Tier: Pure AI の3層を区別する]",
  "値": "[minimal: 最小構成の思想確認] [reference: 標準的で妥当な実装] [tuned_pure: Technique の範囲内だけで調整した純粋版]"
} */
enum class Tier : std::uint8_t { minimal, reference, tuned_pure };

/* {
  "責務": "[TechniqueMode: Technique の差分が推論にあるか学習だけにあるかを区別する]",
  "値": "[inference: 推論アルゴリズム自体が Technique] [training_only: 学習差分だけが Technique で推論は標準]"
} */
enum class TechniqueMode : std::uint8_t { inference, training_only };

/* {
  "責務": "[ComputeClass: 必要な計算資源の大きさを表す]",
  "値": "[light: CPU で軽量] [standard: 通常] [heavy: 重いモデルや GPU 前提]"
} */
enum class ComputeClass : std::uint8_t { light, standard, heavy };

/* {
  "責務": "[ReferenceManifest: Pure / Reference AI の共通 manifest（#317 の必須項目）を保持する]",
  "フィールド": "[machine_name: pure_<technique_id>[_v<版>][_<suffix>]] [technique_id: 技法の識別子] [implementation_version: 1以上] [tier: 3層] [mode: 推論/学習専用] [game: 対象ゲーム] [model_backend: model または backend の token] [config_hash: Technique の設定の sha256] [helper_components: 使う補助部品] [disabled_components: 使わない/無効化した部品] [training_source: 学習データの出所、学習なしは none] [checkpoint: sha256 または none] [dataset_samples: 学習データ量] [train_steps: 学習計算量] [compute_class: 資源区分] [hardware: 実行機の token] [node_limit: 推論の節点上限（0は未指定）] [time_limit_ms: 推論の時間上限（0は未指定）] [deterministic: 同じ入力に同じ出力か] [seed: 乱数 seed] [lineage: 論文・参照の系譜（個体IDに含めない）]"
} */
struct ReferenceManifest {
    std::string machine_name;
    std::string technique_id;
    std::uint32_t implementation_version = 1;
    Tier tier = Tier::reference;
    TechniqueMode mode = TechniqueMode::inference;
    std::string game;
    std::string model_backend;
    std::string config_hash;
    std::vector<std::string> helper_components;
    std::vector<std::string> disabled_components;
    std::string training_source = "none";
    std::string checkpoint = "none";
    std::uint64_t dataset_samples = 0;
    std::uint64_t train_steps = 0;
    ComputeClass compute_class = ComputeClass::light;
    std::string hardware;
    std::uint64_t node_limit = 0;
    std::uint64_t time_limit_ms = 0;
    bool deterministic = true;
    std::uint64_t seed = 0;
    std::string lineage;
};

/* {
  "責務": "[TechniqueProvenance: Pure AI が生成した対局の出所を表す]",
  "フィールド": "[source_family: 常に technique_reference] [technique_id: 技法] [implementation_version: 実装の版] [config_hash: Technique 設定の hash] [participant_id: 個体ID]"
} */
struct TechniqueProvenance {
    std::string source_family;
    std::string technique_id;
    std::uint32_t implementation_version = 0;
    std::string config_hash;
    std::string participant_id;

    /* {
      "責務": "[operator==: 全フィールドが一致するか比較する]",
      "引数": "[other: 比較対象]",
      "戻り値": "[equal: 一致すれば true]"
    } */
    bool operator==(const TechniqueProvenance& other) const = default;
};

/* {
  "責務": "[TechniqueStatus: Technique Registry が記録する到達段階を保持する（全て false は research only）]",
  "フィールド": "[minimal_available: Minimal がある] [reference_available: Reference がある] [trained_checkpoint_available: 学習済み checkpoint がある] [league_registered: League の Registry に登録済み] [tuned_pure_available: Tuned Pure がある]"
} */
struct TechniqueStatus {
    bool minimal_available = false;
    bool reference_available = false;
    bool trained_checkpoint_available = false;
    bool league_registered = false;
    bool tuned_pure_available = false;
};

/* {
  "責務": "[validate_manifest: manifest の必須項目と整合性を検査する]",
  "処理": "[1: 命名・token・hash を検査する] [2: 部品の重複、helper と disabled の重なり、自身の指定を拒否する] [3: 予算・seed・学習項目の整合を検査する]",
  "引数": "[manifest: 検査対象]",
  "戻り値": "[errors: 問題の一覧。空なら有効]",
  "副作用": "[なし]"
} */
[[nodiscard]] std::vector<std::string> validate_manifest(const ReferenceManifest& manifest);

/* {
  "責務": "[make_participant: manifest から安定した競技個体を作る]",
  "処理": "[1: manifest を検査する] [2: Technique・Model・Config・TimeControl から hash を作り ID を付ける（lineage は含めない）]",
  "引数": "[manifest: 対象]",
  "戻り値": "[participant: ID 付きの個体（層は raw）]",
  "エラー": "[manifest が不正なら invalid_argument]"
} */
[[nodiscard]] best::Participant make_participant(const ReferenceManifest& manifest);

/* {
  "責務": "[register_league_reference: League へ常設する Pure AI を共通 Registry に登録する]",
  "処理": "[1: Minimal は benchmark 専用として拒否する] [2: 個体を作り登録する]",
  "引数": "[registry: 登録先] [manifest: 登録する個体の manifest]",
  "戻り値": "[participant: 登録した個体]",
  "副作用": "[registry に1件追加する]",
  "エラー": "[manifest 不正、Minimal、重複 ID は invalid_argument]"
} */
best::Participant register_league_reference(best::ParticipantRegistry& registry, const ReferenceManifest& manifest);

/* {
  "責務": "[technique_status: manifest 群と League Registry から Technique の到達段階を求める]",
  "処理": "[1: technique_id が一致し有効な manifest だけを数える] [2: 個体IDが Registry にあれば登録済みにする]",
  "引数": "[technique_id: 対象] [manifests: 実装済みの manifest 群] [registry: League の Registry]",
  "戻り値": "[status: 到達段階]",
  "副作用": "[なし]"
} */
[[nodiscard]] TechniqueStatus technique_status(std::string_view technique_id,
                                               std::span<const ReferenceManifest> manifests,
                                               const best::ParticipantRegistry& registry);

/* {
  "責務": "[fair_compute_mismatches: 2個体の計算条件の差を列挙する]",
  "処理": "[1: game・backend・hardware・資源区分・推論予算・学習データ量・学習計算量を比べる]",
  "引数": "[left: 片方] [right: もう片方]",
  "戻り値": "[fields: 異なる項目名。空なら条件を揃えた比較と扱える]",
  "副作用": "[なし]"
} */
[[nodiscard]] std::vector<std::string> fair_compute_mismatches(const ReferenceManifest& left,
                                                               const ReferenceManifest& right);

/* {
  "責務": "[check_training_only_comparison: 学習専用 Technique と通常学習の対照の組が比較規約を満たすか検査する]",
  "処理": "[1: 双方の manifest を検査する] [2: 役割・計算条件・推論設定・学習データの一致と checkpoint の相違を検査する]",
  "引数": "[treatment: Technique で学習した個体] [control: 通常学習した対照個体]",
  "戻り値": "[errors: 違反の一覧。空なら比較可能]",
  "副作用": "[なし]"
} */
[[nodiscard]] std::vector<std::string> check_training_only_comparison(const ReferenceManifest& treatment,
                                                                      const ReferenceManifest& control);

/* {
  "責務": "[check_preset_binding: Pure AI と #302 の Technique Preset の対応を検査する]",
  "処理": "[1: technique_id と同じ ID の Preset があるか調べる] [2: game への対応を調べる]",
  "引数": "[manifest: Pure AI] [presets: Preset カタログ]",
  "戻り値": "[errors: 問題の一覧。空なら接続できる]",
  "副作用": "[なし]"
} */
[[nodiscard]] std::vector<std::string> check_preset_binding(const ReferenceManifest& manifest,
                                                            const shogi::preset_catalog::PresetCatalog& presets);

/* {
  "責務": "[make_provenance: manifest から Dataset 用の出所を作る]",
  "引数": "[manifest: 対局を生成した個体の manifest]",
  "戻り値": "[provenance: 出所]",
  "エラー": "[manifest が不正なら invalid_argument]"
} */
[[nodiscard]] TechniqueProvenance make_provenance(const ReferenceManifest& manifest);

/* {
  "責務": "[serialize_provenance: 出所を kadoka.technique_provenance v1 の JSON にする]",
  "引数": "[provenance: 出所]",
  "戻り値": "[json: キー順が固定の1行 JSON]",
  "エラー": "[値が不正なら invalid_argument]"
} */
[[nodiscard]] std::string serialize_provenance(const TechniqueProvenance& provenance);

/* {
  "責務": "[deserialize_provenance: kadoka.technique_provenance v1 の JSON を復元する]",
  "処理": "[1: JSON を解析する] [2: 未知・欠落の項目、版、型、値を検査する]",
  "引数": "[json: 入力]",
  "戻り値": "[provenance: 出所]",
  "エラー": "[構文や内容が不正なら invalid_argument]"
} */
[[nodiscard]] TechniqueProvenance deserialize_provenance(std::string_view json);

} // namespace kadoka::technique_reference
