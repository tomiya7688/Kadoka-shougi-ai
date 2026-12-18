#pragma once

/* {
  "責務": { "つめるやつの Engine（#196）": "根の手の評価（層つき）を探索契約で走査し、Engine として通常対局の境界で動かす" },
  "依存": ["search_contract.hpp", "root_scoring.hpp", "kadoka_shogi_runtime の Engine 境界（engine.hpp）"],
  "補足": [
    "着手は runtime の TurnRunner が合法性を検証する。このエンジンは合法手だけを返す",
    "停止理由・ノード数・seed・version は SearchResult.info に出す",
    "独立した登録（Registry）への追加は未実施（doc/ai/tsumeru_yatsu/ に記録）"
  ]
} */

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/tsumeru/mate_proof.hpp"

#include <cstdint>
#include <string>

namespace kadoka::tsumeru {

/* {
  "責務": { "TsumeruEngineConfig": "つめるやつの設定（seed・version・詰みまでの手数・ノード上限・証明の予算）を保持する" },
  "フィールド": {
    "seed": "同点解消に使う seed（既定 1）",
    "version": "AI の版（既定 tsumeru-v1）",
    "mate_moves": "詰みまでの攻め側の手数 N（既定 3。仮の値 #193）",
    "node_limit": "1手の根の候補数の上限（既定 2000。仮の値 #196）",
    "proof_budget": "1回の証明探索のノード上限"
  }
} */
struct TsumeruEngineConfig {
    std::uint64_t seed = 1; // 仮の値 #196（既定 seed）
    std::string version = "tsumeru-v1";
    unsigned mate_moves = 3;         // 仮の値 #193（N=3）
    std::uint64_t node_limit = 2000; // 仮の値 #196（Engine のノード上限）
    ProofBudget proof_budget{};
};

/* {
  "責務": { "TsumeruEngine": "つめるやつの探索を Engine の境界で提供する" },
  "処理": [
    "SearchLimits の node_limit と time_limit を予算へ写す（node_limit は設定の上限と小さい方）",
    "根の合法手を search_root で走査し、停止理由つきの SearchResult を返す",
    "最善手が無い場合（予算切れ前に候補が無い等）は、先頭の合法手を返す（fallback。仮 #196）"
  ],
  "フィールド": { "config_": "設定", "evaluator_": "駒の価値の評価関数" },
  "補足": ["時間が 1ms 未満の指定は 1ms に切り上げる"]
} */
class TsumeruEngine final : public shogi::Engine {
  public:
    /* {
      "責務": { "TsumeruEngine": "設定を受け取ってエンジンを作る" },
      "引数": { "config": "設定" },
      "戻り値": { "engine": "作ったエンジン" },
      "副作用": "なし",
      "エラー": "なし"
    } */
    explicit TsumeruEngine(TsumeruEngineConfig config = {});

    /* {
      "責務": { "name": "エンジンの名前を返す" },
      "戻り値": { "name": "つめるやつ" },
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] std::string name() const override;

    /* {
      "責務": { "search": "局面の根の合法手を走査し、最善手と停止理由を返す" },
      "処理": [
        "予算を SearchLimits から作る。時間制限は証明探索の実時間の期限にも渡す（#196）",
        "search_root を呼び、停止理由・ノード数・seed・version を info に書く",
        "最善手が無ければ先頭の合法手を返す。合法手が無ければ投了を返す"
      ],
      "引数": {
        "position": "探索する局面（変更しない）",
        "limits": "探索の制限（node_limit・time_limit を使う）"
      },
      "戻り値": { "result": "着手・評価値・ノード数・停止理由つきの情報" },
      "副作用": "なし",
      "エラー": { "std::invalid_argument": "設定が不正（版が空、N が 0 など）" }
    } */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

  private:
    TsumeruEngineConfig config_;
    alpha_beta::MaterialEvaluator evaluator_{};
};

} // namespace kadoka::tsumeru
