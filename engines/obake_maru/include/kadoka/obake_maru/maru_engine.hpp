#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/obake_maru/maru_candidate_generator.hpp"
#include "kadoka/obake_maru/maru_config.hpp"
#include "kadoka/obake_maru/maru_local_scorer.hpp"
#include "kadoka/obake_maru/maru_records.hpp"
#include "kadoka/obake_maru/maru_retry_state.hpp"
#include "kadoka/obake_maru/maru_thought_trace.hpp"
#include "kadoka/position.hpp"
#include "kadoka/runtime/ai_backend.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::shogi::obake_maru {

/*
{
  "責務": { "derive_decision_seed": "設定の seed・局面・再試行回数から、1 回の決定に使う seed を導く" },
  "処理": [
    "局面の SFEN を FNV-1a で 64bit の値にする",
    "設定の seed と XOR する",
    "再試行回数を黄金比の定数で足す"
  ],
  "引数": {
    "seed": "設定の seed",
    "position": "決定する局面",
    "retry_index": "同じ局面での拒否済み回数"
  },
  "戻り値": { "seed": "決定に使う seed。同じ入力なら同じ値" }
}
*/
[[nodiscard]] std::uint64_t derive_decision_seed(std::uint64_t seed, const Position& position,
                                                 std::uint32_t retry_index);

/*
{
  "責務": { "MaruEngine": "まるの 1 手の決定を行う Engine。候補生成・Maru Brain の採点・予算管理・拒否記録を組み合わせる" },
  "フィールド": {
    "config_": "版・係数・予算・再試行上限を含む設定",
    "generator_": "不完全な移動知識による候補生成器",
    "scorer_": "Maru Brain（局所評価）",
    "retry_": "同じ局面で Core に拒否された候補の記録",
    "last_trace_": "直前の決定の Thought Trace"
  },
  "補足": [
    "Core の合法手生成は使わない。違法手を提案し得る",
    "時間制限は使わず、step 予算で思考量を決める（再現性のため）",
    "Core の状態は変えない"
  ]
}
*/
class MaruEngine final : public Engine {
  public:
    /*
    {
      "責務": { "MaruEngine": "設定を受け取り、候補生成器と採点器を用意する" },
      "引数": { "config": "まるの設定。検査に通らなければ例外" },
      "エラー": { "std::invalid_argument": "設定が範囲外（validate_maru_config の条件）" }
    }
    */
    explicit MaruEngine(MaruConfig config = {});

    /*
    {
      "責務": { "name": "エンジンの名前を返す" },
      "戻り値": { "name": "obake_maru" }
    }
    */
    [[nodiscard]] std::string name() const override;

    using Engine::search;

    /*
    {
      "責務": { "search": "局面 1 つについて、まるの提案手を決める（違法手を含み得る）" },
      "処理": [
        "拒否済み回数から決定 seed を作る",
        "観測と候補生成の予算を払う",
        "拒否済みの候補を除き、残りを順に採点する",
        "採点の前に Fruit Thought が発火し得る（予算を消費する）",
        "予算が尽きたら、その時点の候補から選ぶ",
        "得点が最も高い候補を提案とし、Thought Trace を残す"
      ],
      "引数": {
        "position": "決定する局面",
        "limits": "time_limit は使わず、node_limit があれば予算の上限にする"
      },
      "戻り値": { "result": "best_move が提案手。候補が無ければ空の Move（Runtime が拒否する）" },
      "副作用": { "last_trace_": "今回の Thought Trace に置き換える" },
      "補足": [
        "Core へ提出するかは呼び出し側（run_ai_turn）が決める",
        "decision_status は complete、partial、no_candidate のいずれか"
      ]
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    /*
    {
      "責務": { "report_rejection": "Core に拒否された提案を、その局面の拒否記録へ加える" },
      "処理": ["局面と指し手を拒否記録へ入れる"],
      "引数": {
        "position": "拒否された時の局面",
        "move": "拒否された提案手"
      },
      "副作用": { "retry_": "拒否記録が 1 件増える" }
    }
    */
    void report_rejection(const Position& position, const Move& move);

    /*
    {
      "責務": { "config": "設定を返す" },
      "戻り値": { "config": "まるの設定への参照" }
    }
    */
    [[nodiscard]] const MaruConfig& config() const noexcept {
        return config_;
    }

    /*
    {
      "責務": { "last_trace": "直前の決定の Thought Trace を返す" },
      "戻り値": { "trace": "直前の Thought Trace への参照。決定前は空の記録" }
    }
    */
    [[nodiscard]] const MaruThoughtTrace& last_trace() const noexcept {
        return last_trace_;
    }

    /*
    {
      "責務": { "retry_state": "拒否記録を返す" },
      "戻り値": { "retry": "拒否記録への参照" }
    }
    */
    [[nodiscard]] const MaruRetryState& retry_state() const noexcept {
        return retry_;
    }

    /*
    {
      "責務": { "reset_retry_state": "拒否記録を全て消す（新しい対局の開始時などに使う）" },
      "副作用": { "retry_": "空になる" }
    }
    */
    void reset_retry_state();

  private:
    MaruConfig config_;
    MaruCandidateGenerator generator_{};
    MaruLocalScorer scorer_;
    MaruRetryState retry_{};
    MaruThoughtTrace last_trace_{};
};

/*
{
  "責務": { "MaruRuntimeBackend": "MaruEngine を Runtime の AIBackend として使えるようにする薄い境界" },
  "フィールド": { "engine_": "提案を作る MaruEngine への参照（寿命は呼び出し側が保証する）" },
  "補足": ["合法性の判定は run_ai_turn（Core）が行う。ここは提案を返すだけ"]
}
*/
class MaruRuntimeBackend final : public runtime::AIBackend {
  public:
    /*
    {
      "責務": { "MaruRuntimeBackend": "MaruEngine への参照を持つ" },
      "引数": { "engine": "提案を作る MaruEngine" }
    }
    */
    explicit MaruRuntimeBackend(MaruEngine& engine) noexcept : engine_(&engine) {}

    /*
    {
      "責務": { "kind": "バックエンドの種類を返す" },
      "戻り値": { "kind": "Native（同一プロセス内のエンジン）" }
    }
    */
    [[nodiscard]] runtime::AIBackendKind kind() const noexcept override {
        return runtime::AIBackendKind::Native;
    }

    /*
    {
      "責務": { "name": "バックエンドの名前を返す" },
      "戻り値": { "name": "MaruEngine の名前" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "decide": "局面について MaruEngine の提案を返す" },
      "処理": ["MaruEngine::search を呼ぶ"],
      "引数": {
        "position": "決定する局面",
        "limits": "探索の制限"
      },
      "戻り値": { "result": "MaruEngine の提案（違法手を含み得る）" }
    }
    */
    [[nodiscard]] SearchResult decide(const Position& position, const SearchLimits& limits) override;

  private:
    MaruEngine* engine_;
};

/*
{
  "責務": { "MaruTurnStatus": "1 手の再試行の結果（適用・上限到達・合法手なし）を表す" },
  "補足": ["上限到達時に負けにするかは共通方針（#84 #85）に従い、ここでは決めない"]
}
*/
enum class MaruTurnStatus : std::uint8_t {
    Applied,
    RetryLimitReached,
    NoLegalMoves,
};

/*
{
  "責務": { "MaruTurnOutcome": "1 手の再試行の全体（結果・次の局面・拒否記録・思考記録）をまとめる" },
  "フィールド": {
    "status": "結果の種類",
    "applied_move": "適用された指し手（適用時のみ）",
    "next_position": "適用後の局面（適用時のみ）",
    "rejected_actions": "Core に拒否された提案の記録。合法手の履歴とは別に扱う",
    "attempts": "提案の回数",
    "trace": "最後の提案の Thought Trace（Core の結果を含む）"
  }
}
*/
struct MaruTurnOutcome {
    MaruTurnStatus status{MaruTurnStatus::RetryLimitReached};
    std::optional<Move> applied_move{};
    std::optional<Position> next_position{};
    std::vector<MaruRejectedActionRecord> rejected_actions{};
    std::uint32_t attempts{0};
    MaruThoughtTrace trace{};
};

/*
{
  "責務": { "run_maru_turn": "まるの提案を Core（run_ai_turn）で検証し、拒否されたら同じ局面で提案し直す" },
  "処理": [
    "上限回数まで、MaruRuntimeBackend 経由で run_ai_turn を呼ぶ",
    "適用されたら、次の局面と Core 提出結果 accepted を返す",
    "拒否されたら、拒否記録を作って MaruEngine の拒否記録へ入れ、提案し直す",
    "合法手がなければ NoLegalMoves を返す",
    "上限に達したら RetryLimitReached を返す"
  ],
  "引数": {
    "engine": "まるの MaruEngine",
    "position": "現在の局面（変更しない）",
    "limits": "探索の制限",
    "game_ref": "対局の参照（拒否記録へ入れる）"
  },
  "戻り値": { "outcome": "結果・次の局面・拒否記録・思考記録" },
  "副作用": {
    "engine": "拒否記録が増える。適用されれば、その局面の拒否記録は以後参照されない",
    "position": "変更しない（canonical state は Core が決める）"
  },
  "エラー": { "std::logic_error": "Runtime が MaruEngine から想定外の状態（投了など）を受け取った場合" }
}
*/
[[nodiscard]] MaruTurnOutcome run_maru_turn(MaruEngine& engine, const Position& position, const SearchLimits& limits,
                                            const std::string& game_ref);

} // namespace kadoka::shogi::obake_maru
