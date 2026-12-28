#pragma once

#include "kadoka/position.hpp"
#include "kadoka/weed/board_convnext.hpp"

#include <cstdint>
#include <vector>

namespace kadoka::weed {

/*
{
  "責務": {
    "kFeaturePlanes": "泉（#397）と共有する特徴量 shogi_resnet_features_v1 の面の数",
    "kPolicyActions": "泉（#397）と共有する行動符号化 shogi_action_v1 の番号の数",
    "kFeatureSchema": "特徴量の版の名前",
    "kActionSchema": "行動符号化の版の名前"
  },
  "処理": ["1: 共有契約の定数を公開する"],
  "引数": {},
  "戻り値": [],
  "補足": "正本は #397 の tools/crystal_slime（main 未統合）。番号の割り当てを変える時は版を上げる"
}
*/
inline constexpr uint32_t kFeaturePlanes = 43;
inline constexpr uint32_t kPolicyActions = 81 * 81 * 2 + 7 * 81;
inline constexpr const char* kFeatureSchema = "shogi_resnet_features_v1";
inline constexpr const char* kActionSchema = "shogi_action_v1";

/*
{
  "責務": {"encode_position": "局面を shogi_resnet_features_v1 の (43, 9, 9) 面にする"},
  "処理": [
    "1: 盤の駒を先手 0〜13、後手 14〜27 の面に置く（行は段、列は9筋から1筋）",
    "2: 持ち駒の枚数を18で割った定数面を 28〜41 に置く",
    "3: 先手番なら 42 の面を 1 にする"
  ],
  "引数": {"position": "局面"},
  "戻り値": "CHW の順の 43 x 81 個の値"
}
*/
std::vector<float> encode_position(const kadoka::shogi::Position& position);

/*
{
  "責務": {"action_index": "指し手を shogi_action_v1 の番号にする"},
  "処理": [
    "1: 駒打ちは 13122 + 駒の種類 x 81 + 打つ先にする",
    "2: 盤上の移動は (移動元 x 81 + 移動先) x 2 + 成り にする"
  ],
  "引数": {"move": "指し手（升は盤内であること）"},
  "戻り値": "0 以上 kPolicyActions 未満の番号",
  "エラー": "升や打つ駒が範囲外なら std::invalid_argument"
}
*/
uint32_t action_index(const kadoka::shogi::Move& move);

} // namespace kadoka::weed
