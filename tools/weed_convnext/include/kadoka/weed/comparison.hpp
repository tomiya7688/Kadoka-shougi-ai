#pragma once

#include "kadoka/weed/board_convnext.hpp"
#include "kadoka/weed/player.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::weed {

/*
{
  "責務": {"MatchSide": "対局の片側（モデル・段階・予算）を保持する"},
  "処理": ["1: 構成を格納する"],
  "引数": {},
  "戻り値": [],
  "フィールド": {"model": "評価モデル（null は不可）", "mode": "段階", "budget": "1手の予算"}
}
*/
struct MatchSide {
    const PolicyValueModel* model = nullptr;
    PlayMode mode = PlayMode::kRaw;
    SearchBudget budget{};
};

/*
{
  "責務": {"MatchScore": "候補側から見た勝敗数と Elo 差を保持する"},
  "処理": ["1: 集計を格納する"],
  "引数": {},
  "戻り値": [],
  "フィールド": {
    "wins": "候補の勝ち",
    "draws": "引き分け（千日手と最大手数を含む）",
    "losses": "候補の負け",
    "elo_delta": "候補 - 相手の Elo 差。全勝・全敗・0局では定まらないので無し"
  }
}
*/
struct MatchScore {
    uint32_t wins = 0;
    uint32_t draws = 0;
    uint32_t losses = 0;
    std::optional<double> elo_delta;
};

/*
{
  "責務": {"elo_from_score": "勝敗数から Elo 差を求める"},
  "処理": ["1: 得点率 s を求める", "2: -400 * log10(1/s - 1) を返す"],
  "引数": {"wins": "勝ち", "draws": "引き分け", "losses": "負け"},
  "戻り値": "Elo 差。s が 0 か 1、または対局が無ければ無し"
}
*/
std::optional<double> elo_from_score(uint32_t wins, uint32_t draws, uint32_t losses);

/*
{
  "責務": {"run_paired_match": "各開始局面を先後を入れ替えて2局ずつ対局し、候補側の成績を返す（固定時間の比較の実行部）"},
  "処理": [
    "1: 開始局面ごとに候補が先手と後手の2局を指す",
    "2: 合法手なし・千日手・最大手数で終える"
  ],
  "引数": {
    "candidate": "候補（Weed）",
    "opponent": "相手（泉は #397 の接続後に渡す）",
    "openings_sfen": "開始局面の SFEN",
    "max_plies": "1局の手数の上限（超えたら引き分け）"
  },
  "戻り値": "成績",
  "エラー": "model が null なら std::invalid_argument"
}
*/
MatchScore run_paired_match(const MatchSide& candidate, const MatchSide& opponent,
                            std::span<const std::string> openings_sfen, uint32_t max_plies);

/*
{
  "責務": {"LatencyReport": "batch 1 の推論の実測を保持する"},
  "処理": ["1: 測定値を格納する"],
  "引数": {},
  "戻り値": [],
  "フィールド": {"median_ms": "1回の時間の中央値", "evals_per_second": "毎秒の推論数（合計時間から）", "iterations": "回数"}
}
*/
struct LatencyReport {
    double median_ms = 0.0;
    double evals_per_second = 0.0;
    uint32_t iterations = 0;
};

/*
{
  "責務": {"measure_latency": "batch 1 の推論時間を CPU で測る。GTX1080 の実測の代わりにはしない"},
  "処理": ["1: 全0の入力で指定回数だけ推論する", "2: 中央値と毎秒の回数を求める"],
  "引数": {
    "model": "推論モデル",
    "iterations": "回数（1 以上）",
    "now_ms": "時刻（ミリ秒）。空なら steady_clock"
  },
  "戻り値": "測定値",
  "エラー": "iterations が 0 なら std::invalid_argument"
}
*/
LatencyReport measure_latency(const BoardConvNeXtModel& model, uint32_t iterations,
                              const std::function<double()>& now_ms = {});

/*
{
  "責務": {"find_channels_for_latency_budget": "目標の遅延に最も近い channels を探す（matched-latency の組の作成）"},
  "処理": [
    "1: 遅延は channels に対して単調増加とみなし、目標以上になる最小の channels を二分探索する",
    "2: その1つ下と比べて目標に近い方を返す"
  ],
  "引数": {
    "base": "基の構成（channels は無視）",
    "target_ms": "目標の遅延（正の値）",
    "measure_ms": "構成の遅延を測る関数",
    "max_channels": "探索の上限（1 以上）"
  },
  "戻り値": "channels",
  "エラー": "引数が不正、または上限でも目標に届かなければ std::invalid_argument"
}
*/
uint32_t find_channels_for_latency_budget(const BoardConvNeXtSpec& base, double target_ms,
                                          const std::function<double(const BoardConvNeXtSpec&)>& measure_ms,
                                          uint32_t max_channels);

/*
{
  "責務": {"crystal_parameter_count": "泉（#397 の CrystalNet）の学習パラメータ数を解析的に求める（matched-param の目標値）"},
  "処理": ["1: stem・残差 block・最後の BN を数える", "2: Policy head と Value head を数える"],
  "引数": {"width": "チャネル数", "depth": "残差 block 数"},
  "戻り値": "パラメータ数",
  "補足": "#397 の model.py は main 未統合のため式を写している。統合後は同じ値かを確認する（#398）"
}
*/
std::size_t crystal_parameter_count(uint32_t width, uint32_t depth);

/*
{
  "責務": {"kernel_ablation_specs": "kernel 3・5・7 だけを変えた構成の組を作る"},
  "処理": ["1: 基の構成を複製して kernel_size を変える"],
  "引数": {"base": "基の構成"},
  "戻り値": "3・5・7 の順の構成"
}
*/
std::vector<BoardConvNeXtSpec> kernel_ablation_specs(const BoardConvNeXtSpec& base);

/*
{
  "責務": {"PureEntry": "1つの Pure/Reference 登録を保持する"},
  "処理": ["1: 登録を格納する"],
  "引数": {},
  "戻り値": [],
  "フィールド": {"id": "機械名", "mode": "着手の段階", "use_grn": "GRN を使うか"}
}
*/
struct PureEntry {
    std::string_view id;
    PlayMode mode;
    bool use_grn;
};

/*
{
  "責務": {"pure_entries": "#398 の Pure/Reference の登録一覧を返す"},
  "処理": ["1: 静的な表を返す"],
  "引数": {},
  "戻り値": "登録の一覧"
}
*/
std::span<const PureEntry> pure_entries();

/*
{
  "責務": {"find_pure_entry": "機械名から登録を探す"},
  "処理": ["1: 一覧を順に比べる"],
  "引数": {"id": "機械名"},
  "戻り値": "登録",
  "エラー": "未登録なら std::invalid_argument"
}
*/
const PureEntry& find_pure_entry(std::string_view id);

/*
{
  "責務": {"DashboardEntry": "Weed Model Dashboard の1モデル分の値を保持する。測っていない値は無しのままにする"},
  "処理": ["1: 表示値を格納する"],
  "引数": {},
  "戻り値": [],
  "フィールド": {
    "name": "モデル名",
    "spec": "構成",
    "latency": "CPU の遅延の実測",
    "vram_mb": "VRAM（GPU 実測後）",
    "raw_elo": "Raw の Elo",
    "integrated_elo": "Integrated の Elo",
    "full_elo": "Full の Elo",
    "crystal_delta": "Weed - Crystal の Elo 差",
    "v1_v2_delta": "GRN ありとなしの Elo 差",
    "kernel_deltas": "kernel ごとの Elo 差",
    "checkpoints": "checkpoint の履歴"
  }
}
*/
struct DashboardEntry {
    std::string name;
    BoardConvNeXtSpec spec{};
    std::optional<LatencyReport> latency;
    std::optional<double> vram_mb;
    std::optional<double> raw_elo;
    std::optional<double> integrated_elo;
    std::optional<double> full_elo;
    std::optional<double> crystal_delta;
    std::optional<double> v1_v2_delta;
    std::vector<std::pair<uint32_t, double>> kernel_deltas;
    std::vector<std::string> checkpoints;
};

/*
{
  "責務": {"dashboard_json": "Dashboard の値を JSON にする（GUI #323 が読む形）"},
  "処理": ["1: 構成・パラメータ数・積和数を書く", "2: 未測定の値は null にする"],
  "引数": {"entry": "1モデル分の値"},
  "戻り値": "1行の JSON 文字列"
}
*/
std::string dashboard_json(const DashboardEntry& entry);

} // namespace kadoka::weed
