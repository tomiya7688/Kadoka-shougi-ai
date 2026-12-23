#pragma once

/* {
  "責務": "探索ファミリ（Alpha-Beta・MCTS・Expectimax・Beam）の共通設定、停止条件、信頼度判定、確率ノードの期待値、ビーム選択を、探索本体に依存しない純粋な計算として提供する",
  "依存": "標準ライブラリのみ"
} */

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace kadoka::search_family {

/* {
  "責務": "SearchFamily: 代表的な探索の系統を列挙する",
  "補足": [
    "全ゲームで同一の探索を使うのではなく、同一の設定契約と停止条件で比較・派生させる",
    "Alpha-Beta は決定的なゲーム木、MCTS は報酬の平均と信頼度、Expectimax は確率ノード、Beam は上位k件の絞り込みに対応する"
  ]
} */
enum class SearchFamily {
    alpha_beta, /* 決定的なゲーム木の αβ 探索（反復深化・置換表・手順順序は本体側） */
    mcts,       /* モンテカルロ木探索（UCT・PUCT の選択は tree_strategy 側） */
    expectimax, /* 確率ノードを期待値で扱う探索（麻雀の山や未知情報など） */
    beam        /* 各深さで上位 beam_width 件だけを残す幅優先系の探索 */
};

/* {
  "責務": "family_name: 探索系統の識別名を返す",
  "処理": ["1: 列挙値から固定の名前を選ぶ"],
  "引数": { "family": "探索系統" },
  "戻り値": { "name": "alpha_beta・mcts・expectimax・beam のいずれか" },
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] std::string_view family_name(SearchFamily family) noexcept;

/* {
  "責務": "ComputeBudget: 探索が使ってよい計算量の上限（ノード数と深さ）を保持する。時間は再現性のため含めない",
  "フィールド": {
    "max_nodes": "探索ノード数の上限（1以上）",
    "max_depth": "探索深さの上限。0は深さ制限なし"
  }
} */
struct ComputeBudget {
    std::uint64_t max_nodes = 1000000; /* #210: 既存の αβ 探索 node_limit（既定 1000000）と揃える */
    std::uint32_t max_depth = 3;       /* #210: 既存の αβ 探索 max_depth（既定 3）と揃える */
};

/* {
  "責務": "FamilyConfig: 探索系統ごとの共通設定（計算量、信頼度、探索係数、ビーム幅）を保持する",
  "フィールド": {
    "family": "探索系統",
    "budget": "計算量の上限（ノード数・深さ）",
    "confidence_z": "信頼度判定の z 値（既定は両側95%）",
    "exploration": "MCTS の探索係数 c（0以上の有限値）。UCB1 の標準値 sqrt(2)",
    "beam_width": "Beam の幅 k（1以上）"
  }
} */
struct FamilyConfig {
    SearchFamily family = SearchFamily::alpha_beta;
    ComputeBudget budget{};
    double confidence_z = 1.96;              /* 両側95%の z 値（統計の標準値） */
    double exploration = 1.4142135623730951; /* sqrt(2)。UCB1 の標準値 */
    std::uint32_t beam_width = 8; /* #210: 既存に既定値が無いため、Beam の入門値として 8 を採る */
};

/* {
  "責務": "default_config: 探索系統ごとの既定の共通設定を返す",
  "処理": [
    "1: 系統ごとの既定深さを決める（MCTS は深さ制限なし）",
    "2: 共通の既定値を入れて返す"
  ],
  "引数": { "family": "探索系統" },
  "戻り値": { "config": "既定の共通設定" },
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] FamilyConfig default_config(SearchFamily family) noexcept;

/* {
  "責務": "validate_config: 共通設定の値域を検査する",
  "処理": [
    "1: ノード数の上限が1以上か確かめる",
    "2: 信頼度の z 値が正の有限値か確かめる",
    "3: 探索係数が0以上の有限値か確かめる",
    "4: Beam の幅が1以上か確かめる（Beam のときだけ）"
  ],
  "引数": { "config": "検査する共通設定" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "invalid_argument": "いずれかの値が範囲外のとき" }
} */
void validate_config(const FamilyConfig& config);

/* {
  "責務": "ArmStats: 1つの候補（腕）の試行回数・平均・標本分散を保持する",
  "フィールド": {
    "count": "試行回数",
    "mean": "報酬の平均（有限値）",
    "variance": "標本分散（不偏、0以上の有限値）"
  }
} */
struct ArmStats {
    std::uint64_t count = 0;
    double mean = 0.0;
    double variance = 0.0;
};

/* {
  "責務": "separated_by_confidence: 最善候補が次点より信頼度 z で有意に上回るかを判定する",
  "処理": [
    "1: 両候補の値が有限か、分散が0以上か確かめる",
    "2: どちらかの試行回数が2未満なら、判定できないので false を返す",
    "3: 平均と z * 標準誤差の差で、下側限界が次点の上側限界より大きいかを比べる"
  ],
  "引数": {
    "best": "最善候補の統計",
    "second": "次点候補の統計",
    "z": "信頼度の z 値（正の有限値）"
  },
  "戻り値": { "separated": "信頼度 z で最善が次点を上回るなら true" },
  "副作用": "なし",
  "エラー": { "invalid_argument": "平均・分散・z が範囲外のとき" }
} */
[[nodiscard]] bool separated_by_confidence(const ArmStats& best, const ArmStats& second, double z);

/* {
  "責務": "StopReason: 探索を止めた理由を表す",
  "補足": ["none は続行を意味する"]
} */
enum class StopReason {
    none,        /* 続行 */
    node_budget, /* ノード数の上限に達した */
    depth_limit, /* 深さの上限に達した */
    confident    /* 最善候補が信頼度 z で次点を上回った（mcts・expectimax のみ） */
};

/* {
  "責務": "SearchProgress: 停止判定に使う探索の進み具合を保持する",
  "フィールド": {
    "nodes": "これまでの探索ノード数",
    "depth": "これまでに完了した探索深さ",
    "best": "最善候補の統計（無ければ nullopt）",
    "second": "次点候補の統計（無ければ nullopt）"
  }
} */
struct SearchProgress {
    std::uint64_t nodes = 0;
    std::uint32_t depth = 0;
    std::optional<ArmStats> best;
    std::optional<ArmStats> second;
};

/* {
  "責務": "decide_stop: 共通設定と探索の進み具合から、止めるべき理由を決める",
  "処理": [
    "1: ノード数が上限以上なら node_budget を返す",
    "2: 深さ上限が0でなく、完了深さが上限以上なら depth_limit を返す",
    "3: mcts・expectimax で両候補があり、信頼度判定が真なら confident を返す",
    "4: どれにも当たらなければ none を返す"
  ],
  "引数": {
    "config": "共通設定（検査済みであること）",
    "progress": "探索の進み具合"
  },
  "戻り値": { "reason": "停止理由。続行なら none" },
  "副作用": "なし",
  "エラー": { "invalid_argument": "信頼度判定で候補の値が範囲外のとき" }
} */
[[nodiscard]] StopReason decide_stop(const FamilyConfig& config, const SearchProgress& progress);

/* {
  "責務": "expected_value: 確率ノードの期待値（確率の重み付き和）を計算する",
  "処理": [
    "1: 確率と値の個数が等しく、1以上か確かめる",
    "2: 確率が0以上の有限値で、合計が1に十分近いか確かめる",
    "3: 値が有限か確かめる",
    "4: 確率と値の積を足し合わせて返す"
  ],
  "引数": {
    "probabilities": "各子の確率（合計1）",
    "values": "各子の値（有限値）"
  },
  "戻り値": { "value": "期待値" },
  "副作用": "なし",
  "エラー": { "invalid_argument": "個数の不一致、確率の範囲外、合計の誤差超過、値の非有限のとき" }
} */
[[nodiscard]] double expected_value(std::span<const double> probabilities, std::span<const double> values);

/* {
  "責務": "select_beam: スコアの高い順に上位 width 件の添字を選ぶ（Beam の絞り込み）",
  "処理": [
    "1: 幅が1以上か、スコアが全て有限か確かめる",
    "2: 添字を高いスコア順に並べる（同点は先の添字を先にする）",
    "3: 先頭から min(width, 件数) 件を返す"
  ],
  "引数": {
    "scores": "各候補のスコア（有限値）",
    "width": "残す件数 k（1以上）"
  },
  "戻り値": { "indices": "残す候補の添字（スコアの高い順）" },
  "副作用": "なし",
  "エラー": { "invalid_argument": "幅が0またはスコアが非有限のとき" }
} */
[[nodiscard]] std::vector<std::size_t> select_beam(std::span<const double> scores, std::size_t width);

} /* namespace kadoka::search_family */
