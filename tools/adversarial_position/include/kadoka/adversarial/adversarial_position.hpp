#pragma once

#include <cstddef>
#include <span>
#include <string>
#include <vector>

namespace kadoka::adversarial {

/* {
  "責務": {"LossSample": "候補局面1回分の損失の観測値を表す"},
  "フィールド": {"position_id": "候補局面の識別子（空不可）", "loss": "損失（有限値）"}
} */
struct LossSample {
    std::string position_id;
    double loss = 0.0;
};

/* {
  "責務": {"CandidatePosition": "集計後の候補局面1件（識別子と平均損失）を表す"},
  "フィールド": {"position_id": "候補局面の識別子（空不可・一覧内で一意）", "loss": "平均損失（有限値）"}
} */
struct CandidatePosition {
    std::string position_id;
    double loss = 0.0;
};

/* {
  "責務": {"aggregate_losses": "同じ識別子の損失観測を平均し、候補局面の一覧にする"},
  "処理": ["各観測の識別子と損失を検査する", "識別子ごとに損失の合計と件数を集める", "識別子の昇順に平均を求める", "平均が有限か検査する"],
  "引数": {"samples": "損失の観測値の一覧（順不同可）"},
  "戻り値": {"candidates": "識別子の昇順に並んだ平均損失の一覧"},
  "副作用": {},
  "エラー": {"invalid_argument": "識別子が空、損失が非有限、または平均が非有限になる場合"},
  "補足": {"集計方法": "同じ局面の観測は算術平均で1つにする。合計の型や評価器の重みは後続の学習基盤で決める"}
} */
std::vector<CandidatePosition> aggregate_losses(std::span<const LossSample> samples);

/* {
  "責務": {"rank_candidates": "候補局面を損失の大きい順に並べる"},
  "処理": ["識別子・損失・識別子の一意性を検査する", "損失の降順に並べる", "同点は識別子の昇順にする"],
  "引数": {"candidates": "候補局面の一覧（識別子は一意）"},
  "戻り値": {"ranked": "損失の降順、同点は識別子の昇順に並んだ一覧"},
  "副作用": {},
  "エラー": {"invalid_argument": "識別子が空・重複、または損失が非有限の場合"}
} */
std::vector<CandidatePosition> rank_candidates(std::span<const CandidatePosition> candidates);

/* {
  "責務": {"select_top_k": "損失の大きい候補局面を上位k件選ぶ"},
  "処理": ["kが0より大きいか検査する", "rank_candidates で順位付けする", "先頭min(k, 件数)件を残す", "選んだ局面の一意性と有限性を検査する"],
  "引数": {"candidates": "候補局面の一覧（識別子は一意）", "k": "選ぶ件数（1以上）"},
  "戻り値": {"selected": "損失の降順、同点は識別子の昇順に並んだ上位k件（候補がk未満なら全件）"},
  "副作用": {},
  "エラー": {"invalid_argument": "kが0、候補の識別子が空・重複、または損失が非有限の場合"},
  "補足": {"k未満": "候補数がkより少ない場合は全件を返す。tools/move_selector の TopKSelector と同じ扱い"}
} */
std::vector<CandidatePosition> select_top_k(std::span<const CandidatePosition> candidates, std::size_t k);

} // namespace kadoka::adversarial
