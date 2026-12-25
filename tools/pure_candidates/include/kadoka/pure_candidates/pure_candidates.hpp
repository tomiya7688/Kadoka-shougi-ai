#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::shogi::pure_candidates {

/*
{
  "責務": { "Rng": "seed から決まる決定的な乱数を与える（SplitMix64）。標準ライブラリの分布は処理系で異なるため使わない" },
  "処理": [
    "next_u64 は SplitMix64 で 64bit 値を返す",
    "uniform_index は剰余による偏りを棄却法で除く",
    "next_unit は [0,1) の一様な実数を返す"
  ],
  "フィールド": { "state": "乱数の内部状態" },
  "補足": ["同じ seed なら、どの処理系でも同じ列を返す（#493 の固定 seed 完了条件）"]
}
*/
class Rng {
  public:
    explicit Rng(std::uint64_t seed) noexcept : state_(seed) {}

    /*
    {
      "責務": { "next_u64": "次の 64bit 乱数を返す" },
      "処理": ["SplitMix64 の定数で状態を進め、混ぜた値を返す"],
      "戻り値": { "value": "0 以上 2^64 未満の乱数" },
      "副作用": { "状態": "内部状態を 1 つ進める" }
    }
    */
    [[nodiscard]] std::uint64_t next_u64() noexcept;

    /*
    {
      "責務": { "uniform_index": "0 以上 n 未満の一様な整数を返す" },
      "処理": ["剰余の偏りを避けるため、割り切れる上限を超えた値は棄却して引き直す"],
      "引数": { "n": "値の個数。0 を渡すと 0 を返す（呼び出し側が空を避ける）" },
      "戻り値": { "index": "0 以上 n 未満の整数" },
      "副作用": { "状態": "内部状態を進める" }
    }
    */
    [[nodiscard]] std::size_t uniform_index(std::size_t n) noexcept;

    /*
    {
      "責務": { "next_unit": "0 以上 1 未満の一様な実数を返す" },
      "処理": ["上位 53bit を 2^-53 倍して実数にする"],
      "戻り値": { "value": "[0,1) の実数" },
      "副作用": { "状態": "内部状態を進める" }
    }
    */
    [[nodiscard]] double next_unit() noexcept;

  private:
    std::uint64_t state_{0};
};

/*
{
  "責務": { "ScoredMove": "合法手と、その 1 手先の評価（手番側から見た cp）を組にして保持する" },
  "フィールド": {
    "move": "合法手",
    "score_cp": "着手後の局面を相手の手番として静的評価し、符号を反転した値（指した側から見た cp）"
  },
  "補足": ["並べ替えのときは score_cp の降順、同点は合法手の列挙順（index の昇順）で扱う"]
}
*/
struct ScoredMove {
    Move move{};
    std::int32_t score_cp{0};
    std::size_t index{0};
};

/*
{
  "責務": { "static_evaluate": "局面の静的評価を手番側から見た cp で返す（駒の価値の差。持ち駒を含む）" },
  "処理": [
    "盤上の駒と持ち駒の価値を、手番側と相手側で合計する",
    "駒の価値は固定の表（歩100・香300・桂400・銀500・金600・角800・飛1000・成駒600・馬1000・竜1300、玉0）"
  ],
  "引数": { "position": "評価する局面" },
  "戻り値": { "score_cp": "手番側の駒価値の合計から相手側の駒価値の合計を引いた値（cp）" },
  "補足": ["学習済み評価ではなく固定の駒価値であり、個別 Issue 未定のため #493 の初期値とする"]
}
*/
[[nodiscard]] std::int32_t static_evaluate(const Position& position);

/*
{
  "責務": { "scored_root_moves": "根の全合法手を、1 手先の静的評価で採点する" },
  "処理": [
    "generate_legal_moves の列挙順に、着手後の局面を static_evaluate して符号を反転する",
    "合法手が無ければ空の列を返す"
  ],
  "引数": { "position": "根局面" },
  "戻り値": { "moves": "合法手ごとの採点結果（列挙順）" },
  "補足": ["合法手の生成は Core の generate_legal_moves だけを使う（#493 の共通契約）"]
}
*/
[[nodiscard]] std::vector<ScoredMove> scored_root_moves(const Position& position);

/*
{
  "責務": { "argmax_first": "採点結果の最大の手を返す。同点は列挙順の先頭（index が小さい方）を選ぶ" },
  "処理": ["index の昇順に走査し、厳密に大きい値だけで更新する"],
  "引数": { "moves": "空でない採点結果" },
  "戻り値": { "best": "最大の採点結果" },
  "エラー": { "std::invalid_argument": "moves が空のとき" }
}
*/
[[nodiscard]] ScoredMove argmax_first(const std::vector<ScoredMove>& moves);

/*
{
  "責務": { "sort_by_score": "採点結果を score_cp の降順、同点は index の昇順に並べ替える" },
  "処理": ["安定な規則（score_cp 降順、次に index 昇順）で全要素を並べ替える"],
  "引数": { "moves": "並べ替える採点結果。直接並べ替える" },
  "副作用": { "moves": "並び順を変える" }
}
*/
void sort_by_score(std::vector<ScoredMove>& moves);

/*
{
  "責務": { "choose_weighted": "非負の重みに比例して 1 つの添字を選ぶ。全部 0 なら一様に選ぶ" },
  "処理": [
    "重みの総和を求め、0 なら一様に選ぶ",
    "そうでなければ [0,総和) の一様な実数を引き、累積の重みで添字を決める"
  ],
  "引数": {
    "weights": "非負の重み（空でないこと）",
    "rng": "乱数源（状態を進める）"
  },
  "戻り値": { "index": "選ばれた添字" },
  "エラー": { "std::invalid_argument": "重みが空、または負・非有限の値を含むとき" }
}
*/
[[nodiscard]] std::size_t choose_weighted(const std::vector<double>& weights, Rng& rng);

/*
{
  "責務": { "MinimaxEngine": "固定深さの全合法手列挙による negamax と葉の静的評価で着手を選ぶ（pure_minimax）" },
  "フィールド": {
    "depth": "深さ上限。SearchLimits の depth_limit があればそちらを優先する。既定 2 は個別 Issue 未定のための初期値（#493）"
  },
  "補足": ["negamax は Minimax の等価実装として統合する（#493 の統合規則）"]
}
*/
class MinimaxEngine final : public Engine {
  public:
    explicit MinimaxEngine(unsigned depth = 2) noexcept : depth_(depth) {}

    /*
    {
      "責務": { "name": "Registry の識別子を返す" },
      "戻り値": { "name": "pure_minimax" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "固定深さの negamax で根の最善手を選ぶ" },
      "処理": [
        "根の合法手を列挙し、各手で子局面を負の negamax で評価する",
        "深さ 0 または終局の局面は葉として評価する",
        "同点は列挙順の先頭を選ぶ"
      ],
      "引数": {
        "position": "根局面",
        "limits": "depth_limit があれば深さに使う。node_limit は節点数の上限としては使わない（深さ固定）"
      },
      "戻り値": { "result": "最善手、評価値、節点数、深さ、info" },
      "補足": ["深さ 0 は 1 として扱う（根は必ず 1 手指すため）。合法手が無いときは best_move を空のまま返し、info に停止理由を書く"]
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

  private:
    unsigned depth_{2};
};

/*
{
  "責務": { "AlphaBetaEngine": "MinimaxEngine と同じ葉評価と深さで、αβ 枝刈りにより着手を選ぶ（pure_alpha_beta）" },
  "フィールド": {
    "depth": "深さ上限。既定 2 は #493 の初期値。depth_limit があればそちらを優先する"
  },
  "補足": ["同じ局面・深さなら Minimax と同じ着手と評価値を返し、節点数だけが少なくなる（テストで確かめる）"]
}
*/
class AlphaBetaEngine final : public Engine {
  public:
    explicit AlphaBetaEngine(unsigned depth = 2) noexcept : depth_(depth) {}

    /*
    {
      "責務": { "name": "Registry の識別子を返す" },
      "戻り値": { "name": "pure_alpha_beta" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "αβ 枝刈りの negamax で根の最善手を選ぶ" },
      "処理": [
        "根では Minimax と同じく厳密に大きい値だけで更新するため、同点の先頭が一致する",
        "子ノードは親の窓（alpha, beta）で評価する"
      ],
      "引数": {
        "position": "根局面",
        "limits": "depth_limit があれば深さに使う"
      },
      "戻り値": { "result": "最善手、評価値、節点数、深さ、info" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

  private:
    unsigned depth_{2};
};

/*
{
  "責務": { "EvaluationEngine": "全合法後継の負の静的評価が最大の手を選ぶ（1 手先の探索のみ、pure_evaluation）" },
  "補足": ["探索を行わない。同点は列挙順の先頭"]
}
*/
class EvaluationEngine final : public Engine {
  public:
    /*
    {
      "責務": { "name": "Registry の識別子を返す" },
      "戻り値": { "name": "pure_evaluation" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "scored_root_moves の最大を選ぶ" },
      "引数": { "position": "根局面", "limits": "制限は使わない（1 手評価のため）" },
      "戻り値": { "result": "最善手、評価値、節点数（合法手の数）、深さ 1、info" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;
};

/*
{
  "責務": { "UniformRandomEngine": "合法手を一様に選ぶ（pure_uniform_random）" },
  "フィールド": { "seed": "乱数の種。search ごとに同じ種から始めるため、同じ局面と種なら同じ手を返す" }
}
*/
class UniformRandomEngine final : public Engine {
  public:
    explicit UniformRandomEngine(std::uint64_t seed = 1) noexcept : seed_(seed) {}

    /*
    {
      "責務": { "name": "Registry の識別子を返す" },
      "戻り値": { "name": "pure_uniform_random" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "合法手を一様に 1 手選ぶ" },
      "引数": { "position": "根局面", "limits": "制限は使わない" },
      "戻り値": { "result": "選んだ手、評価値 0、節点数（合法手の数）、深さ 0、info" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

  private:
    std::uint64_t seed_{1};
};

/*
{
  "責務": { "EpsilonGreedyEngine": "確率 ε で一様に選び、それ以外は 1 手先の評価が最大の手を選ぶ（pure_epsilon_greedy）" },
  "フィールド": {
    "epsilon": "一様に選ぶ確率。[0,1] の範囲外は拒否する。既定 0.1 は #493 の初期値（個別 Issue 未定）",
    "seed": "乱数の種"
  }
}
*/
class EpsilonGreedyEngine final : public Engine {
  public:
    /*
    {
      "責務": { "EpsilonGreedyEngine": "ε と種を受け取る" },
      "引数": {
        "epsilon": "[0,1] の確率",
        "seed": "乱数の種"
      },
      "エラー": { "std::invalid_argument": "epsilon が [0,1] の外、または有限でないとき" }
    }
    */
    explicit EpsilonGreedyEngine(double epsilon = 0.1, std::uint64_t seed = 1);

    /*
    {
      "責務": { "name": "Registry の識別子を返す" },
      "戻り値": { "name": "pure_epsilon_greedy" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "確率 ε で一様、残りは argmax で選ぶ" },
      "処理": ["ε=0 は常に argmax、ε=1 は常に一様になる（テストで確かめる）"],
      "引数": { "position": "根局面", "limits": "制限は使わない" },
      "戻り値": { "result": "選んだ手、評価値、節点数、深さ 1、info" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

  private:
    double epsilon_{0.1};
    std::uint64_t seed_{1};
};

/*
{
  "責務": { "SoftmaxSamplingEngine": "1 手先の評価を温度 T の安定な softmax で重み付けして選ぶ（pure_softmax_move_sampling）" },
  "フィールド": {
    "temperature": "温度 T。正の有限値のみ受け付ける。既定 100 cp は #493 の初期値（個別 Issue 未定）",
    "seed": "乱数の種"
  }
}
*/
class SoftmaxSamplingEngine final : public Engine {
  public:
    /*
    {
      "責務": { "SoftmaxSamplingEngine": "温度と種を受け取る" },
      "引数": {
        "temperature": "正の有限な温度（cp）",
        "seed": "乱数の種"
      },
      "エラー": { "std::invalid_argument": "temperature が正でない、または有限でないとき" }
    }
    */
    explicit SoftmaxSamplingEngine(double temperature = 100.0, std::uint64_t seed = 1);

    /*
    {
      "責務": { "name": "Registry の識別子を返す" },
      "戻り値": { "name": "pure_softmax_move_sampling" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "score/T の最大を引いた安定な softmax の重みで選ぶ" },
      "処理": ["重みは exp((score - max) / T) とし、最大値を引いてから指数を取る（オーバーフローを避ける）"],
      "引数": { "position": "根局面", "limits": "制限は使わない" },
      "戻り値": { "result": "選んだ手、評価値、節点数、深さ 1、info" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

  private:
    double temperature_{100.0};
    std::uint64_t seed_{1};
};

/*
{
  "責務": { "TopKRandomEngine": "1 手先の評価が上位 K 手の中から一様に選ぶ（pure_topk_random）" },
  "フィールド": {
    "k": "上位の個数。1 以上。K が合法手の数を超えるときは全手が対象になる。既定 3 は #493 の初期値（個別 Issue 未定）",
    "seed": "乱数の種"
  }
}
*/
class TopKRandomEngine final : public Engine {
  public:
    /*
    {
      "責務": { "TopKRandomEngine": "K と種を受け取る" },
      "引数": {
        "k": "1 以上の個数",
        "seed": "乱数の種"
      },
      "エラー": { "std::invalid_argument": "k が 0 のとき" }
    }
    */
    explicit TopKRandomEngine(std::size_t k = 3, std::uint64_t seed = 1);

    /*
    {
      "責務": { "name": "Registry の識別子を返す" },
      "戻り値": { "name": "pure_topk_random" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "上位 K 手（同点は列挙順）から一様に選ぶ" },
      "処理": ["K=1 は argmax と一致し、K が手数以上は全手から一様に選ぶ（テストで確かめる）"],
      "引数": { "position": "根局面", "limits": "制限は使わない" },
      "戻り値": { "result": "選んだ手、評価値、節点数、深さ 1、info" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

  private:
    std::size_t k_{3};
    std::uint64_t seed_{1};
};

/*
{
  "責務": { "RankSamplingEngine": "評価順位 r の手を重み 1/r で選ぶ（pure_rank_sampling）" },
  "フィールド": { "seed": "乱数の種" },
  "補足": ["同点は同じ順位（競技順位の付け方：1,1,3,...）を使い、同じ重みを与える"]
}
*/
class RankSamplingEngine final : public Engine {
  public:
    explicit RankSamplingEngine(std::uint64_t seed = 1) noexcept : seed_(seed) {}

    /*
    {
      "責務": { "name": "Registry の識別子を返す" },
      "戻り値": { "name": "pure_rank_sampling" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "順位 r（1 始まり）の手を重み 1/r で正規化して選ぶ" },
      "引数": { "position": "根局面", "limits": "制限は使わない" },
      "戻り値": { "result": "選んだ手、評価値、節点数、深さ 1、info" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

  private:
    std::uint64_t seed_{1};
};

/*
{
  "責務": { "MedianRankRandomEngine": "評価順位の中央値の位置を中心とする K 手から一様に選ぶ（pure_median_rank_random）" },
  "処理の規約": [
    "順位は score_cp の降順で並べた位置（0 始まり）で測る",
    "中央値の位置は (n-1)/2 の整数除算（偶数個では下側の中央）",
    "K 手の窓は中央値の位置を中心に置き、先頭・末尾で窓が外れる場合は端に寄せる"
  ],
  "フィールド": {
    "k": "窓の大きさ。1 以上で、合法手数を超えると全手。既定 3 は #493 の初期値（個別 Issue 未定）",
    "seed": "乱数の種"
  }
}
*/
class MedianRankRandomEngine final : public Engine {
  public:
    /*
    {
      "責務": { "MedianRankRandomEngine": "K と種を受け取る" },
      "引数": {
        "k": "1 以上の窓の大きさ",
        "seed": "乱数の種"
      },
      "エラー": { "std::invalid_argument": "k が 0 のとき" }
    }
    */
    explicit MedianRankRandomEngine(std::size_t k = 3, std::uint64_t seed = 1);

    /*
    {
      "責務": { "name": "Registry の識別子を返す" },
      "戻り値": { "name": "pure_median_rank_random" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "順位の窓から一様に選ぶ" },
      "引数": { "position": "根局面", "limits": "制限は使わない" },
      "戻り値": { "result": "選んだ手、評価値、節点数、深さ 1、info" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

  private:
    std::size_t k_{3};
    std::uint64_t seed_{1};
};

/*
{
  "責務": { "MedianScoreRandomEngine": "評価値の中央値から距離の近い K 手から一様に選ぶ（pure_median_score_random）" },
  "処理の規約": [
    "中央値は score_cp の降順で並べたときの (n-1)/2 番目の評価値（偶数個では下側の中央）",
    "距離は |score_cp - 中央値| の小さい順、同距離は順位の小さい方（並び順の先頭）を優先する",
    "尺度は cp の固定値（変換しない）"
  ],
  "フィールド": {
    "k": "選ぶ手の数。1 以上で、合法手数を超えると全手。既定 3 は #493 の初期値（個別 Issue 未定）",
    "seed": "乱数の種"
  }
}
*/
class MedianScoreRandomEngine final : public Engine {
  public:
    /*
    {
      "責務": { "MedianScoreRandomEngine": "K と種を受け取る" },
      "引数": {
        "k": "1 以上の個数",
        "seed": "乱数の種"
      },
      "エラー": { "std::invalid_argument": "k が 0 のとき" }
    }
    */
    explicit MedianScoreRandomEngine(std::size_t k = 3, std::uint64_t seed = 1);

    /*
    {
      "責務": { "name": "Registry の識別子を返す" },
      "戻り値": { "name": "pure_median_score_random" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "中央値に近い K 手から一様に選ぶ" },
      "引数": { "position": "根局面", "limits": "制限は使わない" },
      "戻り値": { "result": "選んだ手、評価値、節点数、深さ 1、info" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

  private:
    std::size_t k_{3};
    std::uint64_t seed_{1};
};

/*
{
  "責務": { "UctEngine": "Q+c√(ln N/n) の UCT で探索し、random rollout の結果から根の訪問数最大の手を選ぶ（pure_mcts_uct）" },
  "フィールド": {
    "exploration": "探索項の係数 c。既定 1.4 は UCT の一般的な初期値で、#493 の初期値（個別 Issue 未定）",
    "iterations": "node_limit が無いときの反復回数。既定 1000 は #493 の初期値（個別 Issue 未定）",
    "rollout_cap": "rollout の打ち切り手数。上限に達したら引き分け（0）。既定 200 は #493 の初期値",
    "seed": "rollout の乱数の種"
  },
  "補足": ["未訪問の手を先に 1 回ずつ試し、rollout は一様なランダム手で終局まで行う"]
}
*/
class UctEngine final : public Engine {
  public:
    explicit UctEngine(double exploration = 1.4, std::size_t iterations = 1000, std::size_t rollout_cap = 200,
                       std::uint64_t seed = 1);

    /*
    {
      "責務": { "name": "Registry の識別子を返す" },
      "戻り値": { "name": "pure_mcts_uct" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "UCT の反復を行い、根の訪問数最大の手を返す" },
      "処理": [
        "選択: 未訪問の手があれば先に展開し、なければ Q+c√(ln N/n) が最大の子へ進む",
        "rollout: 一様なランダム手で終局または rollout_cap まで進め、結果を根の手番の符号で集計する",
        "time_limit を超えたら反復を止める"
      ],
      "引数": {
        "position": "根局面",
        "limits": "node_limit があれば反復回数に使う。time_limit は経過時間の上限"
      },
      "戻り値": { "result": "訪問数最大の手、平均報酬から換算した評価値、節点数（反復数）、深さ（木の最大深さ）、info" },
      "エラー": { "std::invalid_argument": "exploration が負、または有限でないとき" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

  private:
    double exploration_{1.4};
    std::size_t iterations_{1000};
    std::size_t rollout_cap_{200};
    std::uint64_t seed_{1};
};

/*
{
  "責務": { "ProofNumberEngine": "根側の勝ちを証明数探索（PNS）で証明し、証明できたときだけ証明された手を返す。証明できなければ静的評価の手に fallback する（Issue #493）" },
  "処理": [
    "OR 節点（根側の手番）は pn の最小、AND 節点は pn の和で逆伝播する（dn は逆）",
    "終局は Core の終端判定で確定し、千日手・持将棋は証明失敗として扱う",
    "深さの上限に達した節点は展開せず未確定の葉として扱う。そこで探索を止める",
    "証明の後に、証明木の検査（子の数と終端の再判定）を行う"
  ],
  "フィールド": {
    "max_expansions": "展開数の既定の上限（#493 の初期値。個別 Issue 未定）",
    "max_depth": "木の深さの既定の上限（#493 の初期値。個別 Issue 未定）"
  },
  "補足": ["決定的な探索で、乱数は使わない。証明できた根の手の評価値は kMateScore とする"]
}
*/
class ProofNumberEngine final : public Engine {
  public:
    explicit ProofNumberEngine(std::size_t max_expansions = 1000, unsigned max_depth = 8);

    /*
    {
      "責務": { "name": "Registry の識別子を返す" },
      "戻り値": { "name": "pure_proof_number_search" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "証明数探索で根側の勝ちを証明し、証明された手か、評価による fallback の手を返す" },
      "処理": [
        "根が終局なら停止理由 terminal を返す。合法手が無ければ no_move_result を返す",
        "展開数・時間・深さの上限まで、最も証明しやすい葉を 1 つ展開し、逆伝播する",
        "根が証明されて検査が通れば、証明された子の手を返す（score_cp は kMateScore）",
        "証明されない、または反証されたら、静的評価（EvaluationEngine）の手を返す"
      ],
      "引数": {
        "position": "根局面",
        "limits": "node_limit は展開数の上限を狭める。depth_limit は木の深さの上限を狭める。time_limit は経過時間の上限"
      },
      "戻り値": { "result": "手、評価値、節点数（展開数と fallback の節点数の和）、深さ、info（停止理由と検査の結果）" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

  private:
    std::size_t max_expansions_{1000};
    unsigned max_depth_{8};
};

/*
{
  "責務": { "RandomBranchPointEngine": "固定深さの negamax で根の最善手を選ぶ。指定した ply の節点だけは、子を seed 付きの一様抽出で選ぶ（pure_random_branch_point）" },
  "フィールド": {
    "depth": "深さ上限。既定 2 は仮の値（#493）。depth_limit があればそちらを優先する",
    "branch_ply": "抽出を行う ply（根からの手数、1 以上）。既定 1 は仮の値（#493）",
    "seed": "乱数の種。search のたびに同じ種から始める。既定 1 は仮の値（#493）"
  },
  "補足": [
    "根（ply 0）は抽出せず、常に最大の値で選ぶ。根選択と分岐の抽出を区別するための規則",
    "抽出の対象は、ply が branch_ply に等しく、残りの深さが 1 以上の節点"
  ]
}
*/
class RandomBranchPointEngine final : public Engine {
  public:
    /*
    {
      "責務": { "RandomBranchPointEngine": "深さ、抽出する ply、種を受け取る" },
      "引数": {
        "depth": "深さ上限（0 は 1 として扱う）",
        "branch_ply": "抽出する ply（1 以上）",
        "seed": "乱数の種"
      },
      "エラー": { "std::invalid_argument": "branch_ply が 0 のとき（根は抽出しないため）" }
    }
    */
    explicit RandomBranchPointEngine(unsigned depth = 2, unsigned branch_ply = 1, std::uint64_t seed = 1);

    /*
    {
      "責務": { "name": "Registry の識別子を返す" },
      "戻り値": { "name": "pure_random_branch_point" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "根は最大の値で選び、branch_ply の節点だけ seed 付きの一様抽出で子を選ぶ" },
      "処理": [
        "根の合法手ごとに、子の negamax を評価して最大の手を選ぶ（同点は列挙順の先頭）",
        "子の探索で ply が branch_ply に等しい節点では、合法手を Rng で一様に 1 手選び、その手の値を使う",
        "Rng は search の開始時に seed から作り直すため、同じ局面と seed なら同じ結果になる"
      ],
      "引数": {
        "position": "根局面",
        "limits": "depth_limit があれば深さに使う。node_limit は節点数の上限としては使わない（深さ固定）"
      },
      "戻り値": { "result": "最善手、評価値、節点数、深さ、info（branch_ply を含む）" },
      "副作用": { "なし": "Engine の状態は変えない" },
      "補足": ["根が終局のときは停止理由 terminal、合法手が無いときは no_move_result を返す"]
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

  private:
    unsigned depth_{2};
    unsigned branch_ply_{1};
    std::uint64_t seed_{1};
};

} // namespace kadoka::shogi::pure_candidates
