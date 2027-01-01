#pragma once

/* {
  "責務": "Champion式の現在値と履歴を保持し、事前に決めた昇格条件で昇格させ、直前のChampionへ rollback する",
  "依存": "paired_league の PairedSummary を昇格の根拠に使う。標準ライブラリのみに依存する",
  "補足": [
    "昇格の閾値（gate）は呼び出し側が与える。具体値は pilot で決める未決事項のため、本モジュールは既定値を持たない（#433 仕様不足）",
    "根拠は holdout 上の集計でなければ昇格させない",
    "対局中の式の差し替えは行わない。Champion は対局の開始時点で固定される運用とする"
  ]
} */

#include "kadoka/formula_search/paired_league.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::formula_search {

/* {
  "責務": "Championとして登録する式の記録。再現に必要な情報を持つ",
  "フィールド": {
    "formula_id": "式ID（正規形から作る識別子）",
    "manifest_id": "再現可能な対局 manifest の識別子（空は不可）"
  }
} */
struct ChampionEntry {
    std::string formula_id;
    std::string manifest_id;
};

/* {
  "責務": "昇格条件。呼び出し側が事前に固定した値を渡す",
  "フィールド": {
    "min_pairs": "根拠として必要な最小の組数",
    "min_ci_low": "信頼区間の下限がこの値を上回ることを要求する（1組あたり平均得点の基準）"
  }
} */
struct PromotionGate {
    std::size_t min_pairs = 0;
    double min_ci_low = 0.0;
};

/* {
  "責務": "Champion の現在値と昇格前の履歴を保持する",
  "フィールド": {
    "current_": "現在のChampion",
    "history_": "昇格前のChampionの履歴（末尾が直前）"
  },
  "補足": ["rollback は履歴の末尾を現在値へ戻す", "履歴は無制限に増えるため、研究の archive 側で保存する"]
} */
class ChampionRegistry {
  public:
    /* {
      "責務": "初期Championを登録する",
      "処理": ["formula_id と manifest_id が空でないことを確かめて保存する"],
      "引数": {"initial": "初期Champion"},
      "戻り値": {},
      "副作用": {},
      "エラー": {"std::invalid_argument": "formula_id または manifest_id が空のとき"}
    } */
    explicit ChampionRegistry(ChampionEntry initial);

    /* {
      "責務": "現在のChampionを返す",
      "処理": ["現在値への参照を返す"],
      "引数": {},
      "戻り値": "現在のChampion",
      "副作用": {},
      "エラー": {}
    } */
    const ChampionEntry& current() const;

    /* {
      "責務": "rollback 可能な履歴の件数を返す",
      "処理": ["履歴の件数を返す"],
      "引数": {},
      "戻り値": "履歴の件数",
      "副作用": {},
      "エラー": {}
    } */
    std::size_t history_size() const;

    /* {
      "責務": "根拠が条件を満たす場合にだけ、候補をChampionへ昇格させる",
      "処理": [
        "候補の formula_id と manifest_id が空でないことを確かめる",
        "evidence_from_holdout が false なら昇格しない",
        "組数が min_pairs 未満、または信頼区間の下限が min_ci_low 以下なら昇格しない",
        "条件を満たせば現在のChampionを履歴へ積み、候補を現在値にする"
      ],
      "引数": {
        "candidate": "昇格させる式",
        "evidence": "holdout 上の paired 集計",
        "evidence_from_holdout": "根拠が最終評価用 holdout 上で得られたか",
        "gate": "事前に固定した昇格条件"
      },
      "戻り値": "昇格したら true、しなければ false（現在値は変えない）",
      "副作用": "昇格時に履歴を変更する",
      "エラー": {"std::invalid_argument": "候補の formula_id または manifest_id が空のとき"}
    } */
    bool promote(ChampionEntry candidate, const PairedSummary& evidence, bool evidence_from_holdout,
                 const PromotionGate& gate);

    /* {
      "責務": "直前のChampionへ戻す",
      "処理": ["履歴が空なら何もしない。空でなければ末尾を現在値へ戻し、履歴から外す"],
      "引数": {},
      "戻り値": "戻せたら true、履歴が無ければ false",
      "副作用": "現在値と履歴を変更する",
      "エラー": {}
    } */
    bool rollback();

  private:
    ChampionEntry current_;
    std::vector<ChampionEntry> history_;
};

} // namespace kadoka::formula_search
