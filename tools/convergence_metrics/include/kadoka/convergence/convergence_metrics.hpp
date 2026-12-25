#ifndef KADOKA_CONVERGENCE_CONVERGENCE_METRICS_HPP
#define KADOKA_CONVERGENCE_CONVERGENCE_METRICS_HPP

#include <cstddef>
#include <span>
#include <string>
#include <vector>

namespace kadoka::convergence {

/*
{
  "責務": {
    "AiPolicyRecord": "1つのAIについて、各局面の候補手を有効度の高い順に保持する"
  },
  "フィールド": {
    "ai_id": "AIの識別子。空は不可で、入力内で重複できない",
    "ranked_moves": "局面ごとの候補手列。各要素は有効度の高い順に並んだ手の文字列列で、先頭が最善手"
  },
  "補足": [
    "全AIで局面数は同じでなければならない",
    "各候補手列は top_k 以上の長さを持ち、空の手と同じ手の重複を含んではならない"
  ]
}
*/
struct AiPolicyRecord {
    std::string ai_id;
    std::vector<std::vector<std::string>> ranked_moves;
};

/*
{
  "責務": {
    "PairwiseConvergence": "2つのAIの一致度を、2つの指標で保持する"
  },
  "フィールド": {
    "first_ai_id": "入力で先に現れたAIの識別子",
    "second_ai_id": "入力で後に現れたAIの識別子",
    "move_agreement": "最善手が一致した局面の割合 [0,1]",
    "top_k_overlap": "上位k手の集合の重なりを局面ごとに平均した値 [0,1]"
  }
}
*/
struct PairwiseConvergence {
    std::string first_ai_id;
    std::string second_ai_id;
    double move_agreement = 0.0;
    double top_k_overlap = 0.0;
};

/*
{
  "責務": {
    "ConvergenceReport": "AI群の収束測定の結果を、全ペアの一覧として保持する"
  },
  "フィールド": {
    "top_k": "上位k手の重なりを計算したときのk",
    "position_count": "測定に使った局面数",
    "pairs": "AIの入力順で i<j の全ペアの一致度。入力順に並ぶ"
  }
}
*/
struct ConvergenceReport {
    std::size_t top_k = 0;
    std::size_t position_count = 0;
    std::vector<PairwiseConvergence> pairs;
};

/*
{
  "責務": {
    "compute_convergence_report": "AI群の候補手列から、全ペアの最善手一致率と上位k手重なりを純粋関数として計算する"
  },
  "処理": [
    "AIが2つ以上、局面が1つ以上、kが1以上であることを確かめる",
    "AIのIDの空・重複、局面数の不一致、候補手列の長さ不足・空の手・重複手を拒否する",
    "全ペアについて、局面ごとに先頭手の一致と上位k手の共通数 / k を求め、局面数で平均する"
  ],
  "引数": {
    "records": "AIごとの候補手記録",
    "top_k": "上位k手の重なりを見るk。1以上"
  },
  "戻り値": "全ペアの一致度を入力順に並べた報告",
  "エラー": {
    "invalid_argument": "入力が上記の条件に違反するとき"
  },
  "副作用": "なし"
}
*/
[[nodiscard]] ConvergenceReport compute_convergence_report(std::span<const AiPolicyRecord> records, std::size_t top_k);

/*
{
  "責務": {
    "format_convergence_report": "収束報告を、固定キー順・小数6桁の決定的なJSON文字列へ変換する"
  },
  "処理": [
    "top_k、position_count、pairs の順にキーを出力する",
    "各ペアは first_ai_id、second_ai_id、move_agreement、top_k_overlap の順に出力する",
    "小数は小数点以下6桁に固定し、文字列は JSON の規則に従ってエスケープする"
  ],
  "引数": {
    "report": "変換する収束報告"
  },
  "戻り値": "JSON形式の報告文字列",
  "副作用": "なし"
}
*/
[[nodiscard]] std::string format_convergence_report(const ConvergenceReport& report);

/*
{
  "責務": {
    "pearson_correlation": "同じ長さの2つの数値列のピアソン相関係数を純粋関数として計算する（eval correlationの接続の口）"
  },
  "処理": [
    "2つの列の長さが同じで2以上であり、全要素が有限値であることを確かめる",
    "両列の分散がともに0より大きいことを確かめる（仮の値（#68）: 分散0は相関が定義できないため拒否する）",
    "共分散を両列の標準偏差の積で割り、浮動小数点の誤差を [-1,1] に収める"
  ],
  "引数": {
    "first": "1つ目の数値列",
    "second": "2つ目の数値列。first と同じ長さ"
  },
  "戻り値": "相関係数 [-1,1]",
  "エラー": {
    "invalid_argument": "長さが違う、2未満、非有限値を含む、または分散が0のとき"
  },
  "副作用": "なし",
  "補足": [
    "評価値データをどの候補手どうしで対応づけるかは本関数の外で決める（仮の値（#68）: 本版では規則を定めない）"
  ]
}
*/
[[nodiscard]] double pearson_correlation(std::span<const double> first, std::span<const double> second);

} // namespace kadoka::convergence

#endif // KADOKA_CONVERGENCE_CONVERGENCE_METRICS_HPP
