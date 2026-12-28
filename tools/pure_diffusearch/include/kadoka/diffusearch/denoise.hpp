#pragma once

#include "kadoka/diffusearch/model.hpp"
#include "kadoka/diffusearch/sequence.hpp"
#include "kadoka/engine.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::shogi::diffusearch {

/*
{
  "責務": { "FutureAblation": "未来情報の寄与を確かめるための遮断の種類を表す" },
  "フィールド": { "None": "遮断なし（本来の動作）", "BlockFuture": "未来トークンをモデルへ見せない（常に MASK）", "ShuffleFuture": "復元済みの未来トークンを同じ種類のスロット間でシャッフルして見せる" }
}
*/
enum class FutureAblation : std::uint8_t { None, BlockFuture, ShuffleFuture };

/*
{
  "責務": { "DecodeOrder": "未来トークンを確定する順を表す" },
  "フィールド": { "Confidence": "確信度の高い順（拡散の双方向復元。基準）", "LeftToRight": "手前のスロットから順（同じ計算量の autoregressive 対照）" }
}
*/
enum class DecodeOrder : std::uint8_t { Confidence, LeftToRight };

/*
{
  "責務": { "FutureConsistency": "未来の復元に Core の整合性を使うかを表す" },
  "フィールド": { "None": "使わない（純粋版）", "ReplayConstrained": "現在手の最有力から Core で再生し、合法な着手と再生盤面だけを確定する（別拡張）" }
}
*/
enum class FutureConsistency : std::uint8_t { None, ReplayConstrained };

/*
{
  "責務": { "SampleSelection": "複数 sample の現在手分布のまとめ方を表す" },
  "フィールド": { "Mean": "単純平均（基準）", "ReplayRerank": "各 sample の未来の合法接頭辞の長さで重み付けする（最良 sample だけを採らない）" }
}
*/
enum class SampleSelection : std::uint8_t { Mean, ReplayRerank };

/*
{
  "責務": { "InferenceConfig": "推論（反復 denoise）の設定を保持する" },
  "フィールド": {
    "passes": "順伝播の回数（1 以上）。1 は未来を一切復元しない 1 手方策。2 以上で未来を段階的に復元して現在手を修正する",
    "samples": "独立に生成する未来の数（1 以上）。2 番目以降はトークンを確率分布からサンプルする",
    "seed": "サンプルとシャッフルの seed", "ablation": "未来情報の遮断", "decode_order": "確定順", "consistency": "整合性の拡張", "sample_selection": "sample のまとめ方"
  },
  "補足": ["既定値は暫定（#444）。追加計算は passes・samples・horizon に配分する"]
}
*/
struct InferenceConfig {
    std::uint32_t passes{4};
    std::uint32_t samples{1};
    std::uint64_t seed{1};
    FutureAblation ablation{FutureAblation::None};
    DecodeOrder decode_order{DecodeOrder::Confidence};
    FutureConsistency consistency{FutureConsistency::None};
    SampleSelection sample_selection{SampleSelection::Mean};
};

/*
{
  "責務": { "PassTrace": "1 回の順伝播の直後の現在手の分布の要約を保持する（途中結果の校正に使う）" },
  "フィールド": { "sample": "何番目の sample か", "pass": "何回目の順伝播か", "committed": "その時点で復元済みの未来トークン数", "root_entropy": "現在手の分布のエントロピー（nat）", "best_index": "現在手の最有力（合法手の添字）", "best_changed": "直前の順伝播から最有力が変わったか" }
}
*/
struct PassTrace {
    std::uint32_t sample{0};
    std::uint32_t pass{0};
    std::size_t committed{0};
    double root_entropy{0.0};
    std::size_t best_index{0};
    bool best_changed{false};
};

/*
{
  "責務": { "DenoiseOutcome": "1 局面の推論結果（現在手の分布・復元した未来・再生診断・停止理由）を保持する" },
  "フィールド": {
    "legal_moves": "根の合法手（Core の列挙順）", "root_probs": "合法手ごとの現在手の確率（合計 1）。合法手の外へは確率を置かない",
    "best_index": "選ぶ合法手の添字。完了した順伝播が無ければ 0（初期の合法 fallback）", "trace": "順伝播ごとの要約",
    "future": "sample 0 が復元した未来系列（完了時のみ。現在手スロットは選んだ手で埋める）", "replay_valid": "future と replay が有効か",
    "replay": "future を Core で再生した診断", "value_cp": "s-asv で復元できた価値（cp）", "passes_done": "完了した順伝播の総数",
    "samples_done": "最後まで完了した sample 数", "stop": "停止理由（completed・cancel・time_limit・node_limit・terminal・no_legal_moves）"
  },
  "補足": ["生成された未来は予想であり証明ではない。現在手の合法性は Core の合法手だけで保証する"]
}
*/
struct DenoiseOutcome {
    std::vector<Move> legal_moves;
    std::vector<double> root_probs;
    std::size_t best_index{0};
    std::vector<PassTrace> trace;
    std::vector<Token> future;
    bool replay_valid{false};
    FutureReplay replay;
    std::optional<std::int32_t> value_cp;
    std::uint32_t passes_done{0};
    std::uint32_t samples_done{0};
    std::string stop;
};

/*
{
  "責務": { "run_denoise": "現在局面を条件に、MASK だけの未来から反復 denoise して現在手の分布を作る" },
  "処理": [
    "根が終局か合法手が無ければ理由だけ返す。合法手は Core の列挙だけを使う",
    "未来系列を全部 MASK にして順伝播し、現在手スロット（a0）の出発・到達・成りの分布から、各合法手の確率を積で作る",
    "現在手スロットは最後まで MASK のまま残し、残りの未来スロットを確信度の高い順に段階的に確定して、もう一度順伝播する（未来情報で現在手を反復修正する）",
    "各順伝播の前に中断旗・時間上限・順伝播回数の上限（node_limit）を確かめる。完了済みの結果は保持され、取り消されない",
    "sample が複数なら、完了した sample の現在手の分布を平均する",
    "sample 0 が完了したら、復元した未来を Core で再生して診断する"
  ],
  "引数": { "model": "モデル", "position": "根局面", "history": "履歴（末尾は position）", "limits": "time_limit は時間上限、node_limit は順伝播の総回数の上限", "config": "推論の設定", "history_tokens": "モデルへ渡す履歴トークン（空なら history から作る）", "cancel": "中断旗" },
  "戻り値": { "outcome": "推論結果" },
  "副作用": { "なし": "引数は変更しない。乱数は呼び出しごとに seed から作り直す（同じ入力と seed と step 数なら同じ結果）" },
  "エラー": { "std::invalid_argument": "履歴が空・末尾が不一致、passes または samples が 0" },
  "補足": ["未来の正解情報は入力に含まれない。推論の入力は現在局面と MASK／自分が復元したトークンだけ"]
}
*/
[[nodiscard]] DenoiseOutcome run_denoise(const DiffusionModel& model, const Position& position,
                                         std::span<const Position> history, const SearchLimits& limits,
                                         const InferenceConfig& config, const std::atomic<bool>& cancel,
                                         std::span<const Token> history_tokens = {});

/*
{
  "責務": { "EvalMetrics": "保留系列での評価指標を保持する" },
  "フィールド": {
    "samples": "評価した局面数", "root_top1": "現在手が正解手と一致した割合", "legal_rate": "選んだ手が Core の合法手だった割合",
    "mean_legal_prefix_ratio": "復元した未来の合法接頭辞の長さ / horizon の平均", "full_replay_rate": "未来がすべて再生できた（終局 TERM を含む）割合",
    "state_mismatch_rate": "生成盤面と再生盤面の不一致トークンの割合（s-aaa は 0）", "p95_latency_us": "1 局面あたりの推論時間の 95 パーセンタイル（マイクロ秒）",
    "mean_entropy": "最終順伝播の現在手の分布のエントロピーの平均"
  }
}
*/
struct EvalMetrics {
    std::size_t samples{0};
    double root_top1{0.0};
    double legal_rate{0.0};
    double mean_legal_prefix_ratio{0.0};
    double full_replay_rate{0.0};
    double state_mismatch_rate{0.0};
    double p95_latency_us{0.0};
    double mean_entropy{0.0};
};

/*
{
  "責務": { "evaluate_records": "系列の現在局面で推論し、現在手の精度・未来の再生整合・遅延を集計する" },
  "処理": ["各系列の 96 トークンを局面へ戻し、履歴なしで run_denoise する", "正解手は record.root_move、未来は再生診断で評価する"],
  "引数": { "model": "モデル", "records": "系列", "indices": "評価する添字", "config": "推論の設定" },
  "戻り値": { "metrics": "集計。indices が空なら全て 0" },
  "エラー": { "std::invalid_argument": "系列がモデルの配置と合わない" }
}
*/
[[nodiscard]] EvalMetrics evaluate_records(const DiffusionModel& model, std::span<const SequenceRecord> records,
                                           std::span<const std::size_t> indices, const InferenceConfig& config);

} // namespace kadoka::shogi::diffusearch
