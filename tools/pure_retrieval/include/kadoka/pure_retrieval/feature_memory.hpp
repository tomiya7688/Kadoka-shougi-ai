#pragma once

/*
{
  "責務": "類似局面検索（Retrieval-Augmented）のうち、特徴ベクトルの距離計算・上位k件の選択・検索要求と結果の検査という純粋部分を提供する（Issue #268）",
  "依存": "標準ライブラリのみ。盤面の特徴抽出（Core）と探索への接続は未実装（依存: Core / 探索。Issue #268）"
}
*/

#include <cstddef>
#include <vector>

namespace kadoka::pure_retrieval {

/*
{
  "責務": { "DistanceMetric": "特徴ベクトル同士の近さの測り方を表す" },
  "値": {
    "kInnerProduct": "内積の大きさを近さとする。距離は -内積 とし、小さいほど近い",
    "kEuclidean": "ユークリッド距離の二乗を距離とする。平方根を取らなくても順位が同じになる"
  },
  "補足": [
    "どちらの値も「距離の小さい順」で並べる。内積は符号を反転して扱う",
    "距離の計算式そのものは仕様が固まっていないため、Issue #268 の確定後に見直す"
  ]
}
*/
enum class DistanceMetric {
    kInnerProduct,
    kEuclidean,
};

/*
{
  "責務": { "SearchHit": "検索で得た1件の結果（登録順の番号と距離）を保持する" },
  "フィールド": {
    "index": "FeatureMemory に登録した順番（0始まり）",
    "distance": "検索要求との距離。DistanceMetric の定義に従う（小さいほど近い）"
  },
  "補足": [
    "検索結果は distance の小さい順、同点なら index の小さい順（登録順）に並ぶ"
  ]
}
*/
struct SearchHit {
    std::size_t index = 0;
    double distance = 0.0;
};

/*
{
  "責務": { "FeatureMemory": "次元を固定した特徴ベクトルを登録順に保持し、距離の近い順に上位k件を取り出す外部Memoryの純粋部分を提供する" },
  "処理": [
    "add で次元と有限値を検査してから登録し、登録順の番号を返す",
    "search で要求を検査し、全登録分の距離を計算して上位k件を選ぶ"
  ],
  "フィールド": {
    "dimension_": "登録する特徴ベクトルの次元数（0より大きい）",
    "features_": "登録済みの特徴ベクトル。登録順に並ぶ"
  },
  "補足": [
    "登録済みのベクトルは変更しない（追記のみ）",
    "検索は全件走査の線形探索である。近似検索の索引は未実装（Issue #268 の範囲外）"
  ]
}
*/
class FeatureMemory {
  public:
    /*
    {
      "責務": { "FeatureMemory": "次元数を固定して空のMemoryを作る" },
      "処理": ["次元数が0でないことを検査する", "空の登録一覧を作る"],
      "引数": { "dimension": "特徴ベクトルの次元数（1以上）" },
      "戻り値": { "memory": "空のMemory" },
      "副作用": { "なし": "" },
      "エラー": { "std::invalid_argument": "次元数が0" },
      "補足": ["次元数の上限は設けない（仕様が固まっていないため。Issue #268）"]
    }
    */
    explicit FeatureMemory(std::size_t dimension);

    /*
    {
      "責務": { "add": "特徴ベクトルを末尾に登録する" },
      "処理": [
        "次元数が固定次元と一致することを検査する",
        "全要素が有限値であることを検査する",
        "末尾に追加する"
      ],
      "引数": { "feature": "登録する特徴ベクトル（次元数が固定次元と一致し、全要素が有限）" },
      "戻り値": { "index": "登録順の番号（0始まり）" },
      "副作用": { "登録": "登録一覧に1件増える" },
      "エラー": { "std::invalid_argument": "次元数の不一致、または非有限値を含む" }
    }
    */
    std::size_t add(const std::vector<double>& feature);

    /*
    {
      "責務": { "search": "検索要求に近い登録済みベクトルを、距離の小さい順に上位k件返す" },
      "処理": [
        "検索要求を validate_search_request で検査する",
        "全登録分の距離を feature_distance で計算する",
        "距離の小さい順、同点は登録順で上位 min(k, 登録数) 件を選ぶ"
      ],
      "引数": {
        "query": "検索要求の特徴ベクトル（次元数が固定次元と一致し、全要素が有限）",
        "k": "取り出す件数（1以上）。登録数が k 未満なら登録数の件数を返す",
        "metric": "距離の測り方"
      },
      "戻り値": { "hits": "検索結果。distance の小さい順、同点は index の小さい順" },
      "副作用": { "なし": "" },
      "エラー": {
        "std::invalid_argument": "次元数の不一致、非有限値、k が 0",
        "std::range_error": "距離の計算結果が有限値にならない（オーバーフロー）"
      }
    }
    */
    [[nodiscard]] std::vector<SearchHit> search(const std::vector<double>& query, std::size_t k,
                                                DistanceMetric metric) const;

    /*
    {
      "責務": { "dimension": "固定次元数を返す" },
      "戻り値": { "dimension": "次元数" },
      "副作用": { "なし": "" }
    }
    */
    [[nodiscard]] std::size_t dimension() const noexcept;

    /*
    {
      "責務": { "size": "登録済みの特徴ベクトルの件数を返す" },
      "戻り値": { "size": "登録数" },
      "副作用": { "なし": "" }
    }
    */
    [[nodiscard]] std::size_t size() const noexcept;

  private:
    std::size_t dimension_;
    std::vector<std::vector<double>> features_;
};

/*
{
  "責務": { "feature_distance": "2つの特徴ベクトルの距離を指定の測り方で計算する" },
  "処理": [
    "kInnerProduct のときは -内積 を返す",
    "kEuclidean のときは各成分の差の二乗和を返す"
  ],
  "引数": {
    "lhs": "特徴ベクトル（次元数は rhs と一致すること）",
    "rhs": "特徴ベクトル（次元数は lhs と一致すること）",
    "metric": "距離の測り方"
  },
  "戻り値": { "distance": "距離（小さいほど近い）" },
  "副作用": { "なし": "" },
  "エラー": { "std::invalid_argument": "次元数が一致しない" },
  "補足": ["入力の有限性は検査しない。呼び出し側（FeatureMemory::search）で検査済みである前提"]
}
*/
[[nodiscard]] double feature_distance(const std::vector<double>& lhs, const std::vector<double>& rhs,
                                      DistanceMetric metric);

/*
{
  "責務": { "validate_search_request": "検索要求が次元・有限性・件数の条件を満たすかを検査する" },
  "処理": [
    "k が 1 以上であることを検査する",
    "query の次元数が dimension と一致することを検査する",
    "query の全要素が有限値であることを検査する"
  ],
  "引数": {
    "query": "検索要求の特徴ベクトル",
    "dimension": "Memory の固定次元数",
    "k": "取り出す件数"
  },
  "戻り値": { "なし": "条件を満たせば何もしない" },
  "副作用": { "なし": "" },
  "エラー": { "std::invalid_argument": "k が 0、次元数の不一致、または非有限値を含む" }
}
*/
void validate_search_request(const std::vector<double>& query, std::size_t dimension, std::size_t k);

/*
{
  "責務": { "verify_search_result": "検索結果が契約（件数・番号・有限性・順序）を満たすかを検査する" },
  "処理": [
    "件数が min(k, memory_size) と一致することを検査する",
    "各 index が memory_size 未満で、重複しないことを検査する",
    "各 distance が有限値で、distance の小さい順（同点は index の小さい順）に並ぶことを検査する"
  ],
  "引数": {
    "hits": "検証する検索結果",
    "k": "検索時に指定した件数（1以上）",
    "memory_size": "検索時点の登録数"
  },
  "戻り値": { "ok": "契約を満たせば true、満たさなければ false" },
  "副作用": { "なし": "" },
  "エラー": { "なし": "例外は投げず false を返す" }
}
*/
[[nodiscard]] bool verify_search_result(const std::vector<SearchHit>& hits, std::size_t k, std::size_t memory_size);

} // namespace kadoka::pure_retrieval
