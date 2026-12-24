#include "kadoka/distribution_shift/heldout_families.hpp"

#include <algorithm>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::distribution_shift {
namespace {

/* {
  "責務": "識別子の一覧が空の識別子と重複を含まないことを確かめる",
  "処理": [
    "空の識別子があれば例外にする",
    "重複があれば例外にする"
  ],
  "引数": {
    "families": "検査する識別子の一覧",
    "role": "失敗時に表示する一覧の役割名"
  },
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "空の識別子または重複があれば invalid_argument を送出する"
  ]
} */
void require_unique_names(const std::vector<std::string>& families, const char* role) {
    std::set<std::string> seen;
    for (const std::string& name : families) {
        if (name.empty())
            throw std::invalid_argument(std::string(role) + " contains an empty family id");
        if (!seen.insert(name).second)
            throw std::invalid_argument(std::string(role) + " contains a duplicate family id: " + name);
    }
}

} // namespace

/* {
  "責務": "held-out 系統の分割が妥当であることを確かめる",
  "処理": [
    "held-out 一覧が空なら例外にする",
    "両一覧の識別子を重複と空文字で検査する",
    "両一覧に共通の識別子があれば例外にする"
  ],
  "引数": {
    "split": "検査する分割"
  },
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "不正な分割は invalid_argument を送出する"
  ]
} */
void validate_heldout_split(const HeldOutSplit& split) {
    if (split.heldout_families.empty())
        throw std::invalid_argument("held-out family list must not be empty");
    require_unique_names(split.train_families, "train_families");
    require_unique_names(split.heldout_families, "heldout_families");
    if (!find_heldout_leaks(split.train_families, split.heldout_families).empty())
        throw std::invalid_argument("a family is both trained and held out");
}

/* {
  "責務": "学習に使う系統の中に held-out の系統が混ざっているかを探す",
  "処理": [
    "held-out 一覧を集合にする",
    "学習の識別子のうち集合に含まれるものを重複なしで集める",
    "辞書順に並べて返す"
  ],
  "引数": {
    "training_families": "学習の入力に使う系統の識別子",
    "heldout_families": "held-out 系統の識別子"
  },
  "戻り値": {
    "leaks": "混ざっている held-out 系統の識別子"
  },
  "副作用": [],
  "エラー": []
} */
std::vector<std::string> find_heldout_leaks(std::span<const std::string> training_families,
                                            std::span<const std::string> heldout_families) {
    const std::set<std::string> heldout(heldout_families.begin(), heldout_families.end());
    std::set<std::string> leaks;
    for (const std::string& name : training_families) {
        if (heldout.count(name) != 0)
            leaks.insert(name);
    }
    return std::vector<std::string>(leaks.begin(), leaks.end());
}

} // namespace kadoka::distribution_shift
