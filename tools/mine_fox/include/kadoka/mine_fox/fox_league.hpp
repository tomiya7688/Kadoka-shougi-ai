#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/mine_fox/fox_engine.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <cstdint>
#include <string>
#include <vector>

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

/*
{
  "責務": { "ExperimentConfig": "世代ごとの学習と同条件の対局比較の設定を保持する" },
  "フィールド": {
    "generations": "世代数（暫定 preset、#504）",
    "self_play": "1世代ぶんの自己対局の設定",
    "evaluation_games": "世代ごとの比較対局数（暫定 preset、#504）",
    "limits": "比較対局の共通上限"
  }
}
*/
struct ExperimentConfig {
    std::uint32_t generations{3};
    SelfPlayConfig self_play{};
    std::uint32_t evaluation_games{2};
    runtime::MatchLimits limits{};
};

/*
{
  "責務": { "GenerationRecord": "1世代ぶんの学習量・記憶量・対局結果を保持する" },
  "フィールド": {
    "generation": "学習後の世代番号",
    "self_play": "自己対局の集計",
    "metrics": "学習後の経験表の指標",
    "comparison": "学習後のコンと相手の対局集計"
  }
}
*/
struct GenerationRecord {
    std::uint64_t generation{0};
    SelfPlayReport self_play{};
    StoreMetrics metrics{};
    ComparisonReport comparison{};
};

/*
{
  "責務": { "run_generation_experiment": "自己対局学習と比較対局を世代ごとに繰り返して記録する" },
  "処理": [
    "1世代ぶん run_self_play で学習する",
    "学習後の store を使うコンと相手を run_comparison で対局させる。比較中は学習しない",
    "比較対局のコンは Greedy にし、学習した見積りだけで指す"
  ],
  "引数": {
    "store": "学習対象の経験表（null 不可）",
    "opponent": "相手 Engine。湯のみコウモリ（#57・#58）はここへ渡す",
    "config": "実験の設定",
    "opening": "開始局面"
  },
  "戻り値": { "records": "世代順の記録" },
  "副作用": { "store": "学習され、世代が進む", "opponent": "search が呼ばれる" },
  "エラー": { "std::invalid_argument": "store が null、世代数か比較対局数が 0、または自己対局の設定が不正" }
}
*/
[[nodiscard]] std::vector<GenerationRecord> run_generation_experiment(const std::shared_ptr<ExperienceStore>& store,
                                                                      Engine& opponent, const ExperimentConfig& config,
                                                                      const Position& opening);

/*
{
  "責務": { "experiment_to_tsv": "実験記録を見出し行つきの TSV にする" },
  "引数": { "records": "世代順の記録" },
  "戻り値": { "tsv": "世代・局面数・経験数・集約率・再利用率・概算バイト数・勝敗・手数" }
}
*/
[[nodiscard]] std::string experiment_to_tsv(const std::vector<GenerationRecord>& records);

} // namespace kadoka::shogi::mine_fox
