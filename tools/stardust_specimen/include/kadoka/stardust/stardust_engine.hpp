#pragma once

/*
{
  "責務": "星屑の標本箱をCoreのEngineとして動かすadapterと、Registry登録用の個体情報を提供する",
  "依存": ["kadoka_shogi_core（合法手・局面遷移）", "kadoka_shogi_alpha_beta（評価関数の境界と詰み点）", "kadoka_shogi_best_manifest（競技個体）", "kadoka_stardust_specimen 純粋部分（specimen_archive）"],
  "補足": ["設計は doc/ai/STARDUST_SPECIMEN_QD_V1.md に従う", "既定の予算（ノード数 20000）は暫定値（#556）", "取消は request_cancel の旗を探索の各ノードで確かめる（#556）"]
}
*/

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/stardust/specimen_archive.hpp"

#include <atomic>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace kadoka::stardust {

// 登録ID（Registry ID）の識別子
inline constexpr const char* kStardustSpecimenId = "stardust_specimen";

/*
{
  "責務": { "StardustOptions": "星屑の標本箱の探索の設定を保持する" },
  "フィールド": {
    "minimax_depth": "根手の評価に使う固定深さ（1以上）。search の depth_limit があればそれを使う",
    "default_node_limit": "search の node_limit が無い時のノード数の上限（1以上、暫定値 #556）",
    "opponent": "対局相手の識別子。空なら相手を区別せず全体の品質で選ぶ"
  }
}
*/
struct StardustOptions {
    int minimax_depth = 2;
    std::int64_t default_node_limit = 20000; /* 暫定値 #556 */
    std::string opponent{};
};

/*
{
  "責務": { "StrategyChoice": "局面に対して選んだ方策と、その根拠（標本・局面難度）を保持する" },
  "フィールド": {
    "params": "使う方策",
    "specimen": "選んだ標本。標本箱が空なら std::nullopt（既定の方策を使う）",
    "difficulty": "局面の難度の区分"
  }
}
*/
struct StrategyChoice {
    StrategyParams params{};
    std::optional<Specimen> specimen{};
    int difficulty = 0;
};

/*
{
  "責務": { "StardustSpecimenEngine": "標本箱から選んだ方策の評価で、固定深さのminimaxにより根手を選ぶ" },
  "処理": [
    "合法手を生成し、無ければ詰み相当の結果を返す",
    "局面の難度を求め、標本箱から方策を選ぶ（空なら既定の方策）",
    "各根手を選んだ方策の評価で固定深さのminimaxにより評価する（予算切れなら評価途中の根手を捨てる）",
    "評価が1つも終わらなければ合法手の先頭を返す（合法fallback）"
  ],
  "フィールド": {
    "archive_": "標本箱（構築時に受け取り、探索中は変更しない）",
    "options_": "探索の設定（構築時に固定）",
    "cancel_": "中断要求の旗（別スレッドから立てられる。clear_cancel まで探索は打ち切られる）"
  },
  "補足": ["独自の合法手生成はしない", "学習や対局結果の反映は行わない（対局結果は SpecimenArchive::record_result で外から加える）"]
}
*/
class StardustSpecimenEngine final : public shogi::Engine {
  public:
    using shogi::Engine::search;

    /*
    {
      "責務": "StardustSpecimenEngine: 標本箱と探索の設定を保持する",
      "引数": { "archive": "標本箱", "options": "探索の設定" },
      "戻り値": { "engine": "作った探索器" },
      "副作用": "なし",
      "エラー": "minimax_depth が1未満、または default_node_limit が1未満の時 std::invalid_argument"
    }
    */
    explicit StardustSpecimenEngine(SpecimenArchive archive, StardustOptions options = {});

    /*
    {
      "責務": "name: Engineの表示名（Registry ID）を返す",
      "戻り値": { "name": "stardust_specimen" },
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": "search: 局面の根手を、選んだ方策の評価で選ぶ",
      "処理": ["1: 合法手を生成する", "2: 方策を choose で選ぶ", "3: 根手を固定深さのminimaxで評価する", "4: 最良の根手と評価値を返す"],
      "引数": { "position": "探索する局面（変更しない）", "limits": "探索の制限（node_limit・time_limit・depth_limit）" },
      "戻り値": { "result": "合法手（無ければ空）・評価値（手番側の視点）・ノード数・深さ・選んだ方策の説明" },
      "副作用": "なし（局面は変更しない）",
      "エラー": "なし（不正な制限は既定値に置き換える）"
    }
    */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    /*
    {
      "責務": "choose: 局面の難度と相手に応じて、使う方策を選ぶ",
      "処理": ["1: 合法手数から難度の区分を求める", "2: 標本箱から難度と相手に応じて標本を選ぶ", "3: 標本が無ければ既定の方策を使う"],
      "引数": { "position": "選ぶ対象の局面" },
      "戻り値": { "choice": "選んだ方策と根拠" },
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] StrategyChoice choose(const shogi::Position& position) const;

    /*
    {
      "責務": "request_cancel: 実行中または次の探索へ中断を要求する",
      "処理": ["1: 中断の旗を立てる"],
      "引数": "なし",
      "戻り値": "なし",
      "副作用": "cancel_ が true になる。clear_cancel を呼ぶまで探索は打ち切られる（別スレッドから呼んでよい）",
      "エラー": "なし"
    }
    */
    void request_cancel() noexcept;

    /*
    {
      "責務": "clear_cancel: 中断要求を取り消す",
      "処理": ["1: 中断の旗を下ろす"],
      "引数": "なし",
      "戻り値": "なし",
      "副作用": "cancel_ が false になる",
      "エラー": "なし"
    }
    */
    void clear_cancel() noexcept;

  private:
    SpecimenArchive archive_;
    StardustOptions options_;
    std::atomic<bool> cancel_{false}; // 中断要求の旗（#556）
};

/*
{
  "責務": "make_stardust_participant: 標本箱の内容を含む、Registry 用の競技個体を作る",
  "処理": [
    "1: family・層・種別・モデル参照を設定する",
    "2: 標本箱の内容を digest にし、探索設定の hash に含める",
    "3: 個体のIDを計算する"
  ],
  "引数": { "archive": "個体に含める標本箱", "options": "探索の設定" },
  "戻り値": { "participant": "設定hashとIDを設定した個体" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
[[nodiscard]] kadoka::best::Participant make_stardust_participant(const SpecimenArchive& archive,
                                                                  const StardustOptions& options = {});

} // namespace kadoka::stardust
