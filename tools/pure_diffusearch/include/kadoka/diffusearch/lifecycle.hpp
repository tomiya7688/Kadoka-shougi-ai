#pragma once

#include "kadoka/best/champion_gate.hpp"
#include "kadoka/diffusearch/diffusearch_engine.hpp"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::shogi::diffusearch {

/*
{
  "責務": { "records_from_game": "1 局の棋譜から、各手番局面の学習系列を作る（観測棋譜・自己対局・他 AI 対局・希少局面の取り込み）" },
  "引数": { "start": "開始局面", "moves": "棋譜の着手", "layout": "未来系列の配置", "meta": "出典・対局 ID（ply と root・future・root_move 以外を使う）" },
  "戻り値": { "records": "手数ぶんの系列。ply は開始局面を 0 とする" },
  "エラー": { "std::invalid_argument": "不合法な着手を含む" }
}
*/
[[nodiscard]] std::vector<SequenceRecord> records_from_game(const Position& start, std::span<const Move> moves,
                                                            const FutureLayout& layout, const SequenceRecord& meta);

/*
{
  "責務": { "CycleConfig": "自己対局からの改善 1 周（生成・学習・昇格判定）の設定を保持する" },
  "フィールド": {
    "self_play_games": "学習用の自己対局数", "gate_openings": "昇格判定の開始局面数（先後を入れ替えて 2 局ずつ指す）",
    "opening_plies": "開始局面を作る無作為な手数", "max_plies": "1 局の最大手数（超えたら引分扱い）", "seed": "開始局面の seed",
    "move_time_limit": "自己対局と判定対局の 1 手の期限（無しは無制限）", "deadline_grace": "期限超過と数えない余裕", "min_score_rate": "昇格に必要な得点率", "train": "候補の学習設定", "inference": "対局の推論設定"
  },
  "補足": ["対局数・得点率の下限は pilot 前の暫定値（#444）"]
}
*/
struct CycleConfig {
    std::uint32_t self_play_games{4};
    std::uint32_t gate_openings{4};
    std::uint32_t opening_plies{4};
    std::uint32_t max_plies{128};
    std::uint64_t seed{1};
    double min_score_rate{0.55};
    // 1 手の期限と超過の許容幅（暫定値、#444）。順伝播の途中では打ち切れないため許容幅を持つ
    std::optional<std::chrono::milliseconds> move_time_limit{std::chrono::milliseconds{10000}};
    std::chrono::milliseconds deadline_grace{1000};
    TrainConfig train{};
    InferenceConfig inference{};
};

/*
{
  "責務": { "CycleResult": "改善 1 周の結果を保持する" },
  "フィールド": { "records": "自己対局から作った系列", "candidate": "学習した候補", "decision": "昇格ゲートの決定", "candidate_deadline_overruns・champion_deadline_overruns": "判定対局で期限を超えた手の数。候補が 1 以上なら昇格しない", "promoted": "候補が昇格したか" }
}
*/
struct CycleResult {
    std::vector<SequenceRecord> records;
    DiffusionModel candidate;
    best::GateDecision decision;
    bool promoted{false};
    std::uint64_t candidate_deadline_overruns{0};
    std::uint64_t champion_deadline_overruns{0};
};

/*
{
  "責務": { "run_self_play_cycle": "現行 Champion の自己対局で系列を作り、候補を学習して対局で昇格を判定する" },
  "処理": [
    "無作為な開始局面から Champion 同士で指し、出典 SelfPlay・架空の印つきの系列にする",
    "Champion の複製を、自己対局と追加系列（教師・希少局面・反撃失敗など）で学習する",
    "候補と Champion を同じ開始局面で先後を入れ替えて対局し、champion_gate で判定する（得点率と不正出力）"
  ],
  "引数": { "champion": "現行モデル（変更しない）", "extra": "追加の学習系列（空可）", "config": "設定" },
  "戻り値": { "result": "系列・候補・決定" },
  "エラー": { "std::invalid_argument": "対局数が 0、学習系列が作れない、または gate の入力が不正" },
  "補足": ["昇格したモデルへの差し替えと保存は呼び出し側が行う"]
}
*/
[[nodiscard]] CycleResult run_self_play_cycle(const DiffusionModel& champion, std::span<const SequenceRecord> extra,
                                              const CycleConfig& config);

/*
{
  "責務": { "SweepConfig": "推論 step・horizon・幅・整合性の ablation の範囲を保持する" },
  "フィールド": { "horizons": "H の候補", "hidden_widths": "隠れ幅の候補", "passes": "順伝播回数の候補", "variant": "系列の構成", "mixing": "混ぜ方", "teacher": "データ生成の設定（layout は上書き）", "train": "学習設定", "history_moves": "モデルが参照する直前の手数", "legality_weight": "整合性 loss の条件で使う重み", "holdout_percent": "保留の割合" },
  "補足": ["既定の範囲は暫定（#444）"]
}
*/
struct SweepConfig {
    std::vector<std::uint32_t> horizons{2, 4};
    std::vector<std::uint32_t> hidden_widths{16};
    std::vector<std::uint32_t> passes{1, 4};
    SequenceVariant variant{SequenceVariant::StateAction};
    MixingKind mixing{MixingKind::Mean};
    TeacherDatasetOptions teacher{};
    TrainConfig train{};
    unsigned holdout_percent{20};
    std::uint32_t history_moves{0};
    // 整合性 loss の比較条件の重み（暫定値、#444）。0 なら比較しない
    float legality_weight{1.0F};
};

/*
{
  "責務": { "SweepRow": "ablation の 1 条件と指標を保持する" },
  "フィールド": { "horizon": "H", "hidden": "幅", "passes": "順伝播回数", "arm": "条件名", "metrics": "保留系列の指標" }
}
*/
struct SweepRow {
    std::uint32_t horizon{0};
    std::uint32_t hidden{0};
    std::uint32_t passes{0};
    std::string arm;
    EvalMetrics metrics;
};

/*
{
  "責務": { "run_ablation_sweep": "H と幅ごとに学習し、順伝播回数と条件（基準・未来遮断・シャッフル・autoregressive・整合性制約・再順位付け）を同じ保留系列で比べる" },
  "引数": { "teacher": "教師", "config": "範囲" },
  "戻り値": { "rows": "条件ごとの指標" },
  "エラー": { "std::invalid_argument": "候補が空、または保留が空" }
}
*/
[[nodiscard]] std::vector<SweepRow> run_ablation_sweep(const MoveTeacher& teacher, const SweepConfig& config);

/*
{
  "責務": { "format_sweep": "ablation の結果をタブ区切りの表にする" },
  "引数": { "rows": "結果" },
  "戻り値": { "text": "見出し行つきの TSV" }
}
*/
[[nodiscard]] std::string format_sweep(std::span<const SweepRow> rows);

/*
{
  "責務": { "save_model_package": "モデルを AI Package のディレクトリへ保存する" },
  "処理": ["model.kdsm（重み）、fingerprint.txt（指紋）、permissions.json（権限なし・CPU 1・RAM の宣言）を書く"],
  "引数": { "directory": "保存先（無ければ作る）", "model": "モデル" },
  "副作用": { "directory": "3 ファイルを書く" },
  "エラー": { "std::runtime_error": "書き込めない" }
}
*/
void save_model_package(const std::filesystem::path& directory, const DiffusionModel& model);

/*
{
  "責務": { "load_model_package": "AI Package のディレクトリからモデルを読み、指紋を照合する" },
  "引数": { "directory": "パッケージ" },
  "戻り値": { "model": "モデル" },
  "エラー": { "std::runtime_error": "読めない、または指紋が一致しない", "std::invalid_argument": "重みの形式が不正" }
}
*/
[[nodiscard]] DiffusionModel load_model_package(const std::filesystem::path& directory);

/*
{
  "責務": { "FutureFeatures": "他の AI へ任意で渡す、現在手の分布と予測した未来（検証済みの合法接頭辞）を保持する" },
  "フィールド": { "moves": "根の合法手", "policy": "合法手ごとの確率", "predicted_line": "Core で再生できた予想手順", "complete": "予想が最後まで合法だったか" },
  "補足": ["賢者メリースライム側への接続は未接続（#443）"]
}
*/
struct FutureFeatures {
    std::vector<Move> moves;
    std::vector<double> policy;
    std::vector<Move> predicted_line;
    bool complete{false};
};

/*
{
  "責務": { "export_future_features": "推論結果から、不合法な部分を含まない特徴を取り出す" },
  "引数": { "outcome": "推論結果" },
  "戻り値": { "features": "特徴。再生診断が無ければ予想手順は空" }
}
*/
[[nodiscard]] FutureFeatures export_future_features(const DenoiseOutcome& outcome);

} // namespace kadoka::shogi::diffusearch
