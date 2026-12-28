#pragma once

// {
//   責務: [参照実装が使う primitive 形状（sphere・box・capsule）の接触判定を提供する],
//   依存: [physics_contract]
// }

#include "kadoka/physics/physics_contract.hpp"

#include <optional>

namespace kadoka::physics {

/* { "責務": { "Contact": "2つの剛体の重なりを表す" }, "フィールド": { "normal": "a から b へ向く単位法線", "depth": "重なりの深さ（m）" } } */
struct Contact {
    Vec3 normal;
    double depth = 0.0;
};

/* { "責務": "2つの剛体の接触を求める", "処理": ["外接球で離れた組を除く", "球と capsule は線分と半径、box は有向箱として判定する"], "引数": { "a": "剛体", "b": "剛体" }, "戻り値": { "contact": "重なっていれば接触、なければ空" }, "副作用": {}, "エラー": {}, "補足": ["入力は validate_body を通った剛体とする"] } */
std::optional<Contact> find_contact(const PhysicsBodyDesc& a, const PhysicsBodyDesc& b);

/* { "責務": "剛体の中心から最下点までの鉛直距離を返す", "処理": ["向きを考慮して形状の y 方向の半幅を求める"], "引数": { "body": "剛体" }, "戻り値": { "extent": "鉛直方向の半幅（m）" }, "副作用": {}, "エラー": {}, "補足": [] } */
double vertical_extent(const PhysicsBodyDesc& body);

} // namespace kadoka::physics
