#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::shogi::training {

/*
{
  "責務": {
    "kShougiManLevelCount": "Shougi man の棋力段階数（初期標準は4段階）"
  },
  "補足": [
    "段階数は #361 の初期標準。4段階で不足する時だけ増やす",
    "棋力の境界値は棋譜取得後に決めるため、ここには固定値を置かない"
  ]
}
*/
inline constexpr std::size_t kShougiManLevelCount = 4;

/*
{
  "責務": {
    "HumanGameRecord": "棋譜1局の、棋力帯の振り分けに必要な情報を表す（人間対人間の棋譜だけを対象にする）"
  },
  "フィールド": {
    "game_id_hash": "対局のハッシュ化した識別子（個人を特定する情報は含めない）",
    "rating_sente": "先手のソース内レーティング。未取得なら std::nullopt",
    "rating_gote": "後手のソース内レーティング。未取得なら std::nullopt",
    "is_ai_or_bot": "AI・bot の対局なら true",
    "human_verified": "人間同士の対局だと確認できていれば true"
  },
  "補足": [
    "レーティングはソースごとに尺度が違うため、異なるソースの値を同じ尺度として比べない"
  ]
}
*/
struct HumanGameRecord {
    std::string game_id_hash;
    std::optional<double> rating_sente;
    std::optional<double> rating_gote;
    bool is_ai_or_bot = false;
    bool human_verified = false;
};

/*
{
  "責務": {
    "GameClassification": "棋譜1局を棋力段階へ振り分けた結果と、その理由を表す"
  },
  "フィールド": {
    "level": "振り分けた棋力段階（1始まり）。除外された時は std::nullopt",
    "reason": "included / ai_or_bot / not_verified / unrated / mixed_levels のいずれか"
  }
}
*/
struct GameClassification {
    std::optional<int> level;
    std::string reason;
};

/*
{
  "責務": {
    "PolicyMetrics": "同じ棋力段階の held-out 局面に対する着手分布の評価値を、件数つきで集計する状態を表す"
  },
  "フィールド": {
    "sample_count": "評価した局面の件数",
    "top1_hits": "実際の人間の手が最も確率の高い手だった件数",
    "top3_hits": "実際の人間の手が上位3手に入っていた件数",
    "top5_hits": "実際の人間の手が上位5手に入っていた件数",
    "cross_entropy_sum": "交差エントロピーの合計"
  },
  "補足": [
    "Top-1 / Top-3 / Top-5 は Issue #361 の評価指標",
    "割合は件数が0の時 0.0 を返す"
  ]
}
*/
struct PolicyMetrics {
    std::size_t sample_count = 0;
    std::size_t top1_hits = 0;
    std::size_t top3_hits = 0;
    std::size_t top5_hits = 0;
    double cross_entropy_sum = 0.0;
};

/*
{
  "責務": {
    "validate_strength_boundaries": "棋力段階の境界値が、要素3つ・有限・狭義の昇順であることを検査する"
  },
  "処理": [
    "要素数が kShougiManLevelCount - 1 であることを確認する",
    "各値が有限であることを確認する",
    "前の値より大きいことを確認する"
  ],
  "引数": {
    "boundaries": "段階の境界値。昇順の3つの値で、Lv1とLv2の境界、Lv2とLv3の境界、Lv3とLv4の境界を表す"
  },
  "戻り値": {},
  "エラー": {
    "std::invalid_argument": "要素数が違う、値が有限でない、または昇順でない"
  }
}
*/
void validate_strength_boundaries(const std::vector<double>& boundaries);

/*
{
  "責務": {
    "assign_strength_level": "ソース内レーティングを、境界値に基づいて棋力段階へ振り分ける"
  },
  "処理": [
    "境界値を検査する",
    "レーティングが有限か確認し、有限でなければ振り分けない",
    "境界値より小さい所から順に段階を決める（境界値と等しい値は上の段階へ入る）"
  ],
  "引数": {
    "rating": "ソース内レーティング",
    "boundaries": "段階の境界値（validate_strength_boundaries と同じ形式）"
  },
  "戻り値": {
    "level": "棋力段階（1始まり）。レーティングが有限でなければ std::nullopt"
  },
  "エラー": {
    "std::invalid_argument": "境界値が不正"
  },
  "補足": [
    "境界値の具体的な数値は棋譜取得後の分布を見て決める。ここでは固定値を置かない"
  ]
}
*/
std::optional<int> assign_strength_level(double rating, const std::vector<double>& boundaries);

/*
{
  "責務": {
    "classify_game": "棋譜1局を、人間同士の対局のうち両者が同じ棋力段階に入るものだけ採用する"
  },
  "処理": [
    "AI・bot の対局を除外する",
    "人間だと確認できていない対局を除外する",
    "どちらかのレーティングが未取得なら除外する",
    "両者の段階を求め、一致しなければ除外する（異なる段階をまたぐ対局は学習に使わない）",
    "一致した段階を採用する"
  ],
  "引数": {
    "record": "判定する棋譜1局",
    "boundaries": "段階の境界値"
  },
  "戻り値": {
    "classification": "振り分け結果と理由"
  },
  "エラー": {
    "std::invalid_argument": "境界値が不正"
  }
}
*/
GameClassification classify_game(const HumanGameRecord& record, const std::vector<double>& boundaries);

/*
{
  "責務": {
    "normalize_distribution": "非負の重みを、合計1の着手確率分布へ正規化する"
  },
  "処理": [
    "全ての重みが有限かつ0以上であることを確認する",
    "合計が正であることを確認する",
    "各重みを合計で割る"
  ],
  "引数": {
    "weights": "着手ごとの非負の重み"
  },
  "戻り値": {
    "probs": "合計1の確率分布"
  },
  "エラー": {
    "std::invalid_argument": "空、負の値・有限でない値を含む、または合計が0"
  }
}
*/
std::vector<double> normalize_distribution(const std::vector<double>& weights);

/*
{
  "責務": {
    "apply_temperature": "確率分布に温度を掛け、温度が低いほど高い確率の手へ寄せた分布を返す"
  },
  "処理": [
    "温度が正の有限値であることを確認する",
    "確率が正の要素について log(p) / temperature を求める",
    "最大値を引いて指数を取り、正規化する（0の要素は0のまま）"
  ],
  "引数": {
    "probs": "合計1の確率分布",
    "temperature": "温度。1で元の分布と同じ"
  },
  "戻り値": {
    "probs": "温度を掛けた後の合計1の確率分布"
  },
  "エラー": {
    "std::invalid_argument": "温度が正の有限値でない、または分布が不正"
  }
}
*/
std::vector<double> apply_temperature(const std::vector<double>& probs, double temperature);

/*
{
  "責務": {
    "cross_entropy_loss": "実際の人間の手に対する交差エントロピー -log(p) を求める"
  },
  "処理": [
    "着手番号が分布の範囲内か確認する",
    "その手の確率を下限で丸める（0で無限大にしない）",
    "負の対数を返す"
  ],
  "引数": {
    "probs": "合計1の確率分布",
    "actual_index": "実際に指された手の番号"
  },
  "戻り値": {
    "loss": "交差エントロピー（0以上の有限値）"
  },
  "エラー": {
    "std::out_of_range": "actual_index が分布の要素数以上"
  },
  "補足": [
    "確率の下限 1e-12 は仮の値: #361（未出現の手が無限大の損失にならないための下限）"
  ]
}
*/
double cross_entropy_loss(const std::vector<double>& probs, std::size_t actual_index);

/*
{
  "責務": {
    "rank_moves": "確率の高い順に着手番号を並べる"
  },
  "処理": [
    "確率が大きい順に並べる",
    "同じ確率の手は番号の小さい順にする（結果を決定的にする）"
  ],
  "引数": {
    "probs": "合計1の確率分布"
  },
  "戻り値": {
    "ranking": "着手番号の並び（先頭が最も確率の高い手）"
  },
  "エラー": {
    "std::invalid_argument": "分布が空、または不正"
  }
}
*/
std::vector<std::size_t> rank_moves(const std::vector<double>& probs);

/*
{
  "責務": {
    "top_k_contains": "実際に指された手が、確率の上位 k 手に入っているかを判定する"
  },
  "処理": [
    "k が1以上であることを確認する",
    "rank_moves で並べ、先頭 k 手に actual_index があるか調べる"
  ],
  "引数": {
    "probs": "合計1の確率分布",
    "actual_index": "実際に指された手の番号",
    "k": "上位の手数"
  },
  "戻り値": {
    "contained": "上位 k 手に含まれていれば true"
  },
  "エラー": {
    "std::invalid_argument": "k が0、または分布が不正",
    "std::out_of_range": "actual_index が分布の要素数以上"
  }
}
*/
bool top_k_contains(const std::vector<double>& probs, std::size_t actual_index, std::size_t k);

/*
{
  "責務": {
    "select_argmax": "確率が最も高い手を選ぶ（研究用 preset の argmax）"
  },
  "処理": [
    "rank_moves の先頭を返す"
  ],
  "引数": {
    "probs": "合計1の確率分布"
  },
  "戻り値": {
    "move_index": "選んだ着手番号"
  },
  "エラー": {
    "std::invalid_argument": "分布が空、または不正"
  }
}
*/
std::size_t select_argmax(const std::vector<double>& probs);

/*
{
  "責務": {
    "select_top_k_sample": "確率の上位 k 手の中から、確率に比例して1手を選ぶ（研究用 preset の top-k sampling）"
  },
  "処理": [
    "random_unit が 0 以上 1 未満であることを確認する",
    "上位 k 手を取り出し、それらの確率を合計1へ正規化する",
    "累積確率が random_unit を初めて超えた手を選ぶ"
  ],
  "引数": {
    "probs": "合計1の確率分布",
    "k": "候補にする上位の手数",
    "random_unit": "0以上1未満の一様乱数。呼び出し側が与えるので結果は再現できる"
  },
  "戻り値": {
    "move_index": "選んだ着手番号"
  },
  "エラー": {
    "std::invalid_argument": "k が0、random_unit が範囲外、または分布が不正"
  },
  "補足": [
    "乱数は人間棋譜から学習した分布を再現するための sampling に使い、一様乱数の手選びにはしない"
  ]
}
*/
std::size_t select_top_k_sample(const std::vector<double>& probs, std::size_t k, double random_unit);

/*
{
  "責務": {
    "add_policy_observation": "held-out 局面1件の着手分布と実際の人間の手を、評価集計へ加える"
  },
  "処理": [
    "top-1 / top-3 / top-5 の的中を判定する",
    "交差エントロピーを加算する",
    "件数を1増やす"
  ],
  "引数": {
    "metrics": "加算先の集計",
    "probs": "合計1の確率分布",
    "actual_index": "実際に指された手の番号"
  },
  "戻り値": {},
  "副作用": {
    "metrics": "件数・的中数・交差エントロピー合計を更新する"
  },
  "エラー": {
    "std::invalid_argument": "分布が不正",
    "std::out_of_range": "actual_index が分布の要素数以上"
  }
}
*/
void add_policy_observation(PolicyMetrics& metrics, const std::vector<double>& probs, std::size_t actual_index);

/*
{
  "責務": {
    "top1_accuracy": "Top-1 の的中率を返す"
  },
  "引数": {
    "metrics": "集計"
  },
  "戻り値": {
    "rate": "的中率（件数が0なら 0.0）"
  }
}
*/
double top1_accuracy(const PolicyMetrics& metrics);

/*
{
  "責務": {
    "top3_recall": "Top-3 の再現率を返す"
  },
  "引数": {
    "metrics": "集計"
  },
  "戻り値": {
    "rate": "再現率（件数が0なら 0.0）"
  }
}
*/
double top3_recall(const PolicyMetrics& metrics);

/*
{
  "責務": {
    "top5_recall": "Top-5 の再現率を返す"
  },
  "引数": {
    "metrics": "集計"
  },
  "戻り値": {
    "rate": "再現率（件数が0なら 0.0）"
  }
}
*/
double top5_recall(const PolicyMetrics& metrics);

/*
{
  "責務": {
    "mean_cross_entropy": "交差エントロピーの平均を返す"
  },
  "引数": {
    "metrics": "集計"
  },
  "戻り値": {
    "loss": "平均の交差エントロピー（件数が0なら 0.0）"
  }
}
*/
double mean_cross_entropy(const PolicyMetrics& metrics);

} /* namespace kadoka::shogi::training */
