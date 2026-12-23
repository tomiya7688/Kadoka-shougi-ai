#include "kadoka/pure_retrieval/feature_memory.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::pure_retrieval {

namespace {

/*
{
  "責務": { "all_finite": "全要素が有限値（NaN と無限大を含まない）かを返す" },
  "引数": { "values": "検査するベクトル" },
  "戻り値": { "finite": "全要素が有限なら true" },
  "副作用": { "なし": "" }
}
*/
bool all_finite(const std::vector<double>& values) {
    return std::all_of(values.begin(), values.end(), [](double value) { return std::isfinite(value); });
}

/*
{
  "責務": { "require_dimension": "ベクトルの次元数が期待値と一致しない場合に invalid_argument を投げる" },
  "引数": {
    "values": "検査するベクトル",
    "dimension": "期待する次元数",
    "name": "エラー文に出す呼び名"
  },
  "戻り値": { "なし": "一致すれば何もしない" },
  "副作用": { "なし": "" },
  "エラー": { "std::invalid_argument": "次元数が一致しない" }
}
*/
void require_dimension(const std::vector<double>& values, std::size_t dimension, const char* name) {
    if (values.size() != dimension) {
        throw std::invalid_argument(std::string(name) + " の次元数が Memory の次元数と一致しません");
    }
}

} // namespace

FeatureMemory::FeatureMemory(std::size_t dimension) : dimension_(dimension) {
    // 次元0のベクトルは距離を定義できないため拒否する。
    if (dimension_ == 0) {
        throw std::invalid_argument("次元数は1以上である必要があります");
    }
}

std::size_t FeatureMemory::add(const std::vector<double>& feature) {
    require_dimension(feature, dimension_, "登録ベクトル");
    if (!all_finite(feature)) {
        throw std::invalid_argument("登録ベクトルに非有限値が含まれています");
    }
    features_.push_back(feature);
    return features_.size() - 1;
}

std::vector<SearchHit> FeatureMemory::search(const std::vector<double>& query, std::size_t k,
                                             DistanceMetric metric) const {
    validate_search_request(query, dimension_, k);

    // 登録順に全件の距離を計算する。index は登録順と一致する。
    std::vector<SearchHit> hits;
    hits.reserve(features_.size());
    for (std::size_t index = 0; index < features_.size(); ++index) {
        const double distance = feature_distance(query, features_[index], metric);
        // オーバーフローで非有限になった距離は順位を決められないため拒否する。
        if (!std::isfinite(distance)) {
            throw std::range_error("距離の計算結果が有限値になりません（オーバーフロー）");
        }
        hits.push_back(SearchHit{index, distance});
    }

    // 距離の小さい順、同点は登録順（index の小さい順）で並べ、上位 k 件を残す。
    const std::size_t count = std::min(k, hits.size());
    std::partial_sort(hits.begin(), hits.begin() + static_cast<std::ptrdiff_t>(count), hits.end(),
                      [](const SearchHit& lhs, const SearchHit& rhs) {
                          if (lhs.distance != rhs.distance) {
                              return lhs.distance < rhs.distance;
                          }
                          return lhs.index < rhs.index;
                      });
    hits.resize(count);
    return hits;
}

std::size_t FeatureMemory::dimension() const noexcept {
    return dimension_;
}

std::size_t FeatureMemory::size() const noexcept {
    return features_.size();
}

double feature_distance(const std::vector<double>& lhs, const std::vector<double>& rhs, DistanceMetric metric) {
    require_dimension(rhs, lhs.size(), "比較ベクトル");

    double accumulated = 0.0;
    if (metric == DistanceMetric::kInnerProduct) {
        // 内積は大きいほど近いので、符号を反転して「小さいほど近い」に揃える。
        for (std::size_t i = 0; i < lhs.size(); ++i) {
            accumulated += lhs[i] * rhs[i];
        }
        return -accumulated;
    }
    // ユークリッド距離の二乗（平方根を取らず順位を保つ）。
    for (std::size_t i = 0; i < lhs.size(); ++i) {
        const double difference = lhs[i] - rhs[i];
        accumulated += difference * difference;
    }
    return accumulated;
}

void validate_search_request(const std::vector<double>& query, std::size_t dimension, std::size_t k) {
    if (k == 0) {
        throw std::invalid_argument("取り出す件数 k は1以上である必要があります");
    }
    require_dimension(query, dimension, "検索ベクトル");
    if (!all_finite(query)) {
        throw std::invalid_argument("検索ベクトルに非有限値が含まれています");
    }
}

bool verify_search_result(const std::vector<SearchHit>& hits, std::size_t k, std::size_t memory_size) {
    if (k == 0) {
        return false;
    }
    // 件数は登録数と k の小さい方と一致しなければならない。
    if (hits.size() != std::min(k, memory_size)) {
        return false;
    }
    for (std::size_t i = 0; i < hits.size(); ++i) {
        if (hits[i].index >= memory_size || !std::isfinite(hits[i].distance)) {
            return false;
        }
        // 同じ番号が2回現れる結果は契約違反とする。
        for (std::size_t j = 0; j < i; ++j) {
            if (hits[j].index == hits[i].index) {
                return false;
            }
        }
        if (i > 0) {
            const SearchHit& previous = hits[i - 1];
            // 距離の小さい順、同点は index の小さい順になっていなければならない。
            if (hits[i].distance < previous.distance) {
                return false;
            }
            if (hits[i].distance == previous.distance && hits[i].index < previous.index) {
                return false;
            }
        }
    }
    return true;
}

} // namespace kadoka::pure_retrieval
