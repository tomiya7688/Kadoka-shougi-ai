#pragma once

// {
//   責務: [Beam Searchの根手探索をCoreのEngineとして動かすadapterと、Registry登録用の個体情報を提供する],
//   依存: [kadoka_shogi_core（合法手・局面遷移・終局・千日手）] [kadoka_shogi_alpha_beta（静的評価と詰み点）] [kadoka_shogi_best_manifest（競技個体）]
// }

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace kadoka::beam {

// 登録ID（Registry ID）の識別子
inline constexpr const char* kPureBeamSearchId = "pure_beam_search";

/*
{
  "責務": { "PureBeamOptions": "Beam Searchの根手探索の設定を保持する" },
  "フィールド": {
    "width": "各 ply で残す子の数（1以上）。既定は 16（#474 の preset）",
    "max_depth": "根の手を1手目とする探索の深さ（1以上）。既定は 4（#474 の preset）。search の depth_limit があればそれを使う",
    "default_node_limit": "search の node_limit が無い時の評価回数の上限（暫定値 #474）"
  },
  "補足": ["既定値は暫定の preset（#474）。変えた時は設定の hash も変わる"]
}
*/
struct PureBeamOptions {
    std::size_t width = 16;
    int max_depth = 4;
    std::int64_t default_node_limit = 20000; // 暫定値 #474
};

/*
{
  "責務": { "PureBeamSearchEngine": "Beam Searchの根手探索をCoreのEngineとして動かす。合法手・終局・千日手はCoreに従い、独自の合法手生成をしない" },
  "処理": [
    "根の合法手を Core で列挙し、無ければ終局を示す結果を返す",
    "各根手の部分木を段ごとの Beam Search で評価する（評価回数と時間の上限を守る）",
    "完了した根手の中で最大の値の手を返す",
    "完了した根手が無ければ合法手の先頭を返す（合法fallback）"
  ],
  "フィールド": {
    "options_": "探索の設定（構築時に固定）",
    "cancel_": "中断要求の旗（別スレッドから立てられる）"
  },
  "補足": [
    "静的評価は alpha_beta::MaterialEvaluator に固定する（対照群と同じ評価器）",
    "学習は無い。相手の協力を前提にしない。手番側の視点のスコアを返す"
  ]
}
*/
class PureBeamSearchEngine final : public shogi::Engine {
  public:
    using shogi::Engine::search;

    // {
    //   責務: [PureBeamSearchEngine: 探索の設定を保持して探索器を作る],
    //   引数: [options: 探索の設定],
    //   戻り値: [engine: 作った探索器],
    //   副作用: [なし],
    //   エラー: [width が0、max_depth が1未満、default_node_limit が1未満なら std::invalid_argument]
    // }
    explicit PureBeamSearchEngine(PureBeamOptions options = {});

    // {
    //   責務: [name: Engineの表示名（Registry ID）を返す],
    //   戻り値: [name: "pure_beam_search"],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [search: 局面だけを履歴とみなして根手を選ぶ],
    //   処理: [1: 局面だけの履歴で search_with_history を呼ぶ],
    //   引数: [position: 探索する局面（変更しない）] [limits: 探索の制限（node_limit・time_limit・depth_limit）],
    //   戻り値: [result: 合法手（無ければ空）・評価値（手番側の視点）・使った評価回数・深さ・説明],
    //   副作用: [なし（局面は変更しない）],
    //   エラー: [なし]
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    // {
    //   責務: [history_aware: 履歴つき探索を実装しているため true を返す],
    //   戻り値: [aware: true],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] bool history_aware() const override;

    // {
    //   責務: [search: 履歴つきの探索要求を処理し、千日手判定に実対局の履歴を渡す],
    //   処理: [1: 履歴が空、または末尾が探索対象と一致しなければ例外を送出する] [2: search_with_history を呼ぶ],
    //   引数: [request: 局面・制限・履歴],
    //   戻り値: [result: 探索結果],
    //   副作用: [なし],
    //   エラー: [std::invalid_argument: 履歴が空、または末尾が探索対象と一致しない]
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::SearchRequest& request) override;

    // {
    //   責務: [request_cancel: 実行中または次の探索へ中断を要求する],
    //   処理: [1: 中断の旗を立てる],
    //   副作用: [cancel_ が true になる。clear_cancel を呼ぶまで探索は打ち切られる],
    //   エラー: [なし]
    // }
    void request_cancel() noexcept;

    // {
    //   責務: [clear_cancel: 中断要求を取り消す],
    //   処理: [1: 中断の旗を下ろす],
    //   副作用: [cancel_ が false になる],
    //   エラー: [なし]
    // }
    void clear_cancel() noexcept;

    // {
    //   責務: [cancel_requested: 中断要求が立っているかを返す],
    //   戻り値: [requested: 立っていれば true],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] bool cancel_requested() const noexcept;

  private:
    // {
    //   責務: [search_with_history: 履歴を使って根手を Beam Search で選ぶ本体],
    //   処理: [1: 根の終局と合法手を確かめる] [2: CoreBeamGame で run_beam_search を呼ぶ] [3: 完了した最良の根手、無ければ合法fallbackを返す],
    //   引数: [position: 探索する局面] [limits: 探索の制限] [history: 実対局の履歴（末尾は position）],
    //   戻り値: [result: 探索結果],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] shogi::SearchResult search_with_history(const shogi::Position& position,
                                                          const shogi::SearchLimits& limits,
                                                          std::span<const shogi::Position> history);

    PureBeamOptions options_;
    std::atomic<bool> cancel_{false};
};

// {
//   責務: [make_pure_beam_participant: Registryに登録する pure_beam_search の競技個体を作る],
//   引数: [なし],
//   戻り値: [participant: family・model・設定hashとIDを設定した個体],
//   処理: [1: family・層・種別・モデル参照を設定する] [2: 既定設定の各hashを compute_config_hash で作る] [3: 個体のIDを計算する],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] kadoka::best::Participant make_pure_beam_participant();

// {
//   責務: [make_pure_beam_participant: 指定した探索設定の pure_beam_search の競技個体を作る（設定が違えば hash と ID も変わる）],
//   引数: [options: 個体の探索設定（width・max_depth・default_node_limit）],
//   戻り値: [participant: 指定設定の hash と ID を設定した個体],
//   処理: [1: 既定の個体の項目を作る] [2: 探索設定の各値から search_config_hash を作る] [3: 個体のIDを計算する],
//   副作用: [なし],
//   エラー: [options の値が不正な場合は std::invalid_argument（width が0、max_depth が1未満、default_node_limit が1未満）]
// }
[[nodiscard]] kadoka::best::Participant make_pure_beam_participant(const PureBeamOptions& options);

} // namespace kadoka::beam
