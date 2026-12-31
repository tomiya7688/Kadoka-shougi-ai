#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/dataset/dataset_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/hyper_fast/hyper_fast.hpp"
#include "kadoka/league/match_scheduler.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace kadoka::shogi::hyper_fast {

/*
{
  "責務": { "make_hyper_fast_participant": "設定から ParticipantRegistry に登録する競技個体を作る" },
  "処理": [
    "family と model_id に Registry ID を入れ、種別 classical・層 raw にする",
    "preset・予算・C core version を search_config_hash に入れる",
    "ai_id=hyper_fast・primary_class=search・backend=c・history_aware=true などの属性も hash に入れる",
    "time-control と hardware profile を time_control_config_hash に入れ、個体 ID を生成する"
  ],
  "引数": { "config": "個体の設定" },
  "戻り値": { "participant": "config hash と ID を設定した個体" },
  "補足": ["config・時間設定・ハードウェアが変わると ID が変わる"]
}
*/
[[nodiscard]] best::Participant make_hyper_fast_participant(const HyperFastConfig& config = {});

/*
{
  "責務": { "register_hyper_fast_participant": "個体を作って共通 ParticipantRegistry へ登録する（公式 League 登録）" },
  "引数": { "registry": "登録先", "config": "個体の設定" },
  "戻り値": { "participant": "登録した個体" },
  "エラー": { "std::invalid_argument": "同じ ID が登録済み、または個体が不正" }
}
*/
best::Participant register_hyper_fast_participant(best::ParticipantRegistry& registry,
                                                  const HyperFastConfig& config = {});

/*
{
  "責務": { "LeagueEntrant": "対局ハーネスへ渡す個体と、その Engine の組" },
  "フィールド": { "participant": "Registry へ登録する個体", "engine": "対局に使う Engine（寿命は呼び出し側が保証する）" }
}
*/
struct LeagueEntrant {
    best::Participant participant{};
    Engine* engine{nullptr};
};

/*
{
  "責務": { "LeagueGameLog": "1 局の記録を保持する" },
  "フィールド": {
    "match_id": "対局 ID", "black_id": "先手の個体 ID", "white_id": "後手の個体 ID", "seed": "対局の seed",
    "result": "結果名", "plies": "指した手数", "black_illegal": "先手の不正出力の回数", "white_illegal": "後手の不正出力の回数"
  }
}
*/
struct LeagueGameLog {
    std::string match_id;
    std::string black_id;
    std::string white_id;
    std::uint64_t seed{0};
    std::string result;
    std::size_t plies{0};
    std::uint32_t black_illegal{0};
    std::uint32_t white_illegal{0};
};

/*
{
  "責務": { "LeagueRun": "対局ハーネスの結果を保持する" },
  "フィールド": {
    "registry_text": "ParticipantRegistry の保存形式",
    "games": "対局ログ",
    "trajectories": "data-generation League のときだけ。判断ごとの candidate trajectory（final_result 入り）"
  }
}
*/
struct LeagueRun {
    std::string registry_text;
    std::vector<LeagueGameLog> games;
    std::vector<DecisionTrajectory> trajectories;
};

/*
{
  "責務": { "run_hyper_fast_league": "個体を登録し、ai_league の計画どおりに headless 対局する（公式 League）" },
  "処理": ["個体数と Engine を検証し Registry へ登録する", "create_schedule の総当たりを開始局面から対局する"],
  "引数": { "entrants": "個体と Engine（2 件以上）", "options": "対局計画", "limits": "共通の対局上限", "opening": "開始局面" },
  "戻り値": { "run": "Registry の保存形式と対局ログ" },
  "エラー": { "std::invalid_argument": "個体が 2 件未満・Engine が空・個体が不正" }
}
*/
[[nodiscard]] LeagueRun run_hyper_fast_league(const std::vector<LeagueEntrant>& entrants,
                                              const league::SchedulerOptions& options,
                                              const runtime::MatchLimits& limits, const Position& opening);

/*
{
  "責務": { "run_hyper_fast_data_generation_league": "data-generation League。対局しながら Hyper Fast の candidate trajectory を集め、対局結果を final_result へ埋める" },
  "処理": [
    "公式 League と同じ計画で対局する",
    "Hyper Fast の Engine は record_trajectory が有効なものだけ記録を持つ",
    "対局後、Hyper Fast の手番ごとに win・loss・draw を final_result へ書く",
    "相手は RandomAvoid・評価関数型・Pure AI・specialist・過去の Hyper Fast checkpoint など任意の Engine"
  ],
  "引数": { "entrants": "個体と Engine（2 件以上。Hyper Fast を 1 つ以上含む）", "options": "対局計画", "limits": "共通の対局上限", "opening": "開始局面" },
  "戻り値": { "run": "対局ログと trajectories" },
  "エラー": { "std::invalid_argument": "個体が 2 件未満・Engine が空" }
}
*/
[[nodiscard]] LeagueRun run_hyper_fast_data_generation_league(const std::vector<LeagueEntrant>& entrants,
                                                              const league::SchedulerOptions& options,
                                                              const runtime::MatchLimits& limits,
                                                              const Position& opening);

/*
{
  "責務": { "make_trajectory_dataset_metadata": "candidate trajectory 群から dataset registry 用の出自（DatasetMetadata）を作る（#503）" },
  "処理": [
    "trajectory が 1 件以上あり、全件の engine・config_hash・C core version が同じことを確かめる",
    "source_type を self_play、生成元を hyper_fast と C core version にする",
    "対戦相手は League の組ごとに異なるため空にし、派生元を持たない root dataset（generation 0）にする",
    "search_config_hash は config_hash の sha256: 接頭辞を除いた 64 桁 hex にする（#503）",
    "学習を行わない dataset のため、training_config_hash は空にする",
    "validate_metadata で検証してから返す"
  ],
  "引数": {
    "trajectories": "判断ごとの記録",
    "dataset_id": "dataset の安定 ID",
    "created_at": "UTC の作成日時（YYYY-MM-DDTHH:MM:SSZ）",
    "license": "利用条件",
    "role": "用途（training・validation・benchmark・league_eval）"
  },
  "戻り値": { "metadata": "検証済みの DatasetMetadata" },
  "エラー": { "std::invalid_argument": "trajectory が空、provenance が混在、config_hash が空、または metadata が不正" },
  "補足": ["接続の仮定: 対戦相手 ID の欄は空。複数の相手を含むため（#503）"]
}
*/
[[nodiscard]] kadoka::dataset::DatasetMetadata
make_trajectory_dataset_metadata(const std::vector<DecisionTrajectory>& trajectories, const std::string& dataset_id,
                                 const std::string& created_at, const std::string& license,
                                 kadoka::dataset::DatasetRole role);

/*
{
  "責務": { "register_trajectory_dataset": "candidate trajectory 群の出自を dataset registry へ登録する（#503）" },
  "処理": [
    "make_trajectory_dataset_metadata で出自を作る",
    "registry.add で登録する。同じ dataset_id が既にあれば何もしない"
  ],
  "引数": {
    "registry": "登録先の dataset registry",
    "trajectories": "判断ごとの記録",
    "dataset_id": "dataset の安定 ID",
    "created_at": "UTC の作成日時（YYYY-MM-DDTHH:MM:SSZ）",
    "license": "利用条件",
    "role": "用途"
  },
  "戻り値": { "added": "新規登録なら true、同じ ID が既にあれば false" },
  "エラー": { "std::invalid_argument": "make_trajectory_dataset_metadata と同じ条件、または registry が拒否した値" },
  "補足": ["接続の仮定: trajectory 本体（JSON 行）のファイル書き出しは呼び出し側が行う。本関数は出自の record だけを登録する（#503）"]
}
*/
[[nodiscard]] bool register_trajectory_dataset(kadoka::dataset::DatasetRegistry& registry,
                                               const std::vector<DecisionTrajectory>& trajectories,
                                               const std::string& dataset_id, const std::string& created_at,
                                               const std::string& license, kadoka::dataset::DatasetRole role);

/*
{
  "責務": { "write_trajectory_jsonl": "candidate trajectory の本体を 1 判断 1 行の JSON Lines ファイルへ書き出す（#503）" },
  "処理": [
    "親ディレクトリが無ければ作る",
    "同じ場所の .tmp へ全件を書き、成功してから本来の名前へ置き換える（途中の失敗で壊れたファイルを残さない）"
  ],
  "引数": { "path": "出力先", "trajectories": "判断ごとの記録（1 件以上）" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "trajectories が空", "std::runtime_error": "書き込みに失敗した" }
}
*/
void write_trajectory_jsonl(const std::filesystem::path& path, const std::vector<DecisionTrajectory>& trajectories);

/*
{
  "責務": { "DataGenerationOpponents": "data-generation League の標準の相手と、その Engine の所有者を保持する" },
  "フィールド": {
    "engines": "相手の Engine（entrants が指す実体を所有する）",
    "entrants": "個体と Engine の組"
  },
  "補足": ["entrants は engines が生きている間だけ有効"]
}
*/
struct DataGenerationOpponents {
    std::vector<std::unique_ptr<Engine>> engines;
    std::vector<LeagueEntrant> entrants;
};

/*
{
  "責務": { "make_data_generation_opponents": "data-generation League の標準の相手の組を作る（#503）" },
  "処理": [
    "過去の Hyper Fast checkpoint: プリセット 0 の scan のみと、プリセット 0 の固定 work",
    "Pure AI: pure_best_first_search",
    "specialist: ダイナミックマシン（盤面変化量を最大化する方針）",
    "呼び出し側は、学習中の Hyper Fast を entrants の先頭などへ足して run_hyper_fast_data_generation_league へ渡す"
  ],
  "引数": { "work_units": "旧 checkpoint の固定 work unit（1 以上）" },
  "戻り値": { "opponents": "相手の Engine と個体" },
  "エラー": { "std::invalid_argument": "work_units が 0" },
  "補足": [
    "RandomAvoid family は #207 が未実装のため含めない（#207）",
    "評価関数型は #206 の Engine が無いため含めない（#206）。どちらも実装後に entrants へ足すだけで接続できる"
  ]
}
*/
[[nodiscard]] DataGenerationOpponents make_data_generation_opponents(std::uint64_t work_units = 256);

} // namespace kadoka::shogi::hyper_fast
