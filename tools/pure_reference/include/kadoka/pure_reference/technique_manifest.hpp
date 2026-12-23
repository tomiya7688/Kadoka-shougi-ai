#pragma once

#include "kadoka/best/participant_registry.hpp"

#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::pure_reference {

/*
{
  "責務": "kSourceFamilyTechniqueReference: Dataset の source_family に入れる固定値を定める",
  "補足": "Issue #317。変更すると既存の出自と一致しなくなる"
}
*/
inline constexpr std::string_view kSourceFamilyTechniqueReference = "technique_reference";

/*
{
  "責務": "TechniqueTier: 同じTechniqueの実装層（Minimal/Reference/Tuned Pure）を区別する"
}
*/
enum class TechniqueTier { minimal, reference, tuned_pure };

/*
{
  "責務": "RegistryStage: Technique Registryでの到達段階を順序付きで表す",
  "補足": "値の大小が進行順。league_registeredより前は常設投入しない"
}
*/
enum class RegistryStage {
    research_only,
    minimal_available,
    reference_available,
    trained_checkpoint_available,
    league_registered,
    tuned_pure_available
};

/*
{
  "責務": "TechniqueManifest: Pure / Reference AI 共通のmanifestを保持する",
  "フィールド": "technique_id: pure_で始まる機械名 / implementation_version: 実装版 / game・backend: 対象と基盤 / helper_components: 使用helper / disabled_components: 明示的に無効化した要素 / training_source・checkpoint: 学習出自 / compute_class・inference_budget: 計算条件 / deterministic・seed: 再現設定 / lineage: 論文・参照元 / training_only: 学習差分のみのTechniqueか / tier・stage: 層と登録段階"
}
*/
struct TechniqueManifest {
    std::string technique_id;
    std::string implementation_version;
    std::string game;
    std::string backend;
    TechniqueTier tier = TechniqueTier::reference;
    RegistryStage stage = RegistryStage::research_only;
    std::vector<std::string> helper_components;
    std::vector<std::string> disabled_components;
    std::string training_source;
    std::string checkpoint;
    std::string compute_class;
    std::string inference_budget;
    bool deterministic = true;
    std::string seed;
    std::string lineage;
    bool training_only = false;
};

/*
{
  "責務": "TechniqueProvenance: Pure AI生成対局のDataset出自を保持する",
  "フィールド": "source_family: 常にtechnique_reference / technique_id: 手法 / config_hash: 実装・設定hash"
}
*/
struct TechniqueProvenance {
    std::string source_family;
    std::string technique_id;
    std::string config_hash;
};

/*
{
  "責務": "FairComputeSpec: Technique個体と対照個体を揃える計算条件を保持する",
  "フィールド": "architecture: 基盤構造 / dataset_budget: Dataset量 / train_compute: 学習計算量 / inference_time_ms: 推論時間 / hardware: 実行環境"
}
*/
struct FairComputeSpec {
    std::string architecture;
    std::string dataset_budget;
    std::string train_compute;
    std::string inference_time_ms;
    std::string hardware;
};

/*
{
  "責務": "MatchSummary: 1組の対戦成績を保持する",
  "フィールド": "pure_id: Pure個体ID / opponent_id: 相手ID / opponent_is_official: 相手が公式AIか / wins・losses・draws: Pure側の成績"
}
*/
struct MatchSummary {
    std::string pure_id;
    std::string opponent_id;
    bool opponent_is_official = false;
    int wins = 0;
    int losses = 0;
    int draws = 0;
};

/*
{
  "責務": "DashboardRow: Pure個体ごとの公式AI・他Pure AIとの比較行を保持する",
  "フィールド": "pure_id: 個体ID / official_games・official_win_rate: 公式AI戦 / pure_games・pure_win_rate: 他Pure戦"
}
*/
struct DashboardRow {
    std::string pure_id;
    int official_games = 0;
    double official_win_rate = 0.0;
    int pure_games = 0;
    double pure_win_rate = 0.0;
};

/*
{
  "責務": "tier_name: TechniqueTierを保存名へ変換する",
  "引数": "tier: 層",
  "戻り値": "minimal / reference / tuned_pure"
}
*/
[[nodiscard]] std::string_view tier_name(TechniqueTier tier) noexcept;

/*
{
  "責務": "stage_name: RegistryStageを保存名へ変換する",
  "引数": "stage: 登録段階",
  "戻り値": "段階名"
}
*/
[[nodiscard]] std::string_view stage_name(RegistryStage stage) noexcept;

/*
{
  "責務": "validate_technique_manifest: 必須項目・Pure規約を検査する",
  "引数": "manifest: 検査対象",
  "戻り値": "問題がなければ空、それ以外はエラー一覧",
  "処理": "1: 必須項目 2: pure_接頭辞 3: helperとdisabledの重複禁止 4: 非決定時のseed要件を確認"
}
*/
[[nodiscard]] std::vector<std::string> validate_technique_manifest(const TechniqueManifest& manifest);

/*
{
  "責務": "manifest_config: manifestの同一性を決める項目を正規化mapへ変換する",
  "引数": "manifest: 変換元",
  "戻り値": "キー順固定のmap。helperは並び順に依存しない"
}
*/
[[nodiscard]] std::map<std::string, std::string> manifest_config(const TechniqueManifest& manifest);

/*
{
  "責務": "manifest_hash: manifest全体の安定hashを返す",
  "引数": "manifest: 対象",
  "戻り値": "compute_config_hashによるhash"
}
*/
[[nodiscard]] std::string manifest_hash(const TechniqueManifest& manifest);

/*
{
  "責務": "make_participant: manifestから表示名に依存しない競技個体を作る",
  "引数": "manifest: 検証済みmanifest",
  "戻り値": "ID・config hash設定済みの個体。不正ならinvalid_argument",
  "補足": "checkpointを持つ個体はexperimental、それ以外はclassical。層はraw"
}
*/
[[nodiscard]] best::Participant make_participant(const TechniqueManifest& manifest);

/*
{
  "責務": "make_provenance: 対局Datasetへ保存する出自を作る",
  "引数": "manifest: 対象",
  "戻り値": "source_family=technique_reference、technique_id、manifest_hashを持つ出自"
}
*/
[[nodiscard]] TechniqueProvenance make_provenance(const TechniqueManifest& manifest);

/*
{
  "責務": "validate_provenance: 出自の必須項目と固定値を検査する",
  "引数": "provenance: 対象",
  "戻り値": "エラー一覧。空なら有効"
}
*/
[[nodiscard]] std::vector<std::string> validate_provenance(const TechniqueProvenance& provenance);

/*
{
  "責務": "register_for_league: League登録契約を検査して共通Registryへ登録する",
  "引数": "registry: 登録先 / manifest: 登録する個体のmanifest",
  "戻り値": "登録した個体",
  "エラー": "invalid_argument: manifest不正、Minimal層、reference_available未満、同一ID重複",
  "補足": "Minimalはbenchmark中心のため常設しない"
}
*/
best::Participant register_for_league(best::ParticipantRegistry& registry, const TechniqueManifest& manifest);

/*
{
  "責務": "validate_fair_compute: 学習差分のみの個体と対照個体の計算条件一致を検査する",
  "引数": "treatment: Technique個体側 / control: 対照個体側",
  "戻り値": "不一致項目のエラー一覧。空なら公平"
}
*/
[[nodiscard]] std::vector<std::string> validate_fair_compute(const FairComputeSpec& treatment,
                                                             const FairComputeSpec& control);

/*
{
  "責務": "validate_training_only_pair: training-only Techniqueの比較規約を検査する",
  "引数": "treatment: Technique個体 / control: 通常学習の対照個体 / treatment_spec・control_spec: 計算条件",
  "戻り値": "エラー一覧。treatmentがtraining_onlyで、checkpointと同一計算条件を持つなら空"
}
*/
[[nodiscard]] std::vector<std::string> validate_training_only_pair(const TechniqueManifest& treatment,
                                                                   const TechniqueManifest& control,
                                                                   const FairComputeSpec& treatment_spec,
                                                                   const FairComputeSpec& control_spec);

/*
{
  "責務": "build_dashboard: 対戦成績をPure個体ごとの公式AI比較行へ集計する",
  "引数": "results: 対戦成績一覧",
  "戻り値": "pure_id順の行。勝率は引分を0.5勝として数える"
}
*/
[[nodiscard]] std::vector<DashboardRow> build_dashboard(const std::vector<MatchSummary>& results);

/*
{
  "責務": "render_dashboard: dashboard行をタブ区切りテキストにする",
  "引数": "rows: 行",
  "戻り値": "ヘッダー付きテキスト"
}
*/
[[nodiscard]] std::string render_dashboard(const std::vector<DashboardRow>& rows);

/*
{
  "責務": "detect_regression: 勝率の低下がregressionに当たるか判定する",
  "引数": "baseline_rate: 基準勝率 / current_rate: 現在勝率 / games: 現在の対局数 / tolerance: 許容低下幅 / min_games: 判定に必要な最小対局数",
  "戻り値": "対局数が足り、低下幅がtoleranceを超えたらtrue"
}
*/
[[nodiscard]] bool detect_regression(double baseline_rate, double current_rate, int games, double tolerance,
                                     int min_games) noexcept;

/*
{
  "責務": "initial_pure_batch: main上で登録済みの単体Pure AIの初期投入manifestを返す",
  "戻り値": "Reference層・league_registered段階のmanifest一覧",
  "補足": "#205配下のうち実装がmainにある手法のみ。未実装の手法は含めない"
}
*/
[[nodiscard]] std::vector<TechniqueManifest> initial_pure_batch();

/*
{
  "責務": "register_initial_batch: 初期バッチを共通Registryへ一括登録する",
  "引数": "registry: 登録先",
  "戻り値": "登録した個体一覧"
}
*/
std::vector<best::Participant> register_initial_batch(best::ParticipantRegistry& registry);

} /* namespace kadoka::pure_reference */
