#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/svm/svm_model.hpp"
#include "kadoka/terminal.hpp"

#include <atomic>
#include <cstdint>
#include <span>
#include <string>

namespace kadoka::shogi::svm {

/*
{
  "責務": { "SvmEngineConfig": "SVM 個体の評価値の写し方を保持する" },
  "フィールド": {
    "score_scale_cp": "評価値 1 を何 cp に写すか。既定は 1000（暫定 preset、#479）",
    "terminal_value": "勝敗が確定した後継に与える評価値の絶対値。既定は 1000（暫定 preset、#479）"
  },
  "補足": [
    "学習の目的値と同じ単位で比べるため、terminal_value はモデルの通常の出力より十分大きく取る",
    "暫定 preset の値は設定と一緒に記録する（#479）"
  ]
}
*/
struct SvmEngineConfig {
    std::int32_t score_scale_cp{1000};
    double terminal_value{1000.0};
};

/*
{
  "責務": { "SvmEngine": "学習済み SVR を固定して、後継局面の評価値の負が最大の合法手を指す Core 向けの Engine" },
  "処理": [
    "合法手を Core で列挙し、先頭を fallback として最初に確保する",
    "各合法手の後継を作り、終局・千日手は Core の判定で勝敗値にする",
    "それ以外は後継の盤面特徴をモデルで推論し、その符号を反転した値を根視点の評価とする",
    "評価の完了した手のうち最大の手を返す。中断・時間上限・node 上限では評価済みの手だけから選ぶ"
  ],
  "フィールド": {
    "model_": "探索中に変えない学習済みモデル（checkpoint 固定、#479）",
    "config_": "評価値の写し方",
    "cancel_": "中断要求の旗（別スレッドから立てられる）"
  },
  "補足": [
    "合法手と終局は Core の判定だけを使い、独自の合法手生成をしない（#479）",
    "後継の評価値は後継の手番視点なので、根視点へは符号を反転して比べる",
    "depth_limit は使わない。node_limit は評価する後継の数の上限として使う"
  ]
}
*/
class SvmEngine final : public Engine {
  public:
    /*
    {
      "責務": { "SvmEngine": "学習済みモデルと設定を受けて Engine を作る" },
      "引数": {
        "model": "固定する学習済みモデル",
        "config": "評価値の写し方。既定は暫定 preset（#479）"
      },
      "副作用": { "状態": "モデルと設定を保持する" }
    }
    */
    explicit SvmEngine(SvmModel model, SvmEngineConfig config = {});

    /*
    {
      "責務": { "name": "Registry ID と同じ個体名を返す" },
      "戻り値": { "name": "pure_svm" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "履歴なしの探索。局面だけを履歴とみなして探索本体へ渡す" },
      "引数": {
        "position": "探索対象の局面",
        "limits": "探索の上限。time_limit と node_limit を使う"
      },
      "戻り値": { "result": "探索結果。info に停止理由を書く" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    using Engine::search;

    /*
    {
      "責務": { "history_aware": "千日手判定に履歴を使うため true を返す" },
      "戻り値": { "aware": "true" }
    }
    */
    [[nodiscard]] bool history_aware() const override;

    /*
    {
      "責務": { "search": "履歴つきの探索要求を処理する。後継の千日手判定に実対局の履歴を使う" },
      "引数": { "request": "局面・上限・履歴。履歴の末尾は局面と一致すること" },
      "戻り値": { "result": "探索結果" },
      "エラー": { "std::invalid_argument": "履歴が空、または末尾が局面と一致しない" }
    }
    */
    [[nodiscard]] SearchResult search(const SearchRequest& request) override;

    /*
    {
      "責務": { "request_cancel": "実行中または次の探索へ中断を要求する" },
      "副作用": { "cancel_": "true になる。clear_cancel を呼ぶまで探索は打ち切られる" }
    }
    */
    void request_cancel() noexcept;

    /*
    {
      "責務": { "clear_cancel": "中断要求を取り消す" },
      "副作用": { "cancel_": "false になる" }
    }
    */
    void clear_cancel() noexcept;

    /*
    {
      "責務": { "cancel_requested": "中断要求が立っているかを返す" },
      "戻り値": { "requested": "旗が立っていれば true" }
    }
    */
    [[nodiscard]] bool cancel_requested() const noexcept;

  private:
    /*
    {
      "責務": { "search_with_history": "履歴を受け取る探索本体。両方の search から呼ばれる" },
      "引数": {
        "position": "探索対象の局面",
        "limits": "探索の上限",
        "history": "局面履歴。末尾は position と一致する"
      },
      "戻り値": { "result": "探索結果" },
      "副作用": { "状態": "なし" }
    }
    */
    [[nodiscard]] SearchResult search_with_history(const Position& position, const SearchLimits& limits,
                                                   std::span<const Position> history);

    SvmModel model_;
    SvmEngineConfig config_;
    std::atomic<bool> cancel_{false};
};

} // namespace kadoka::shogi::svm
