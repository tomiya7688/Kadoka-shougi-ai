#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/naive_bayes/naive_bayes.hpp"

#include <atomic>
#include <cstdint>
#include <memory>
#include <span>
#include <string>

namespace kadoka::shogi::naive_bayes {

/*
{
  "責務": { "NaiveBayesEngineConfig": "Naive Bayes 個体の学習と予算の設定を保持する" },
  "フィールド": {
    "training": "自己生成学習の設定。Engine の生成時に学習する（暫定 preset、#481）",
    "default_node_limit": "node_limit が無いときに評価する合法手数の上限（暫定 preset、#481）",
    "score_scale_cp": "勝ち確率 0.5 からの差を評価値 cp へ写す倍率（暫定 preset、#481）"
  },
  "補足": ["暫定 preset の値は設定と一緒に記録する（#481）"]
}
*/
struct NaiveBayesEngineConfig {
    NaiveBayesConfig training{};
    std::uint64_t default_node_limit{200};
    std::int32_t score_scale_cp{1000};
};

/*
{
  "責務": { "NaiveBayesEngine": "学習済みの Naive Bayes で合法後継を評価し、勝ち確率が最大の手を指す Core 向けの Engine" },
  "処理": [
    "合法手を Core で列挙し、先頭を fallback として最初に確保する",
    "合法手を列挙順に 1 手ずつ評価する。評価は後継局面の終局・千日手（Core）か、Naive Bayes の勝ち確率",
    "node 上限・時間上限・中断の確認を、各手の評価の前に行う",
    "評価を終えた手のうち根の勝ち確率が最大の手を返す。評価が 1 つも無ければ fallback を返す"
  ],
  "フィールド": {
    "config_": "学習と予算の設定",
    "model_": "対局中に固定する学習済みモデル（checkpoint）",
    "cancel_": "中断要求の旗（別スレッドから立てられる）"
  },
  "補足": [
    "学習は生成時に 1 度だけ行い、探索中は model_ を変えない",
    "評価の順序は Core の合法手の列挙順。node 上限で打ち切ると後ろの手は評価されない（#481 の測定対象）",
    "探索器の内部状態は残さない。同じ入力なら同じ結果になる"
  ]
}
*/
class NaiveBayesEngine final : public Engine {
  public:
    /*
    {
      "責務": { "NaiveBayesEngine": "設定から自己生成学習を行い、Engine を作る" },
      "引数": { "config": "学習と予算の設定" },
      "副作用": { "学習": "generate_selfplay_dataset で自己対局を行う" }
    }
    */
    explicit NaiveBayesEngine(NaiveBayesEngineConfig config = {});

    /*
    {
      "責務": { "NaiveBayesEngine": "学習済みモデルを受けて Engine を作る（学習を行わない）" },
      "引数": {
        "model": "対局中に固定するモデル。空にはできない",
        "config": "予算の設定。training は記録用にだけ使う"
      },
      "エラー": { "std::invalid_argument": "model が空" }
    }
    */
    NaiveBayesEngine(std::shared_ptr<const NaiveBayesModel> model, NaiveBayesEngineConfig config);

    /*
    {
      "責務": { "name": "Registry ID と同じ個体名を返す" },
      "戻り値": { "name": "pure_naive_bayes" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "Naive Bayes で合法後継を評価し、勝ち確率が最大の合法手を返す" },
      "処理": [
        "根が終端なら指さずに理由を info へ書く",
        "合法手を列挙し、先頭を fallback として確保する",
        "合法手を列挙順に、中断・時間上限・node 上限を確かめてから評価する",
        "評価を終えた手のうち根の勝ち確率が最大の手を返す。無ければ fallback"
      ],
      "引数": {
        "position": "探索対象の局面",
        "limits": "time_limit は時間上限、node_limit は評価する手数の上限。depth_limit は使わない"
      },
      "戻り値": {
        "result": "best_move は合法手。nodes は評価した手数。score_cp は勝ち確率から換算した評価値。info は停止理由"
      },
      "副作用": { "状態": "なし" }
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

    /*
    {
      "責務": { "model": "対局中に固定しているモデルを返す" },
      "戻り値": { "model": "学習済みモデルへの参照" }
    }
    */
    [[nodiscard]] const NaiveBayesModel& model() const noexcept;

  private:
    /*
    {
      "責務": { "search_with_history": "履歴を受け取る探索本体。両方の search から呼ばれる" },
      "引数": {
        "position": "探索対象の局面",
        "limits": "探索の上限",
        "history": "局面履歴。末尾は position"
      },
      "戻り値": { "result": "探索結果" }
    }
    */
    [[nodiscard]] SearchResult search_with_history(const Position& position, const SearchLimits& limits,
                                                   std::span<const Position> history);

    NaiveBayesEngineConfig config_;
    std::shared_ptr<const NaiveBayesModel> model_;
    std::atomic<bool> cancel_{false};
};

} // namespace kadoka::shogi::naive_bayes
