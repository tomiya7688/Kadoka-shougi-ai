#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/kotodama_swamp/decision.hpp"
#include "kadoka/kotodama_swamp/replay_checker.hpp"

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace kadoka::shogi::kotodama {

// Registry 上の識別子。Issue #445 の Registry ID として固定する。
inline constexpr std::string_view kKotodamaRegistryId = "kotodama_poison_swamp";

/*
{
  "責務": "KotodamaConfig: 個体の設定(いずれも設定で変えられる初期値)",
  "フィールド": {
    "seed": "同順位の決定に使う種(初期値、#445)",
    "default_node_limit": "SearchLimits に node_limit が無い時の抽出節点の上限(初期値、#445)",
    "verify_replay": "指すたびに独立 replay checker で trace を検査するか",
    "conflict": "対立の解き方"
  }
}
*/
struct KotodamaConfig {
    std::uint64_t seed{1};
    std::uint64_t default_node_limit{4000};
    bool verify_replay{true};
    ConflictPolicy conflict{ConflictPolicy::Grounded};
};

/*
{
  "責務": "KotodamaEngine: 論理・論証だけで着手を決める Engine。数値評価の加重和を使わず、全着手に trace を残す",
  "フィールド": { "bundle_": "対局中に固定する規則束", "config_": "設定", "last_trace_": "直近の trace", "decisions_": "決定回数", "replay_failures_": "replay 検査の失敗回数", "cancel_": "中断旗" },
  "補足": "1つの Engine を複数スレッドで同時に search しない。中断は request_cancel だけが別スレッドから呼べる"
}
*/
class KotodamaEngine final : public Engine {
  public:
    /*
    {
      "責務": "KotodamaEngine: 規則束と設定を受けて Engine を作る",
      "引数": { "bundle": "固定する規則束(検証済み)", "config": "設定" },
      "エラー": "bundle が空なら std::invalid_argument"
    }
    */
    explicit KotodamaEngine(std::shared_ptr<const RuleBundle> bundle, KotodamaConfig config = {});

    /*
    {
      "責務": "name: Registry ID と同じ個体名を返す",
      "戻り値": "kotodama_poison_swamp"
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": "search: 履歴なしの探索。局面だけを履歴とみなして渡す",
      "引数": { "position": "局面", "limits": "上限" },
      "戻り値": "探索結果"
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    using Engine::search;

    /*
    {
      "責務": "history_aware: 履歴つき探索(千日手の事実)を使うので true を返す",
      "戻り値": "true"
    }
    */
    [[nodiscard]] bool history_aware() const override;

    /*
    {
      "責務": "search: 履歴つきの探索要求を処理し、trace を残して着手を返す",
      "処理": "decide で trace を作り、verify_replay なら replay_trace で検査する。合法手が無ければ投了を返す。時間切れでも合法な fallback を返す",
      "引数": { "request": "局面・上限・履歴" },
      "戻り値": "探索結果。info に規則版・停止理由・選択理由を書く",
      "副作用": "last_trace・decisions・replay_failures を更新する",
      "エラー": "履歴が不正なら std::invalid_argument"
    }
    */
    [[nodiscard]] SearchResult search(const SearchRequest& request) override;

    /*
    {
      "責務": "last_trace: 直近の決定の trace を返す",
      "戻り値": "trace(未探索なら nullopt)"
    }
    */
    [[nodiscard]] const std::optional<DecisionTrace>& last_trace() const noexcept;

    /*
    {
      "責務": "decisions: これまでの決定回数を返す",
      "戻り値": "回数"
    }
    */
    [[nodiscard]] std::uint64_t decisions() const noexcept;

    /*
    {
      "責務": "replay_failures: replay 検査に失敗した回数を返す",
      "戻り値": "回数。0 でなければ昇格できない"
    }
    */
    [[nodiscard]] std::uint64_t replay_failures() const noexcept;

    /*
    {
      "責務": "request_cancel: 中断を要求する(次の候補の検討前に打ち切り、合法 fallback を返す)",
      "副作用": "cancel_ が true になる"
    }
    */
    void request_cancel() noexcept;

    /*
    {
      "責務": "clear_cancel: 中断要求を取り消す",
      "副作用": "cancel_ が false になる"
    }
    */
    void clear_cancel() noexcept;

  private:
    std::shared_ptr<const RuleBundle> bundle_;
    KotodamaConfig config_;
    std::optional<DecisionTrace> last_trace_;
    std::uint64_t decisions_{0};
    std::uint64_t replay_failures_{0};
    std::atomic<bool> cancel_{false};
};

/*
{
  "責務": "make_kotodama_participant: 設定と規則束から Registry に登録する競技個体を作る",
  "処理": "family と model_id に Registry ID を入れ、seed・節点上限・規則束のハッシュ・同順位の決定規則を search_config_hash に入れる",
  "引数": { "bundle": "規則束", "config": "設定" },
  "戻り値": "ID を設定した個体。規則束が変わると ID が変わる"
}
*/
[[nodiscard]] best::Participant make_kotodama_participant(const RuleBundle& bundle, const KotodamaConfig& config = {});

/*
{
  "責務": "register_kotodama_participant: 個体を作って共通 ParticipantRegistry へ登録する",
  "引数": { "registry": "登録先", "bundle": "規則束", "config": "設定" },
  "戻り値": "登録した個体",
  "エラー": "同じ ID が登録済みなら std::invalid_argument"
}
*/
best::Participant register_kotodama_participant(best::ParticipantRegistry& registry, const RuleBundle& bundle,
                                                const KotodamaConfig& config = {});

} // namespace kadoka::shogi::kotodama
