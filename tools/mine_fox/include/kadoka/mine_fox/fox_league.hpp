#pragma once

#include "kadoka/best/manifest.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/mine_fox/fox_engine.hpp"
#include "kadoka/preset_catalog/preset_catalog.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <cstdint>
#include <string>

namespace kadoka::shogi::mine_fox {

/*
{
  "責務": { "make_fox_participant": "設定とモデル版から ParticipantRegistry に登録する競技個体を作る" },
  "処理": [
    "family と model_id に Registry ID を入れ、種別 experimental・層 raw にする",
    "探索戦略・出自の重み・確信度・版を search_config_hash に入れ、個体 ID を生成する"
  ],
  "引数": { "config": "プレイ設定", "model_version": "checkpoint のモデル版名" },
  "戻り値": { "participant": "config hash と ID を設定した個体" },
  "補足": ["設定かモデル版が変わると ID が変わる"]
}
*/
[[nodiscard]] best::Participant make_fox_participant(const FoxEngineConfig& config = {},
                                                     const std::string& model_version = "v1");

/*
{
  "責務": { "register_fox_participant": "個体を作って共通 ParticipantRegistry へ登録する" },
  "引数": { "registry": "登録先", "config": "プレイ設定", "model_version": "モデル版名" },
  "戻り値": { "participant": "登録した個体" },
  "副作用": { "registry": "個体が追加される" },
  "エラー": { "std::invalid_argument": "同じ ID が登録済み" }
}
*/
best::Participant register_fox_participant(best::ParticipantRegistry& registry, const FoxEngineConfig& config = {},
                                           const std::string& model_version = "v1");

/*
{
  "責務": { "make_fox_manifest": "コンの AI Package を kadoka.best_manifest.v1 の raw 層 manifest として作る" },
  "処理": [
    "model に lonely_fox_kon と model_version を入れ、config に探索設定を入れて config_hash を計算する",
    "validate_manifest で検査し、問題があれば拒否する"
  ],
  "引数": { "config": "プレイ設定", "model_version": "checkpoint のモデル版名（空なら拒否）" },
  "戻り値": { "manifest": "検証済み manifest（config_hash は個体の search_config_hash と同じ）" },
  "エラー": { "std::invalid_argument": "manifest の検査に失敗" },
  "補足": ["外部プロセスの実行入口は kadoka_mine_fox の play。OS 固有の隔離 backend は runner 共通の未実装項目（#504）"]
}
*/
[[nodiscard]] best::KadokaBestManifest make_fox_manifest(const FoxEngineConfig& config = {},
                                                         const std::string& model_version = "v1");

// 公式AI ID と、部品となる Technique ID。Technique と公式AIは別の名前空間にする（#504）。
inline constexpr std::string_view kFoxOfficialId = "official-lonely-fox-kon";
inline constexpr std::string_view kFoxTechniqueId = "position_mine_learning";

/*
{
  "責務": { "register_fox_official": "局面単位 Mine Learning の Technique Preset と公式AI「一人ぼっちのキツネ コン」を登録する" },
  "処理": [
    "Technique position_mine_learning が未登録なら、学習可能な Preset として presets へ登録する",
    "official-lonely-fox-kon を、その Technique だけを部品にして officials へ登録する"
  ],
  "引数": { "presets": "Preset カタログ", "officials": "公式AIカタログ" },
  "戻り値": "なし",
  "副作用": { "presets": "未登録なら Preset が増える", "officials": "公式AIが増える" },
  "エラー": { "std::invalid_argument": "同じ公式AI ID が登録済み" }
}
*/
void register_fox_official(preset_catalog::PresetCatalog& presets, preset_catalog::OfficialAiCatalog& officials);

/*
{
  "責務": { "ComparisonReport": "コンと対戦相手の同条件対局の集計を保持する" },
  "フィールド": {
    "games": "対局数", "fox_wins": "コンの勝ち", "opponent_wins": "相手の勝ち", "draws": "引分",
    "fox_illegal": "コンの不正出力数", "opponent_illegal": "相手の不正出力数",
    "total_plies": "指した手の総数"
  }
}
*/
struct ComparisonReport {
    std::uint32_t games{0};
    std::uint32_t fox_wins{0};
    std::uint32_t opponent_wins{0};
    std::uint32_t draws{0};
    std::uint32_t fox_illegal{0};
    std::uint32_t opponent_illegal{0};
    std::uint64_t total_plies{0};
};

/*
{
  "責務": { "run_comparison": "コンと相手 Engine を同じ開始局面・上限で先後交互に対局させる" },
  "処理": [
    "偶数局目はコンが先手、奇数局目は後手にする",
    "各局を run_headless_match で行い、勝敗と不正出力を集計する"
  ],
  "引数": { "fox": "コンの Engine", "opponent": "相手 Engine（湯のみコウモリなど）", "games": "対局数（1 以上）", "opening": "開始局面", "limits": "共通の対局上限" },
  "戻り値": { "report": "集計" },
  "副作用": { "Engine": "search が呼ばれる" },
  "エラー": { "std::invalid_argument": "games が 0" }
}
*/
[[nodiscard]] ComparisonReport run_comparison(Engine& fox, Engine& opponent, std::uint32_t games,
                                              const Position& opening, const runtime::MatchLimits& limits);

} // namespace kadoka::shogi::mine_fox
