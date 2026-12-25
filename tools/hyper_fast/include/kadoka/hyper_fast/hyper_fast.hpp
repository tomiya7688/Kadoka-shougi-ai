#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/hyper_fast/hyper_fast_core.h"
#include "kadoka/opening/opening_provider.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::shogi::hyper_fast {

// Registry 上の識別子。Issue #503 の ai_id として固定する。
inline constexpr std::string_view kHyperFastRegistryId = "hyper_fast";
// candidate trajectory のスキーマ版。項目を変えたら上げる。
inline constexpr int kTrajectorySchemaVersion = 1;
// 1 手の hard deadline（持ち時間要件の 1 手 10 秒）。この時間を超えて探索しない。
inline constexpr std::int64_t kHardDeadlineMs = 10000;

/*
{
  "責務": { "HyperFastConfig": "Hyper Fast 個体の予算・プリセット・記録の設定を保持する" },
  "フィールド": {
    "preset_id": "C コアの重みプリセット（0 手書き既定、1 学習済み tiny）",
    "fixed_work_units": "0 より大きければ work unit 数だけで止める決定的モード。時計は hard deadline にだけ使う",
    "default_time_ms": "時間も節点も指定されない探索の既定の時間（暫定、#503）",
    "hard_deadline_ms": "どの設定でも超えない 1 手の上限（既定 10000）",
    "scan_only": "true なら cheap scan が終わった時点で止める（emergency 予算）",
    "record_trajectory": "true なら candidate trajectory を記録する（dataset/debug preset のみ）",
    "opening_provider": "定跡の供給源（任意、既定 nullptr で無効。Issue #503）。SFEN を識別子に、合法手のうち信頼度×重みが最大の手を hint として渡す。着手は探索が決める。所有はしない",
    "budget_class": "provenance に書く予算の名前",
    "hardware_profile": "wall-clock 比較時に記録するハードウェアの名前"
  },
  "補足": ["official latency benchmark では record_trajectory を false にして計測 overhead を分ける"]
}
*/
struct HyperFastConfig {
    int preset_id{0};
    std::uint64_t fixed_work_units{0};
    std::int64_t default_time_ms{50};
    std::int64_t hard_deadline_ms{kHardDeadlineMs};
    bool scan_only{false};
    bool record_trajectory{false};
    // 定跡の供給源（任意、nullptr で無効）。所有は呼び出し側が持つ（Issue #503）
    const kadoka::opening::OpeningProvider* opening_provider{nullptr};
    std::string budget_class{"default"};
    std::string hardware_profile{};
};

/*
{
  "責務": { "CandidateTrajectory": "1 回の判断における候補 1 手の変化の記録" },
  "フィールド": {
    "move_usi": "候補の着手（USI）",
    "initial_rank": "cheap scan 直後の順位（0 起点）",
    "final_rank": "終了時の順位。未採点は -1",
    "rank_timeline": "(work unit, 順位) の列",
    "score_timeline": "(work unit, 評価値) の列",
    "work_units": "判断全体の work unit 数",
    "first_seen_best_at": "初めて best になった work unit。無ければ -1",
    "dropped_at": "最後に active から外した work unit。無ければ -1",
    "revived_at": "最後に戻した work unit。無ければ -1",
    "selected": "最終的に選んだ手なら true",
    "teacher_value": "teacher / relabel の値（任意）"
  }
}
*/
struct CandidateTrajectory {
    std::string move_usi;
    int initial_rank{-1};
    int final_rank{-1};
    std::vector<std::pair<std::uint32_t, int>> rank_timeline;
    std::vector<std::pair<std::uint32_t, int>> score_timeline;
    std::uint64_t work_units{0};
    std::int64_t first_seen_best_at{-1};
    std::int64_t dropped_at{-1};
    std::int64_t revived_at{-1};
    bool selected{false};
    std::optional<int> teacher_value{};
};

/*
{
  "責務": { "DatasetProvenance": "dataset へ書く由来の記録（最低限の項目）" },
  "フィールド": {
    "source_ai": "常に hyper_fast",
    "engine": "エンジン名と版",
    "checkpoint": "プリセット（重み）の名前",
    "config_hash": "設定の hash",
    "c_core_version": "C コアの版",
    "budget_class": "予算の名前",
    "hardware_profile": "wall-clock 比較時のハードウェア",
    "trajectory_schema_version": "candidate trajectory のスキーマ版"
  }
}
*/
struct DatasetProvenance {
    std::string source_ai{"hyper_fast"};
    std::string engine;
    std::string checkpoint;
    std::string config_hash;
    std::string c_core_version;
    std::string budget_class;
    std::string hardware_profile;
    int trajectory_schema_version{kTrajectorySchemaVersion};
};

/*
{
  "責務": { "DecisionTrajectory": "1 回の判断の candidate trajectory 一式" },
  "フィールド": {
    "provenance": "由来",
    "position_id": "局面の SFEN",
    "side": "手番（b か w）",
    "selected_move": "選んだ手（USI）",
    "candidates": "候補ごとの記録",
    "final_result": "対局の最終結果（win・loss・draw）。対局後に埋める",
    "stop_reason": "停止理由"
  }
}
*/
struct DecisionTrajectory {
    DatasetProvenance provenance;
    std::string position_id;
    std::string side;
    std::string selected_move;
    std::vector<CandidateTrajectory> candidates;
    std::string final_result;
    std::string stop_reason;
};

/*
{
  "責務": { "HyperFastOutcome": "1 回の探索の結果・anytime の最終状態・変換コストを保持する" },
  "フィールド": {
    "result": "Engine へ返す探索結果",
    "snapshot": "終了時の Best/TopK/Score/Confidence と telemetry",
    "stop": "停止理由の名前",
    "legal_moves": "C コアの添字順の正本の合法手",
    "chosen_index": "選んだ手の合法手の添字。着手が無ければ -1",
    "convert_ns": "正本局面から working state への変換時間",
    "legal_ns": "正本の合法手生成の時間",
    "total_ns": "search 全体の時間",
    "trajectory": "dataset/debug preset のみ。candidate trajectory",
    "opening_hint_used": "定跡の hint を C コアへ渡したなら true（Issue #503）"
  }
}
*/
struct HyperFastOutcome {
    SearchResult result{};
    hf_snapshot snapshot{};
    std::string stop;
    std::vector<Move> legal_moves;
    int chosen_index{-1};
    std::uint64_t convert_ns{0};
    std::uint64_t legal_ns{0};
    std::uint64_t total_ns{0};
    std::optional<DecisionTrajectory> trajectory{};
    // 定跡の hint を C コアへ渡したか（Issue #503）
    bool opening_hint_used{false};
};

/*
{
  "責務": { "to_core_position": "正本の Position を C コアの compact working state へ変換する" },
  "引数": { "position": "正本の局面" },
  "戻り値": { "converted": "変換済みの局面" }
}
*/
[[nodiscard]] hf_position to_core_position(const Position& position);

/*
{
  "責務": { "select_opening_hint": "定跡の候補から、合法手のうち信頼度×重みが最大の手を選ぶ（Issue #503）" },
  "処理": ["局面の SFEN を識別子に定跡の候補を取る", "合法手に含まれない候補は捨てる", "同点は先に並んだ候補を選ぶ（決定的）"],
  "引数": { "provider": "定跡の供給源", "position": "局面", "legal": "正本の合法手" },
  "戻り値": { "hint": "選んだ手。使える候補が無ければ nullopt" },
  "副作用": { "なし": "探索は変更しない。hint は加点だけに使われる" }
}
*/
[[nodiscard]] std::optional<Move> select_opening_hint(const kadoka::opening::OpeningProvider& provider,
                                                      const Position& position, const std::vector<Move>& legal);

/*
{
  "責務": { "to_core_move": "正本の Move を C コアの着手へ変換する" },
  "引数": { "move": "正本の着手" },
  "戻り値": { "converted": "コアの着手" }
}
*/
[[nodiscard]] hf_move to_core_move(const Move& move);

/*
{
  "責務": { "from_core_move": "C コアの着手を正本の Move へ戻す" },
  "引数": { "move": "コアの着手" },
  "戻り値": { "converted": "正本の着手" }
}
*/
[[nodiscard]] Move from_core_move(const hf_move& move);

/*
{
  "責務": { "stop_reason_name": "C コアの停止理由を名前にする" },
  "引数": { "reason": "hf_stop_reason の値" },
  "戻り値": { "name": "converged・work_limit・deadline・cancel・single_move・probe_limit・no_moves・running" }
}
*/
[[nodiscard]] std::string stop_reason_name(std::uint32_t reason);

/*
{
  "責務": { "make_provenance": "設定から dataset provenance を作る" },
  "引数": { "config": "個体の設定" },
  "戻り値": { "provenance": "source_ai・engine・checkpoint・config hash・C core version・budget class を持つ由来" }
}
*/
[[nodiscard]] DatasetProvenance make_provenance(const HyperFastConfig& config);

/*
{
  "責務": { "trajectory_to_json": "1 回の判断の candidate trajectory を 1 行の JSON にする" },
  "引数": { "decision": "判断の記録" },
  "戻り値": { "json": "改行を含まない JSON 文字列" }
}
*/
[[nodiscard]] std::string trajectory_to_json(const DecisionTrajectory& decision);

/*
{
  "責務": { "write_trajectory_jsonl": "candidate trajectory を 1 判断 1 行の JSON Lines として追記する" },
  "処理": ["出力先を追記モードで開く", "判断ごとに trajectory_to_json の 1 行と改行を書く", "閉じる時に書き込みの失敗を確かめる"],
  "引数": { "path": "出力先（既存なら末尾へ追記）", "decisions": "判断の記録の列" },
  "戻り値": { "written": "書いた行数" },
  "エラー": { "std::runtime_error": "出力先を開けない時、または書き込みに失敗した時" },
  "副作用": "出力先ファイルへ追記する"
}
*/
std::size_t write_trajectory_jsonl(const std::string& path, std::span<const DecisionTrajectory> decisions);

/*
{
  "責務": { "HyperFastRunner": "C コアのコンテキストを 1 回だけ確保して使い回し、正本の局面・履歴から探索を実行する" },
  "処理": [
    "合法手は Core の generate_legal_moves だけを使い、独自の合法手生成をしない",
    "コアの best_so_far を、履歴つき千日手判定で検査して返す",
    "hot loop（hf_run）の中では確保をしない"
  ],
  "フィールド": { "config_": "設定", "context_": "C コアのコンテキスト（確保は構築時の 1 回だけ）" },
  "補足": ["1 つのインスタンスで同時に複数の探索を走らせない"]
}
*/
class HyperFastRunner {
  public:
    /*
    {
      "責務": { "HyperFastRunner": "設定を受けてコンテキストを確保・初期化する" },
      "引数": { "config": "個体の設定" },
      "エラー": { "std::invalid_argument": "未知の preset_id" }
    }
    */
    explicit HyperFastRunner(HyperFastConfig config = {});
    ~HyperFastRunner();
    HyperFastRunner(const HyperFastRunner&) = delete;
    HyperFastRunner& operator=(const HyperFastRunner&) = delete;

    /*
    {
      "責務": { "run": "履歴つきの探索を 1 回実行し、期限までに必ず合法な best_so_far を返す" },
      "処理": [
        "履歴を検証し、終端なら着手なしで返す",
        "正本の合法手を取り、fallback を確保して C コアを動かす",
        "期限は limits.time_limit・config.hard_deadline_ms の小さい方。どちらも無ければ default_time_ms",
        "limits.node_limit は work unit の上限として扱う"
      ],
      "引数": { "position": "探索対象の局面", "history": "実対局の履歴。末尾は position と一致", "limits": "探索の上限", "cancel": "中断旗（NULL 可。非 0 で中断）" },
      "戻り値": { "outcome": "探索結果と最終状態" },
      "エラー": { "std::invalid_argument": "履歴が空、または末尾が局面と不一致" }
    }
    */
    [[nodiscard]] HyperFastOutcome run(const Position& position, std::span<const Position> history,
                                       const SearchLimits& limits, const std::atomic<std::int32_t>* cancel);

    /*
    {
      "責務": { "run_prepared": "履歴検査と合法手生成を済ませた局面を、任意の停止条件でコアへ流す（ベンチ・テスト用）" },
      "引数": { "position": "局面", "legal": "正本の合法手", "limits": "コアの停止条件" },
      "戻り値": { "snapshot": "終了時の snapshot" }
    }
    */
    [[nodiscard]] hf_snapshot run_prepared(const Position& position, const std::vector<Move>& legal,
                                           const hf_limits& limits);

    /*
    {
      "責務": { "core": "C コアのコンテキストを返す（テスト・ベンチ用の読み取り・段階実行）" },
      "戻り値": { "context": "コンテキストのポインタ" }
    }
    */
    [[nodiscard]] hf_context* core() noexcept;

    /*
    {
      "責務": { "config": "設定を返す" },
      "戻り値": { "config": "設定" }
    }
    */
    [[nodiscard]] const HyperFastConfig& config() const noexcept;

    /*
    {
      "責務": { "set_params": "C コアの重みを差し替えてコンテキストを初期化し直す（offline 学習・ablation 用）" },
      "引数": { "params": "新しい重み" },
      "副作用": { "context_": "探索状態は消える。trajectory の有効・無効は設定に戻る" }
    }
    */
    void set_params(const hf_params& params);

  private:
    struct ContextDeleter {
        void operator()(hf_context* context) const noexcept;
    };
    HyperFastConfig config_;
    std::unique_ptr<hf_context, ContextDeleter> context_;
    std::vector<hf_move> core_moves_;
};

/*
{
  "責務": { "HyperFastEngine": "どの瞬間に止められても、その時点でできるだけまともな手を返す候補更新型の Engine" },
  "処理": ["SearchRequest の履歴を C コアの探索へ渡す", "request_cancel で中断でき、中断時も合法な best_so_far を返す"],
  "フィールド": { "runner_": "C コアの実行器", "cancel_": "中断旗", "log_": "dataset preset の判断記録" },
  "補足": ["同じ入力・同じ fixed_work_units なら同じ手を返す（決定的モード）"]
}
*/
class HyperFastEngine final : public Engine {
  public:
    /*
    {
      "責務": { "HyperFastEngine": "設定を受けて Engine を作る" },
      "引数": { "config": "個体の設定" }
    }
    */
    explicit HyperFastEngine(HyperFastConfig config = {});

    /*
    {
      "責務": { "name": "Registry ID と同じ名前を返す" },
      "戻り値": { "name": "hyper_fast" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "履歴なしの探索。局面だけを履歴とみなす" },
      "引数": { "position": "局面", "limits": "上限" },
      "戻り値": { "result": "探索結果" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    using Engine::search;

    /*
    {
      "責務": { "history_aware": "履歴つき探索を実装しているため true を返す" },
      "戻り値": { "aware": "true" }
    }
    */
    [[nodiscard]] bool history_aware() const override;

    /*
    {
      "責務": { "search": "履歴つきの探索要求を処理する" },
      "引数": { "request": "局面・上限・履歴" },
      "戻り値": { "result": "探索結果" },
      "エラー": { "std::invalid_argument": "履歴が空、または末尾が局面と一致しない" }
    }
    */
    [[nodiscard]] SearchResult search(const SearchRequest& request) override;

    /*
    {
      "責務": { "request_cancel": "実行中または次の探索へ中断を要求する" },
      "副作用": { "cancel_": "非 0 になる" }
    }
    */
    void request_cancel() noexcept;

    /*
    {
      "責務": { "clear_cancel": "中断要求を取り消す" },
      "副作用": { "cancel_": "0 になる" }
    }
    */
    void clear_cancel() noexcept;

    /*
    {
      "責務": { "last_outcome": "直近の探索の最終状態を返す" },
      "戻り値": { "outcome": "直近の結果（探索前は空）" }
    }
    */
    [[nodiscard]] const HyperFastOutcome& last_outcome() const noexcept;

    /*
    {
      "責務": { "runner": "実行器を返す（ベンチ・テスト用）" },
      "戻り値": { "runner": "実行器" }
    }
    */
    [[nodiscard]] HyperFastRunner& runner() noexcept;

    /*
    {
      "責務": { "take_trajectory_log": "記録した判断を取り出して空にする" },
      "戻り値": { "log": "判断の記録" }
    }
    */
    [[nodiscard]] std::vector<DecisionTrajectory> take_trajectory_log();

  private:
    HyperFastRunner runner_;
    std::atomic<std::int32_t> cancel_{0};
    HyperFastOutcome last_{};
    std::vector<DecisionTrajectory> log_;
};

} // namespace kadoka::shogi::hyper_fast
