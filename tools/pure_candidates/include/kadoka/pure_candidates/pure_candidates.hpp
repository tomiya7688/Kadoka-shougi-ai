#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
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
  "責務": { "RandomBranchPointEngine": "道筋の指定した ply だけ seed 付きの一様抽出を行い、それ以外は 1 手先の評価が最大の手で進む。根の手は道筋の最初の手とする（pure_random_branch_point）" },
  "処理": [
    "根から道筋を作る。各 ply で、branch_ply のときだけ合法手を一様に抽出し、それ以外は評価が最大の手を選ぶ",
    "branch_ply が 0 のときは根の手が一様抽出になる。1 以上のときは根の手は評価による選択になり、抽出は探索の途中で起きる（根選択と区別する）"
  ],
  "フィールド": {
    "branch_ply": "一様抽出を行う ply（0 始まり）。既定 1 は 仮の値（#493）（個別 Issue 未定）",
    "plies": "道筋の長さの上限。既定 4 は 仮の値（#493）（個別 Issue 未定）。depth_limit があればそちらで狭める",
    "seed": "乱数の種。search ごとに同じ種から始めるため、同じ局面と種なら同じ手を返す"
  },
  "補足": ["branch_ply が道筋の長さ以上のときは抽出が起きず、info に branch=none と書く"]
}
*/
class RandomBranchPointEngine final : public Engine {
  public:
    /*
    {
      "責務": { "RandomBranchPointEngine": "抽出の ply、道筋の長さ、乱数の種を設定する" },
      "引数": {
        "branch_ply": "一様抽出を行う ply（0 始まり）",
        "plies": "道筋の長さの上限。0 は std::invalid_argument",
        "seed": "乱数の種"
      },
      "副作用": { "例外": "plies が 0 のとき std::invalid_argument を投げる" }
    }
    */
    explicit RandomBranchPointEngine(unsigned branch_ply = 1, unsigned plies = 4, std::uint64_t seed = 1);

    /*
    {
      "責務": { "name": "Registry の識別子を返す" },
      "戻り値": { "name": "pure_random_branch_point" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "道筋を作り、その最初の手を根の手として返す" },
      "処理": [
        "各 ply で scored_root_moves により 1 手先の評価を求める。合法手が無ければ道筋を止める",
        "ply が branch_ply のときは seed 付きの一様抽出、それ以外は argmax_first を使う",
        "道筋の長さは plies と depth_limit の小さい方"
      ],
      "引数": {
        "position": "根局面",
        "limits": "depth_limit があれば道筋の長さを狭める。time_limit と node_limit は使わない（道筋は短く固定のため）"
      },
      "戻り値": { "result": "根の手、評価値（根の手の 1 手先評価）、節点数（評価した手の数の和）、道筋の長さ、info（branch=random か none）" },
      "補足": ["合法手が無いときは no_move_result を返す"]
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

  private:
    unsigned branch_ply_{1};
    unsigned plies_{4};
    std::uint64_t seed_{1};
};

/*
{
  "責務": { "CfrEngine": "根の合法手を行動とする regret matching を回し、平均戦略が最大の手を選ぶ（pure_cfr）。将棋の抽象化として、根の 1 手先の静的評価を固定の利得とし、相手の反応は扱わない" },
  "処理": [
    "各反復で、正の後悔に比例した戦略を作る（全部が 0 以下なら一様）",
    "利得から戦略の期待利得を引いた値を後悔に積み上げ、戦略を平均戦略に積算する",
    "平均戦略が最大の行動（同点は列挙順の先頭）を返す"
  ],
  "フィールド": { "iterations": "反復数。既定 1000 は 仮の値（#493）（個別 Issue 未定）" },
  "補足": [
    "利得は反復の間で変わらないため、後悔は最善の手へ集まる。相手の情報集合を持つ本来の CFR は扱わない（将棋の抽象化を明示する）",
    "決定的な計算で、乱数は使わない"
  ]
}
*/
class CfrEngine final : public Engine {
  public:
    /*
    {
      "責務": { "CfrEngine": "反復数を設定する" },
      "引数": { "iterations": "反復数。0 は std::invalid_argument" },
      "副作用": { "例外": "iterations が 0 のとき std::invalid_argument を投げる" }
    }
    */
    explicit CfrEngine(std::size_t iterations = 1000);

    /*
    {
      "責務": { "name": "Registry の識別子を返す" },
      "戻り値": { "name": "pure_cfr" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "根の合法手で regret matching を反復し、平均戦略が最大の手を返す" },
      "処理": [
        "利得は scored_root_moves の score_cp（指した側から見た 1 手先の静的評価）",
        "反復の戦略と平均戦略は、後悔の正の部分から作る"
      ],
      "引数": { "position": "根局面", "limits": "制限は使わない（反復数で固定のため）" },
      "戻り値": { "result": "平均戦略が最大の手、その 1 手先評価、節点数（合法手の数）、深さ 1、info（反復数）" },
      "補足": ["合法手が無いときは no_move_result を返す"]
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

  private:
    std::size_t iterations_{1000};
};

/*
{
  "責務": { "GpOp": "GP の式木の節の演算を表す。すべての演算は数値（double）を受け取り、数値を返す" },
  "補足": [
    "型は数値だけを持つ。論理型は持たない（個別 Issue 未定のため、#493 の初期値）",
    "Feature は feature、Constant は constant を値とする葉。その他は children の 2 つを使う"
  ]
}
*/
enum class GpOp : std::uint8_t {
    Feature,
    Constant,
    Add,
    Sub,
    Mul,
    ProtectedDiv,
    Min,
    Max,
};

/*
{
  "責務": { "GpFeature": "式木の葉で参照する局面の特徴を表す。手番側から見た値" },
  "補足": ["MaterialDiff は static_evaluate（駒価値の差）、Mobility は手番側の合法手の数"]
}
*/
enum class GpFeature : std::uint8_t {
    MaterialDiff,
    Mobility,
};

/*
{
  "責務": { "GpExpr": "型付き（数値型）の式木を表す。進化と評価の単位" },
  "フィールド": {
    "op": "節の演算",
    "feature": "op が Feature のときの特徴",
    "constant": "op が Constant のときの定数（cp）",
    "children": "子の式。二項演算は 2 つ、葉は空"
  },
  "補足": ["保護演算（ProtectedDiv）は除数が 0 に近いとき 1 を返し、非有限値を作らない（#493 の規約）"]
}
*/
struct GpExpr {
    GpOp op{GpOp::Feature};
    GpFeature feature{GpFeature::MaterialDiff};
    double constant{0.0};
    std::vector<GpExpr> children{};
};

/*
{
  "責務": { "gp_evaluate": "式木を局面（手番側から見た値）で評価する" },
  "処理": ["葉は特徴または定数、節は子の値で演算する", "特徴は局面から一度だけ計算する"],
  "引数": { "expr": "式木", "position": "評価する局面" },
  "戻り値": { "value": "式の値（double）" }
}
*/
[[nodiscard]] double gp_evaluate(const GpExpr& expr, const Position& position);

/*
{
  "責務": { "gp_champion": "固定の Champion の式を返す。既定は駒価値の差（MaterialDiff）の 1 つの葉" },
  "戻り値": { "expr": "固定の式木" },
  "補足": ["進化で得た式を使うときは、その式を GpEvaluatorEngine に渡す（Champion の固定は呼び出し側）"]
}
*/
[[nodiscard]] GpExpr gp_champion();

/*
{
  "責務": { "gp_depth": "式木の深さを返す。葉だけなら 1" },
  "引数": { "expr": "式木" },
  "戻り値": { "depth": "根から最も深い葉までの節の数" }
}
*/
[[nodiscard]] unsigned gp_depth(const GpExpr& expr);

/*
{
  "責務": { "gp_random_tree": "深さ max_depth 以下の式木を、乱数で作る" },
  "処理": ["各節で、確率 1/3 で葉、それ以外は二項演算を作る", "葉は特徴か定数（範囲 ±500 cp。仮の値（#493））"],
  "引数": { "rng": "乱数源（状態を進める）", "max_depth": "深さの上限。1 以上" },
  "戻り値": { "expr": "作った式木" },
  "エラー": { "std::invalid_argument": "max_depth が 0 のとき" }
}
*/
[[nodiscard]] GpExpr gp_random_tree(Rng& rng, unsigned max_depth);

/*
{
  "責務": { "GpEvolutionResult": "進化の結果（最良の式、その fitness、世代ごとの最良の fitness）を保持する" },
  "フィールド": {
    "best": "最終の最良の式",
    "best_fitness": "最良の式の fitness（小さいほど良い）",
    "history": "世代 0 から最後の世代までの最良の fitness（非増加）"
  }
}
*/
struct GpEvolutionResult {
    GpExpr best{};
    double best_fitness{0.0};
    std::vector<double> history{};
};

/*
{
  "責務": { "gp_evolve": "固定の seed と予算で、式木の集団を進化させる（変異・交叉・トーナメント選択・精英保存）" },
  "処理": [
    "初期集団を gp_random_tree で作る（深さは max_depth 以下）",
    "各世代で最良の式を次の世代へ残し、残りは変異（確率 1/2）か交叉で作る",
    "深さが max_depth を超えた子は捨て、親を残す",
    "非有限の fitness は +∞ として扱う"
  ],
  "引数": {
    "seed": "乱数の種。同じ種と同じ fitness なら同じ結果を返す",
    "fitness": "式を受け取り、小さいほど良い値を返す。学習データの分割は呼び出し側が行う（heldout を fitness に入れない）",
    "population": "集団の大きさ。0 は std::invalid_argument",
    "generations": "世代数",
    "max_depth": "式木の深さの上限。0 は std::invalid_argument"
  },
  "戻り値": { "result": "最良の式、その fitness、世代ごとの最良 fitness" },
  "補足": ["精英保存により history は非増加になる。予算（fitness の呼び出し回数）は population × (generations + 1) 以下"]
}
*/
[[nodiscard]] GpEvolutionResult gp_evolve(std::uint64_t seed, const std::function<double(const GpExpr&)>& fitness,
                                          std::size_t population, std::size_t generations, unsigned max_depth);

/*
{
  "責務": { "GpEvaluatorEngine": "固定の Champion の式で各合法手の後継局面を評価し、負の評価が最大の手を選ぶ（pure_genetic_programming_evaluator）" },
  "フィールド": { "champion": "固定の式木。構築時に与え、探索中は変えない" },
  "補足": ["既定の Champion は gp_champion（駒価値の差）で、EvaluationEngine と同じ手を選ぶ（テストで確かめる）"]
}
*/
class GpEvaluatorEngine final : public Engine {
  public:
    /*
    {
      "責務": { "GpEvaluatorEngine": "固定の Champion の式を設定する" },
      "引数": { "champion": "固定の式木" }
    }
    */
    explicit GpEvaluatorEngine(GpExpr champion = gp_champion());

    /*
    {
      "責務": { "name": "Registry の識別子を返す" },
      "戻り値": { "name": "pure_genetic_programming_evaluator" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "各合法手の後継局面を Champion で評価し、負の評価が最大の手を選ぶ" },
      "引数": { "position": "根局面", "limits": "制限は使わない（1 手評価のため）" },
      "戻り値": { "result": "選んだ手、評価値（負の Champion の値を cp に丸めた値）、節点数（合法手の数）、深さ 1、info" },
      "補足": ["同点は列挙順の先頭を選ぶ。合法手が無いときは no_move_result を返す"]
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

  private:
    GpExpr champion_{};
};

/*
{
  "責務": { "TdLambdaEngine": "V(s) を eligibility trace 付きの TD(λ) で学習し、1 手先の -V(後継) が最大の手を選ぶ（pure_td_lambda）" },
  "処理": [
    "手番の符号を揃えるため、trace の減衰は -γλ とする（相手の手番の価値は負で結ぶ）",
    "終局の結果は、最後の局面の手番側から見た値として与える。終局で trace を捨てる（reset）"
  ],
  "フィールド": {
    "alpha": "学習率（0 より大きく 1 以下）。既定 0.1 は 仮の値（#493）",
    "gamma": "割引率（0 以上 1 以下）。既定 0.99 は 仮の値（#493）",
    "lambda": "trace の減衰（0 以上 1 以下）。既定 0.8 は 仮の値（#493）",
    "values_": "局面の key（SFEN の盤・手番・持ち駒）から V(s) への表。未知の局面は 0"
  },
  "補足": ["探索中は表を変えない（固定 checkpoint）。学習は learn_episode で行い、対局単位のデータ分割は呼び出し側が行う"]
}
*/
class TdLambdaEngine final : public Engine {
  public:
    /*
    {
      "責務": { "TdLambdaEngine": "学習率・割引率・trace の減衰を設定する" },
      "引数": { "alpha": "学習率", "gamma": "割引率", "lambda": "trace の減衰" },
      "副作用": { "例外": "範囲外の値は std::invalid_argument を投げる" }
    }
    */
    explicit TdLambdaEngine(double alpha = 0.1, double gamma = 0.99, double lambda = 0.8);

    /*
    {
      "責務": { "name": "Registry の識別子を返す" },
      "戻り値": { "name": "pure_td_lambda" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "各合法手の後継局面の -V を比べ、最大の手を選ぶ" },
      "引数": { "position": "根局面", "limits": "制限は使わない（1 手評価のため）" },
      "戻り値": { "result": "選んだ手、評価値 0、節点数（合法手の数）、深さ 1、info（選んだ手の V）" },
      "補足": ["合法手が無いときは no_move_result を返す。同点は列挙順の先頭"]
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    /*
    {
      "責務": { "learn_episode": "1 対局分の局面列と終局の結果で、V の表を TD(λ) で更新する" },
      "処理": [
        "各 ply で trace を -γλ 倍に減衰し、その局面の trace を 1 増やす",
        "TD 誤差は δ = 報酬 − γ·V(次の局面) − V(現在) とする（最後の局面の次は終局として V=0、報酬は outcome）",
        "trace が 0 でない局面の V を α·δ·trace だけ更新する"
      ],
      "引数": {
        "states": "対局中に手番側が指した局面の列（時系列）。空なら何もしない",
        "outcome": "最後の局面の手番側から見た終局の結果（勝ち 1、負け −1、引き分け 0 など）。有限値のみ"
      },
      "副作用": { "values_": "状態の V を更新する。trace は対局ごとに捨てる（終局の reset）" },
      "エラー": { "std::invalid_argument": "outcome が有限でないとき" }
    }
    */
    void learn_episode(const std::vector<Position>& states, double outcome);

    /*
    {
      "責務": { "value": "局面の V(s) を返す（手番側から見た値）" },
      "引数": { "position": "局面" },
      "戻り値": { "value": "表にあれば V、無ければ 0" }
    }
    */
    [[nodiscard]] double value(const Position& position) const;

  private:
    double alpha_{0.1};
    double gamma_{0.99};
    double lambda_{0.8};
    std::unordered_map<std::string, double> values_{};
};

/*
{
  "責務": { "QLearningEngine": "Q(s,a) を報酬と次の局面の負の max Q で更新し、合法手の中で Q が最大の手を選ぶ（pure_q_learning）" },
  "処理": [
    "更新の目標は 報酬 − γ·max_{a'} Q(s',a')。max は s' の合法手だけに限る（合法 mask）",
    "s' が終局（合法手が無い、または nullptr）のときは目標を報酬だけにする"
  ],
  "フィールド": {
    "alpha": "学習率（0 より大きく 1 以下）。既定 0.1 は 仮の値（#493）",
    "gamma": "割引率（0 以上 1 以下）。既定 0.99 は 仮の値（#493）",
    "table_": "局面の key と手の key の組から Q の値への表。未知は 0"
  },
  "補足": ["探索中は表を変えない（固定 checkpoint）。学習は update で行う"]
}
*/
class QLearningEngine final : public Engine {
  public:
    /*
    {
      "責務": { "QLearningEngine": "学習率と割引率を設定する" },
      "引数": { "alpha": "学習率", "gamma": "割引率" },
      "副作用": { "例外": "範囲外の値は std::invalid_argument を投げる" }
    }
    */
    explicit QLearningEngine(double alpha = 0.1, double gamma = 0.99);

    /*
    {
      "責務": { "name": "Registry の識別子を返す" },
      "戻り値": { "name": "pure_q_learning" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "合法手の中で Q(s,a) が最大の手を選ぶ" },
      "引数": { "position": "根局面", "limits": "制限は使わない" },
      "戻り値": { "result": "選んだ手、評価値 0、節点数（合法手の数）、深さ 0、info（選んだ手の Q）" },
      "補足": ["合法手が無いときは no_move_result を返す。同点は列挙順の先頭"]
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    /*
    {
      "責務": { "update": "1 手分の遷移で Q(s,a) を Q-learning の式で更新する" },
      "処理": ["Q ← Q + α·(目標 − Q)、目標 = 報酬 − γ·max Q(次, ·)（次が終局なら報酬のみ）"],
      "引数": {
        "state": "行動前の局面",
        "move": "行動した手（state の合法手）",
        "reward": "この遷移の報酬（有限値）",
        "next": "行動後の局面。終局のときは nullptr"
      },
      "副作用": { "table_": "Q(state, move) を更新する" },
      "エラー": { "std::invalid_argument": "reward が有限でないとき" }
    }
    */
    void update(const Position& state, const Move& move, double reward, const Position* next);

    /*
    {
      "責務": { "q_value": "Q(s,a) を返す" },
      "引数": { "state": "局面", "move": "手" },
      "戻り値": { "value": "表にあれば Q、無ければ 0" }
    }
    */
    [[nodiscard]] double q_value(const Position& state, const Move& move) const;

  private:
    double alpha_{0.1};
    double gamma_{0.99};
    std::unordered_map<std::string, double> table_{};
};

/*
{
  "責務": { "SarsaEngine": "実際に選んだ次の手の Q を目標にする SARSA で Q を更新し、episode の中では方策を固定して選ぶ（pure_sarsa）" },
  "処理": [
    "更新の目標は 報酬 − γ·Q(次, 次に選んだ手)。次の手は呼び出し側が実際に選んだ手を渡す",
    "探索で使う方策は begin_episode の時点の表の写しで、学習中に変えない（episode 内の方策固定）"
  ],
  "フィールド": {
    "alpha": "学習率（0 より大きく 1 以下）。既定 0.1 は 仮の値（#493）",
    "gamma": "割引率（0 以上 1 以下）。既定 0.99 は 仮の値（#493）",
    "table_": "学習中の Q の表",
    "policy_": "begin_episode で写した方策の表"
  },
  "補足": ["begin_episode を呼ぶ前の方策は全て 0 の表で、合法手の最初の手を選ぶ"]
}
*/
class SarsaEngine final : public Engine {
  public:
    /*
    {
      "責務": { "SarsaEngine": "学習率と割引率を設定する" },
      "引数": { "alpha": "学習率", "gamma": "割引率" },
      "副作用": { "例外": "範囲外の値は std::invalid_argument を投げる" }
    }
    */
    explicit SarsaEngine(double alpha = 0.1, double gamma = 0.99);

    /*
    {
      "責務": { "name": "Registry の識別子を返す" },
      "戻り値": { "name": "pure_sarsa" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "方策の写しで、合法手の中で Q が最大の手を選ぶ" },
      "引数": { "position": "根局面", "limits": "制限は使わない" },
      "戻り値": { "result": "選んだ手、評価値 0、節点数（合法手の数）、深さ 0、info（選んだ手の Q）" },
      "補足": ["合法手が無いときは no_move_result を返す。同点は列挙順の先頭"]
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    /*
    {
      "責務": { "begin_episode": "学習中の表を方策の写しとして固定する" },
      "副作用": { "policy_": "table_ の写しに置き換える" }
    }
    */
    void begin_episode();

    /*
    {
      "責務": { "update": "1 手分の遷移で SARSA の式により Q(s,a) を更新する" },
      "処理": ["Q ← Q + α·(目標 − Q)、目標 = 報酬 − γ·Q(次, 次の手)。次が終局のときは報酬のみ"],
      "引数": {
        "state": "行動前の局面",
        "move": "行動した手",
        "reward": "報酬（有限値）",
        "next": "行動後の局面。終局のときは nullptr",
        "next_move": "次に実際に選んだ手。next が nullptr のときは nullptr、そうでなければ必須"
      },
      "副作用": { "table_": "Q(state, move) を更新する" },
      "エラー": { "std::invalid_argument": "reward が有限でないとき、または next と next_move の一方だけを与えたとき" }
    }
    */
    void update(const Position& state, const Move& move, double reward, const Position* next, const Move* next_move);

    /*
    {
      "責務": { "q_value": "学習中の表の Q(s,a) を返す" },
      "引数": { "state": "局面", "move": "手" },
      "戻り値": { "value": "表にあれば Q、無ければ 0" }
    }
    */
    [[nodiscard]] double q_value(const Position& state, const Move& move) const;

  private:
    double alpha_{0.1};
    double gamma_{0.99};
    std::unordered_map<std::string, double> table_{};
    std::unordered_map<std::string, double> policy_{};
};

} // namespace kadoka::shogi::pure_candidates
