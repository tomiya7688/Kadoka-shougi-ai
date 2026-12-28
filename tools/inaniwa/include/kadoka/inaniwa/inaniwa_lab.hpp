#pragma once

/*
{
  "責務": { "inaniwa_lab": "稲庭戦法（#347）の研究ループ（作物状態の判定・指標集計・最適化・exploiter 個体群・修復・比較評価・歴史データ・出力）を純粋関数で提供する" },
  "依存": ["kadoka/inaniwa/inaniwa.hpp", "標準ライブラリ"],
  "補足": ["実対局の実行は呼び出し側の関数として受け取る。#323 GUI と #16 の接続は含まず、渡すデータだけを作る"]
}
*/

#include "kadoka/inaniwa/inaniwa.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::inaniwa {

/*
{
  "責務": { "CropSignals": "作物状態の判定に使う観測値を表す" },
  "フィールド": {
    "affinity": "稲庭領域の適合度（0〜1）", "opening": "陣形を形成中の序盤か", "breach": "自陣に侵入口があるか",
    "under_forcing_attack": "強制的な攻撃を受けているか", "attack_fizzled": "相手の攻めが不発か",
    "counterattack": "反撃が発火したか", "exiting": "離脱を決めたか", "exited": "離脱して稲庭形を離れた後か",
    "opponent_break_scarcity": "相手の打開手段の少なさ（0〜1）", "waiting_reserve": "待機手の余力"
  }
}
*/
struct CropSignals {
    double affinity = 0.0;
    bool opening = false;
    bool breach = false;
    bool under_forcing_attack = false;
    bool attack_fizzled = false;
    bool counterattack = false;
    bool exiting = false;
    bool exited = false;
    double opponent_break_scarcity = 0.0;
    int waiting_reserve = 0;
};

/*
{
  "責務": { "classify_crop_state": "観測値を作物状態へ分類する" },
  "処理": ["離脱後、離脱、反撃、強制攻撃、侵入口、攻めの不発、領域外、形成中、打開手段の乏しさ、待機、平地の順に最初の一致を返す"],
  "引数": { "signals": "観測値", "preference": "領域の閾値" },
  "戻り値": "CropState"
}
*/
[[nodiscard]] CropState classify_crop_state(const CropSignals& signals, const InaniwaPreference& preference);

/*
{
  "責務": { "WaitingCycleEffects": "待機の1循環の影響を表す。各値は 0〜1" },
  "フィールド": {
    "repetition_risk": "反復の危険", "structure_degradation": "陣形の劣化", "opponent_improvement": "相手の改善",
    "clock_cost": "時計の消費", "information_gain": "得られた情報"
  }
}
*/
struct WaitingCycleEffects {
    double repetition_risk = 0.0;
    double structure_degradation = 0.0;
    double opponent_improvement = 0.0;
    double clock_cost = 0.0;
    double information_gain = 0.0;
};

/*
{
  "責務": { "waiting_cycle_value": "待機の1循環の正味の価値を返す" },
  "処理": ["情報の利得から4つの費用の和を引く。重みは全て 1（#347 の初期値）"],
  "引数": { "effects": "循環の影響" },
  "戻り値": "-4〜1 の値",
  "エラー": "範囲外は invalid_argument"
}
*/
[[nodiscard]] double waiting_cycle_value(const WaitingCycleEffects& effects);

/*
{
  "責務": { "PlyRecord": "稲庭側から見た1手分の観測を表す。#323 の表示と指標集計の入力" },
  "フィールド": {
    "ply": "手数", "by_inaniwa": "稲庭側の手か", "affinity": "適合度", "pawn_line_preservation": "歩の線の維持度",
    "waiting_reserve": "待機手の余力", "break_responsibility": "打開責任", "forced_commitment": "相手の譲歩量",
    "opponent_overextension": "相手の過伸び", "irreversible": "不可逆な打開手（歩の前進・駒取り・成り）か",
    "repeated": "既出局面の再現か", "counterattack": "反撃の発火", "exited": "離脱の判断", "exit_correct": "離脱判断の事後評価（未評価は空）"
  }
}
*/
struct PlyRecord {
    int ply = 0;
    bool by_inaniwa = true;
    double affinity = 0.0;
    double pawn_line_preservation = 0.0;
    int waiting_reserve = 0;
    double break_responsibility = 0.0;
    double forced_commitment = 0.0;
    double opponent_overextension = 0.0;
    bool irreversible = false;
    bool repeated = false;
    bool counterattack = false;
    bool exited = false;
    std::optional<bool> exit_correct{};
};

/*
{
  "責務": { "MatchRecord": "稲庭側から見た1局の記録を表す" },
  "フィールド": {
    "opponent": "相手の系統名", "inaniwa_is_black": "稲庭側が先手か", "seed": "対局の seed", "control": "時間制御",
    "outcome": "稲庭側の結果", "won_by_clock": "時計による勝ちか", "was_losing": "途中で敗勢になったか", "plies": "観測の列"
  }
}
*/
struct MatchRecord {
    std::string opponent;
    bool inaniwa_is_black = true;
    std::uint64_t seed = 0;
    TimeControl control = TimeControl::Infinite;
    GameOutcome outcome = GameOutcome::Draw;
    bool won_by_clock = false;
    bool was_losing = false;
    std::vector<PlyRecord> plies;
};

/*
{
  "責務": { "MatchMetrics": "Issue #347 の Metrics を対局の集まりから集計した値を表す。計算できない項は空" },
  "フィールド": {
    "games": "局数", "mean_affinity": "適合度の平均", "mean_pawn_line": "歩の線の平均",
    "low_structure_share": "稲庭領域にいた手の割合", "mean_waiting_reserve": "待機手の余力の平均",
    "mean_break_responsibility": "打開責任の平均", "mean_forced_commitment": "相手の譲歩量の平均",
    "mean_overextension": "相手の過伸びの平均", "inaniwa_broke_first": "最初の不可逆手が稲庭側だった割合",
    "mean_counterattack_ply": "最初の反撃の手数の平均", "exit_correctness": "離脱判断の正しさ",
    "repetition_rate": "既出局面の割合", "loss_to_draw": "敗勢から引き分けにした割合", "win_rate": "勝率",
    "clock_wins": "時計勝ちの数", "clockless_wins": "時計以外の勝ちの数", "survival_rate": "負けなかった割合",
    "time_controls": "時間制御別の集計", "time_control_sensitivity": "時間制御別勝率の最大と最小の差"
  }
}
*/
struct MatchMetrics {
    int games = 0;
    std::optional<double> mean_affinity, mean_pawn_line, low_structure_share, mean_waiting_reserve,
        mean_break_responsibility, mean_forced_commitment, mean_overextension, inaniwa_broke_first,
        mean_counterattack_ply, exit_correctness, repetition_rate, loss_to_draw, win_rate, survival_rate,
        time_control_sensitivity;
    int clock_wins = 0;
    int clockless_wins = 0;
    TimeControlMatrix time_controls{};
};

/*
{
  "責務": { "aggregate_metrics": "対局記録から指標を集計する" },
  "引数": { "matches": "対局記録", "preference": "領域の閾値" },
  "戻り値": "MatchMetrics"
}
*/
[[nodiscard]] MatchMetrics aggregate_metrics(std::span<const MatchRecord> matches, const InaniwaPreference& preference);

/*
{
  "責務": { "BenchmarkKind": "比較の種類（制約内・歴史版比・汎用AI比・現代AI相手）を区別する" }
}
*/
enum class BenchmarkKind {
    Constrained,
    Historical,
    General,
    AntiAi,
};

/*
{
  "責務": { "BenchmarkResult": "比較の結果を表す" },
  "フィールド": {
    "kind": "比較の種類", "pairs": "先後ペアの数", "score": "候補の得点率（引き分け 0.5）",
    "elo_difference": "得点率からの Elo 差。0 と 1 は空",
    "superior": "全ペアの平均得点が 0.5 を超え、符号検定で有意なら true"
  }
}
*/
struct BenchmarkResult {
    BenchmarkKind kind = BenchmarkKind::Constrained;
    int pairs = 0;
    double score = 0.0;
    std::optional<double> elo_difference{};
    bool superior = false;
};

/*
{
  "責務": { "run_benchmark": "同一 seed の先後ペアで候補の得点を比べる" },
  "処理": ["対局記録を (seed, opponent) で組にし、先後が揃わない組があれば拒否する", "勝ち越し組数の片側符号検定（5%）で優位を判定する"],
  "引数": { "kind": "比較の種類", "matches": "候補側から見た対局記録" },
  "戻り値": "BenchmarkResult",
  "エラー": "空、または先後が揃わない場合は invalid_argument"
}
*/
[[nodiscard]] BenchmarkResult run_benchmark(BenchmarkKind kind, std::span<const MatchRecord> matches);

/*
{
  "責務": { "Genome": "最適化で変える項を表す。低い陣形・待機・打開責任という同一性は変えない" },
  "フィールド": {
    "preference": "適合度の重みと閾値", "counterattack": "反撃の条件", "exit": "離脱の条件",
    "structure_weight": "着手選択で適合度に掛ける重み", "break_weight": "打開責任に掛ける重み"
  }
}
*/
struct Genome {
    InaniwaPreference preference{};
    CounterattackPreference counterattack{};
    ExitPreference exit{};
    double structure_weight = 1.0; // #347 初期値
    double break_weight = 0.5;     // #347 初期値
};

/*
{
  "責務": { "keeps_identity": "候補が稲庭の同一性を保つかを返す" },
  "処理": ["歩の線・低さ・待機の重みが正で、適合度と打開責任の重みが正かつ閾値が 0.5 以上なら true"],
  "引数": { "genome": "候補" },
  "戻り値": "保てば true"
}
*/
[[nodiscard]] bool keeps_identity(const Genome& genome);

/*
{
  "責務": { "OptimizeRequest": "最適化の条件を表す" },
  "フィールド": {
    "seed": "乱数の seed", "budget": "評価する候補の上限（初期候補を除く）",
    "evaluate": "候補の得点を返す関数（対局実行は呼び出し側）", "is_cancelled": "取消の確認"
  }
}
*/
struct OptimizeRequest {
    std::uint64_t seed = 0;
    int budget = 0;
    std::function<double(const Genome&)> evaluate{};
    std::function<bool()> is_cancelled{};
};

/*
{
  "責務": { "OptimizeResult": "最適化の結果を表す" },
  "フィールド": { "best": "最良の候補", "score": "その得点", "evaluated": "評価数", "cancelled": "取消で止まったか" }
}
*/
struct OptimizeResult {
    Genome best{};
    double score = 0.0;
    int evaluated = 0;
    bool cancelled = false;
};

/*
{
  "責務": { "optimize_genome": "同一性を保つ範囲で1項ずつ変異させる山登りで最適化する" },
  "処理": ["seed から変異を作り、厳密に得点が高い時だけ置き換える（同点は現状維持）"],
  "引数": { "start": "初期候補", "request": "条件" },
  "戻り値": "OptimizeResult",
  "エラー": "evaluate 未設定、負の予算、同一性の無い初期候補は invalid_argument"
}
*/
[[nodiscard]] OptimizeResult optimize_genome(const Genome& start, const OptimizeRequest& request);

/*
{
  "責務": { "seed_exploiters": "攻め方ごとに1体の初期個体群を作る（由来は AI-generated）" },
  "戻り値": "11 体の一覧"
}
*/
[[nodiscard]] std::vector<ExploiterSpec> seed_exploiters();

/*
{
  "責務": { "evolve_exploiters": "稲庭を崩した率の高い個体を残し、残りを上位の攻め方の複製で入れ替える" },
  "処理": ["率の降順（同点は元の順）で上位半分（切り上げ）を残し、下位を上位の順に複製して識別子に世代を付ける"],
  "引数": { "population": "個体群", "break_rates": "各個体の崩し率（0〜1）", "generation": "世代番号" },
  "戻り値": "同じ大きさの新しい個体群",
  "エラー": "長さの不一致や範囲外は invalid_argument"
}
*/
[[nodiscard]] std::vector<ExploiterSpec> evolve_exploiters(std::span<const ExploiterSpec> population,
                                                           std::span<const double> break_rates, int generation);

/*
{
  "責務": { "repair_genome": "失敗の種類に対応する1項を直した分岐を作る" },
  "引数": { "genome": "元の候補", "failure": "失敗の種類" },
  "戻り値": "修復した候補（同一性は保つ）"
}
*/
[[nodiscard]] Genome repair_genome(const Genome& genome, FailureKind failure);

/*
{
  "責務": { "RepairReport": "修復ループの結果を表す" },
  "フィールド": {
    "genome": "最終の候補", "rounds": "実行した回数", "repaired": "直した失敗の列",
    "clean": "全 exploiter に崩されなかったか"
  }
}
*/
struct RepairReport {
    Genome genome{};
    int rounds = 0;
    std::vector<FailureKind> repaired;
    bool clean = false;
};

/*
{
  "責務": { "run_repair_loop": "exploiter で試し、失敗を分類し、分岐を直して再試験する" },
  "引数": {
    "start": "初期候補", "population": "exploiter",
    "probe": "候補と exploiter の対局で観測した失敗の兆候を返す関数（呼び出し側）", "max_rounds": "回数の上限"
  },
  "戻り値": "RepairReport",
  "エラー": "probe 未設定や不正な個体群は invalid_argument"
}
*/
[[nodiscard]] RepairReport
run_repair_loop(const Genome& start, std::span<const ExploiterSpec> population,
                const std::function<FailureSignals(const Genome&, const ExploiterSpec&)>& probe, int max_rounds);

/*
{
  "責務": { "historical_lineage": "Issue #347 の公開参照に基づく歴史系譜の件を返す" },
  "処理": ["原典を照合していないため由来は reconstructed とし、根拠に参照元を書く"],
  "戻り値": "HistoricalEntry の一覧"
}
*/
[[nodiscard]] std::vector<HistoricalEntry> historical_lineage();

/*
{
  "責務": { "serialize_dataset": "歴史データを1行1件の TSV（id, bucket, provenance, source）にする" },
  "引数": { "entries": "件" },
  "戻り値": "TSV",
  "エラー": "不正な件、重複 id、タブや改行を含む値は invalid_argument"
}
*/
[[nodiscard]] std::string serialize_dataset(std::span<const HistoricalEntry> entries);

/*
{
  "責務": { "parse_dataset": "serialize_dataset の TSV を読み戻す" },
  "引数": { "text": "TSV" },
  "戻り値": "件の一覧",
  "エラー": "列の不足や未知の名前は invalid_argument"
}
*/
[[nodiscard]] std::vector<HistoricalEntry> parse_dataset(std::string_view text);

/*
{
  "責務": { "visualization_json": "#323 の詳細表示に渡す1局分の JSON を作る（GUI への接続はしない）" },
  "引数": { "match": "対局記録", "preference": "領域の閾値" },
  "戻り値": "JSON 文字列"
}
*/
[[nodiscard]] std::string visualization_json(const MatchRecord& match, const InaniwaPreference& preference);

/*
{
  "責務": { "StressScenario": "#16 に渡す負荷試験の1件を表す" },
  "フィールド": { "name": "役割名", "attack": "対応する攻め方", "control": "時間制御", "max_plies": "手数の上限" }
}
*/
struct StressScenario {
    std::string name;
    ExploiterAttack attack = ExploiterAttack::CentralBuildup;
    TimeControl control = TimeControl::Infinite;
    int max_plies = 0;
};

/*
{
  "責務": { "stress_scenarios": "#347 の Merry Slime の5役割の試験条件を返す（#16 への接続はしない）" },
  "戻り値": "5件"
}
*/
[[nodiscard]] std::vector<StressScenario> stress_scenarios();

} // namespace kadoka::inaniwa
