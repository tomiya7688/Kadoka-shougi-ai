#include "kadoka/symmetry/index_symmetry.hpp"

#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::symmetry {
namespace {

// 格子の一辺の上限（将棋盤の一辺。既存のシーソーと揃える）
constexpr std::size_t kMaxSide = 9;

/*
{
  "責務": {
    "check_side": "格子の一辺（幅または高さ）が 1 以上 kMaxSide 以下かを検査する"
  },
  "処理": [
    "1: 値が 1 以上 kMaxSide 以下か確かめる"
  ],
  "引数": {
    "side": "検査する一辺の長さ",
    "name": "エラー文に出す名前（width または height）"
  },
  "戻り値": [
    "なし"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "範囲外なら std::invalid_argument"
  ]
}
*/
void check_side(std::size_t side, const char* name) {
    if (side < 1 || side > kMaxSide) {
        throw std::invalid_argument(std::string(name) + " は 1 以上 9 以下であること");
    }
}

} // namespace

void validate_permutation(const std::vector<std::size_t>& image) {
    // 長さ0の並びは対称変換として扱わない
    if (image.empty()) {
        throw std::invalid_argument("対称変換の長さは1以上であること");
    }
    // 写し先が範囲内か、同じ写し先が重なっていないかを記録する
    std::vector<bool> seen(image.size(), false);
    for (std::size_t target : image) {
        if (target >= image.size()) {
            throw std::invalid_argument("写し先が対称変換の範囲外です");
        }
        if (seen[target]) {
            throw std::invalid_argument("同じ写し先が重複しています");
        }
        seen[target] = true;
    }
}

IndexPermutation make_symmetry(std::vector<std::size_t> image) {
    validate_permutation(image);
    IndexPermutation result;
    result.image = std::move(image);
    return result;
}

IndexPermutation make_left_right_mirror(std::size_t width, std::size_t height) {
    check_side(width, "width");
    check_side(height, "height");
    IndexPermutation result;
    result.image.resize(width * height);
    // 各段の中で筋 x を width-1-x へ写す
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            result.image[y * width + x] = y * width + (width - 1 - x);
        }
    }
    return result;
}

IndexPermutation inverse(const IndexPermutation& permutation) {
    validate_permutation(permutation.image);
    IndexPermutation result;
    result.image.resize(permutation.image.size());
    // 写し先から元の添字を引けるように逆に入れる
    for (std::size_t index = 0; index < permutation.image.size(); ++index) {
        result.image[permutation.image[index]] = index;
    }
    return result;
}

} // namespace kadoka::symmetry
