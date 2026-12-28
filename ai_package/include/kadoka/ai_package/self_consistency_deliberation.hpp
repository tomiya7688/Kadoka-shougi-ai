#pragma once

#include "kadoka/ai_package/self_consistency_vote.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace kadoka::shogi::ai_package {

/*
{
  "責務": {
    "TrajectorySample": "1回の独立な生成で得た候補手と、その評価trajectoryの値を表す"
  },
  "フィールド": {
    "move": "候補手（空は不可。合法性は生成側が保証する）",
    "value": "trajectoryの評価値（有限。手番側にとって大きいほど良い）"
  }
}
*/
struct TrajectorySample {
    std::string move{};
    double value{0.0};
};

/*
{
  "責務": {
    "CandidateSampler": "stochastic policy/modelから1件の候補手と評価を生成する接続口"
  },
  "引数": {
    "index": "0始まりの生成番号",
    "seed": "この生成だけに使う乱数seed"
  },
  "戻り値": {
    "sample": "候補手と評価値"
  },
  "補足": [
    "実モデルとの接続は未実装（依存: #208 / #210）"
  ]
}
*/
using CandidateSampler = std::function<TrajectorySample(std::size_t index, std::uint64_t seed)>;

/*
{
  "責務": {
    "MoveReevaluator": "候補手をvalueまたはsearchで再評価する接続口"
  },
  "引数": {
    "move": "再評価する候補手"
  },
  "戻り値": {
    "value": "再評価値（有限。手番側にとって大きいほど良い）"
  },
  "補足": [
    "CoreやFull Engineの探索との接続は未実装（依存: #217 / #200）"
  ]
}
*/
using MoveReevaluator = std::function<double(const std::string& move)>;

/*
{
  "責務": {
    "DeliberationConfig": "多標本の検討の設定を表す"
  },
  "フィールド": {
    "sample_count": "生成回数（1以上。指定必須）",
    "base_seed": "各生成のseedを導出する元の値",
    "rare_max_ratio": "得票率がこの値以下の非最多候補を稀な代替手とする（0以上1以下。0は該当なし。指定必須）"
  },
  "補足": [
    "sample_countとrare_max_ratioは既定値を置かないため、0と負値で初期化して指定漏れを扱う（#257）"
  ]
}
*/
struct DeliberationConfig {
    std::size_t sample_count{0};
    std::uint64_t base_seed{0};
    double rare_max_ratio{-1.0};
};

/*
{
  "責務": {
    "DeliberatedCandidate": "重複を除いた候補手1件の得票、不確実性、再評価結果を表す"
  },
  "フィールド": {
    "move": "候補手",
    "votes": "得票数",
    "vote_ratio": "得票数 / 全生成数",
    "value_mean": "この手を出したtrajectory評価の平均",
    "value_variance": "この手を出したtrajectory評価の母分散",
    "reevaluated_value": "value/searchによる再評価値",
    "rare": "最多得票ではなく、得票率がrare_max_ratio以下なら真"
  }
}
*/
struct DeliberatedCandidate {
    std::string move{};
    std::size_t votes{0};
    double vote_ratio{0.0};
    double value_mean{0.0};
    double value_variance{0.0};
    double reevaluated_value{0.0};
    bool rare{false};
};

/*
{
  "責務": {
    "DeliberationResult": "多標本の検討の結果（順位つき候補とconfidenceの材料）を表す"
  },
  "フィールド": {
    "candidates": "再評価値の降順（同値は得票の降順、次に候補手の昇順）。先頭が選ばれた手",
    "total": "全生成数",
    "agreement": "一致度（最多得票数 / 全生成数）",
    "vote_dispersion": "得票のばらつき（1 - 得票率の2乗和。全員一致は0）",
    "value_variance": "全trajectory評価の母分散"
  }
}
*/
struct DeliberationResult {
    std::vector<DeliberatedCandidate> candidates{};
    std::size_t total{0};
    double agreement{0.0};
    double vote_dispersion{0.0};
    double value_variance{0.0};
};

/*
{
  "責務": {
    "derive_sample_seed": "元のseedと生成番号から、生成ごとに異なる決定的なseedを作る"
  },
  "引数": {
    "base_seed": "元の値",
    "index": "生成番号"
  },
  "戻り値": {
    "seed": "導出したseed（同じ引数なら同じ値）"
  }
}
*/
[[nodiscard]] std::uint64_t derive_sample_seed(std::uint64_t base_seed, std::size_t index) noexcept;

/*
{
  "責務": {
    "deliberate": "複数の独立候補を生成し、全候補を再評価して順位とconfidenceの材料を返す"
  },
  "処理": [
    "1: 接続口と設定を検査する",
    "2: seedを変えてsample_count回生成する",
    "3: 得票、一致度、ばらつき、分散を計算する",
    "4: 重複を除いた全候補（稀な手を含む）を1回ずつ再評価する",
    "5: 再評価値で順位を付ける（多数決だけでは手を決めない）"
  ],
  "引数": {
    "config": "生成回数、seed、稀な手の境界",
    "sampler": "候補の生成口",
    "reevaluator": "再評価口（必須）"
  },
  "戻り値": {
    "result": "順位つき候補とconfidenceの材料"
  },
  "副作用": {
    "接続口": "samplerとreevaluatorを呼び出す"
  },
  "エラー": {
    "SelfConsistencyVoteError": "接続口の欠落、不正な設定、空の候補手、非有限の値",
    "その他": "接続口が投げた例外はそのまま伝える"
  }
}
*/
[[nodiscard]] DeliberationResult deliberate(const DeliberationConfig& config, const CandidateSampler& sampler,
                                            const MoveReevaluator& reevaluator);

/*
{
  "責務": {
    "search_seeds": "Full Engineへ渡す探索の起点の手を順位順に取り出す"
  },
  "引数": {
    "result": "deliberateの結果",
    "max_count": "取り出す最大件数"
  },
  "戻り値": {
    "moves": "順位順の候補手（候補数とmax_countの小さい方の件数）"
  },
  "補足": [
    "Full Engineへの受け渡しは未実装（依存: #217 / #200）"
  ]
}
*/
[[nodiscard]] std::vector<std::string> search_seeds(const DeliberationResult& result, std::size_t max_count);

} // namespace kadoka::shogi::ai_package
