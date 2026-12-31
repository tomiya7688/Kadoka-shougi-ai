#pragma once

#include "kadoka/best/champion_gate.hpp"
#include "kadoka/diffusearch/denoise.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace kadoka::shogi::diffusearch {

/*
{
  "責務": { "AblationRow": "ablation の 1 条件と評価結果を保持する" },
  "フィールド": { "name": "条件名", "config": "推論の設定", "metrics": "保留系列の指標" }
}
*/
struct AblationRow {
    std::string name;
    InferenceConfig config{};
    EvalMetrics metrics{};
};

/*
{
  "責務": { "run_ablation_sweep": "推論 step 数と、整合性の拡張・未来遮断の条件を同じモデルと系列で評価する" },
  "処理": ["passes ごとに、純粋版・未来遮断・シャッフル・制約付き denoise・replay 修正・再順位付け（sample 3）を評価する"],
  "引数": { "model": "モデル", "records": "系列", "indices": "評価する添字", "passes": "比べる順伝播回数", "seed": "推論の seed" },
  "戻り値": { "rows": "条件ごとの結果。horizon の比較はモデルを分けてこの関数を呼ぶ" },
  "エラー": { "std::invalid_argument": "passes に 0 がある、または系列が配置と合わない" }
}
*/
[[nodiscard]] std::vector<AblationRow> run_ablation_sweep(const DiffusionModel& model,
                                                          std::span<const SequenceRecord> records,
                                                          std::span<const std::size_t> indices,
                                                          std::span<const std::uint32_t> passes, std::uint64_t seed);

/*
{
  "責務": { "SelfPlayOptions": "自己対局の棋譜生成の設定を保持する" },
  "フィールド": { "games": "局数", "max_plies": "1 局の最大手数", "opening_random_plies": "記録しない開始のランダム手数（多様性）", "seed": "乱数の seed" },
  "補足": ["既定値は暫定（#444）"]
}
*/
struct SelfPlayOptions {
    std::uint32_t games{4};
    std::uint32_t max_plies{64};
    std::uint32_t opening_random_plies{4};
    std::uint64_t seed{1};
};

/*
{
  "責務": { "generate_self_play_records": "現在のモデル同士の自己対局から、実際に指した続きを未来系列にした学習系列を作る" },
  "処理": ["現在手の分布から seed 付きで抽選して指す", "価値は終局した勝敗だけを ±2000 にし、それ以外は 0 にする（暫定、#444）"],
  "引数": { "model": "モデル", "inference": "推論の設定", "options": "生成の設定" },
  "戻り値": { "records": "出典 SelfPlay・synthetic true の系列。同じ入力なら同じ結果" }
}
*/
[[nodiscard]] std::vector<SequenceRecord> generate_self_play_records(const DiffusionModel& model,
                                                                     const InferenceConfig& inference,
                                                                     const SelfPlayOptions& options);

/*
{
  "責務": { "ChampionRunOptions": "自己対局 fine-tuning と Champion 判定 1 世代の設定を保持する" },
  "フィールド": {
    "self_play": "自己対局の設定", "train": "fine-tuning の設定", "inference": "推論の設定",
    "evaluation_openings": "評価する開始局面数（先後を入れ替えて各 2 局）", "evaluation_max_plies": "評価対局の最大手数",
    "thresholds": "昇格の閾値（pilot 後に固定する、#444）", "policy": "昇格の条件の組み合わせ"
  }
}
*/
struct ChampionRunOptions {
    SelfPlayOptions self_play{};
    TrainConfig train{};
    InferenceConfig inference{};
    std::uint32_t evaluation_openings{4};
    std::uint32_t evaluation_max_plies{128};
    best::GateThresholds thresholds{};
    best::GatePolicy policy{};
};

/*
{
  "責務": { "ChampionRunResult": "1 世代の結果を保持する" },
  "フィールド": {
    "candidate": "fine-tuning 後のモデル", "gate": "昇格ゲートの評価", "promoted": "昇格と判定されたか",
    "self_play_records": "学習に使った自己対局の系列数", "games": "評価対局数", "candidate_illegal": "候補の不正出力数"
  }
}
*/
struct ChampionRunResult {
    DiffusionModel candidate;
    best::GateEvaluation gate{};
    bool promoted{false};
    std::size_t self_play_records{0};
    std::size_t games{0};
    std::uint32_t candidate_illegal{0};
};

/*
{
  "責務": { "run_champion_generation": "自己対局で Champion を fine-tuning し、独立対局と昇格ゲートで判定する" },
  "処理": [
    "Champion の自己対局系列と base の系列を合わせて、Champion の複製を学習する",
    "開始局面ごとに先後を入れ替えて対局し、結果を champion_gate へ渡す。Champion 自体は変更しない",
    "rating は両者 1500 の固定値とする（rating store との接続は呼び出し側）"
  ],
  "引数": { "champion": "現在の Champion", "base_records": "合わせて学習する系列（空でよい）", "options": "設定" },
  "戻り値": { "result": "候補モデルと判定。候補の ID は末尾に _candidate を付ける。重みが Champion と同じなら昇格しない" },
  "エラー": { "std::invalid_argument": "evaluation_openings が 0、または学習する系列が無い" }
}
*/
[[nodiscard]] ChampionRunResult run_champion_generation(const DiffusionModel& champion,
                                                        std::span<const SequenceRecord> base_records,
                                                        const ChampionRunOptions& options);

/*
{
  "責務": { "PolicyFeatures": "他の AI（賢者メリースライム #443）へ任意提供する、現在手の方策と未来予測の特徴を保持する" },
  "フィールド": {
    "model_fingerprint": "出典のモデル指紋", "moves": "合法手", "probabilities": "合法手ごとの確率", "predicted_future": "予想した未来の着手（仮説、#444）",
    "replay_legal_prefix": "予想のうち合法だった手数", "root_entropy": "方策のエントロピー（nat）"
  },
  "補足": ["受け取る側の接続と還元の検証は #443"]
}
*/
struct PolicyFeatures {
    std::string model_fingerprint;
    std::vector<Move> moves;
    std::vector<double> probabilities;
    std::vector<Move> predicted_future;
    std::size_t replay_legal_prefix{0};
    double root_entropy{0.0};
};

/*
{
  "責務": { "export_policy_features": "局面の方策と未来予測の特徴を作る（#443 へ渡す口）" },
  "引数": { "model": "モデル", "history": "末尾が対象局面の履歴", "inference": "推論の設定" },
  "戻り値": { "features": "特徴。終局局面では moves が空" },
  "エラー": { "std::invalid_argument": "history が空、または推論の設定が不正" }
}
*/
[[nodiscard]] PolicyFeatures export_policy_features(const DiffusionModel& model, std::span<const Position> history,
                                                    const InferenceConfig& inference);

} // namespace kadoka::shogi::diffusearch
