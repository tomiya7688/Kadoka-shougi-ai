#include "kadoka/physics/physics_collision.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace kadoka::physics {

namespace {

// 長さ 0 とみなす閾値（倍精度の丸め誤差より十分大きい値。#384）
constexpr double kEpsilon = 1e-9; // (#384)

// 線分と箱の最近点を探す三分探索の回数（区間幅が kEpsilon 未満になる回数。#384）
constexpr int kSearchIterations = 64; // (#384)

/* { "責務": "ベクトルの和を返す", "処理": ["成分ごとに足す"], "引数": { "a": "左辺", "b": "右辺" }, "戻り値": { "sum": "和" }, "副作用": {}, "エラー": {}, "補足": [] } */
Vec3 add(const Vec3& a, const Vec3& b) {
    return Vec3{a.x + b.x, a.y + b.y, a.z + b.z};
}

/* { "責務": "ベクトルの差を返す", "処理": ["成分ごとに引く"], "引数": { "a": "左辺", "b": "右辺" }, "戻り値": { "difference": "a - b" }, "副作用": {}, "エラー": {}, "補足": [] } */
Vec3 subtract(const Vec3& a, const Vec3& b) {
    return Vec3{a.x - b.x, a.y - b.y, a.z - b.z};
}

/* { "責務": "ベクトルを定数倍する", "処理": ["成分ごとに掛ける"], "引数": { "v": "ベクトル", "s": "倍率" }, "戻り値": { "scaled": "定数倍" }, "副作用": {}, "エラー": {}, "補足": [] } */
Vec3 scale(const Vec3& v, double s) {
    return Vec3{v.x * s, v.y * s, v.z * s};
}

/* { "責務": "内積を返す", "処理": ["成分の積を足す"], "引数": { "a": "左辺", "b": "右辺" }, "戻り値": { "dot": "内積" }, "副作用": {}, "エラー": {}, "補足": [] } */
double dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

/* { "責務": "外積を返す", "処理": ["定義どおりに計算する"], "引数": { "a": "左辺", "b": "右辺" }, "戻り値": { "cross": "外積" }, "副作用": {}, "エラー": {}, "補足": [] } */
Vec3 cross(const Vec3& a, const Vec3& b) {
    return Vec3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

/* { "責務": { "Frame": "判定に使う形状の中心・軸・半幅・半径を保持する。球と capsule は y 軸の線分と半径で表す" }, "フィールド": { "center": "中心", "axes": "形状の x・y・z 軸", "half": "各軸の半幅", "radius": "丸みの半径" } } */
struct Frame {
    Vec3 center;
    std::array<Vec3, 3> axes;
    std::array<double, 3> half{};
    double radius = 0.0;
};

/* { "責務": "剛体を判定用の表現へ変換する", "処理": ["四元数を正規化して軸を作り、形状の半幅と半径を入れる"], "引数": { "body": "剛体" }, "戻り値": { "frame": "判定用の表現" }, "副作用": {}, "エラー": {}, "補足": ["validate_body がゼロ四元数を拒否する前提"] } */
Frame make_frame(const PhysicsBodyDesc& body) {
    const Quaternion& r = body.rotation;
    const double length = std::sqrt(r.x * r.x + r.y * r.y + r.z * r.z + r.w * r.w);
    const double x = r.x / length;
    const double y = r.y / length;
    const double z = r.z / length;
    const double w = r.w / length;
    Frame frame;
    frame.center = body.position;
    frame.axes = {Vec3{1.0 - 2.0 * (y * y + z * z), 2.0 * (x * y + w * z), 2.0 * (x * z - w * y)},
                  Vec3{2.0 * (x * y - w * z), 1.0 - 2.0 * (x * x + z * z), 2.0 * (y * z + w * x)},
                  Vec3{2.0 * (x * z + w * y), 2.0 * (y * z - w * x), 1.0 - 2.0 * (x * x + y * y)}};
    if (body.shape.kind == ShapeKind::kBox) {
        frame.half = {body.shape.half_extents.x, body.shape.half_extents.y, body.shape.half_extents.z};
    } else {
        frame.radius = body.shape.radius;
        frame.half[1] = body.shape.kind == ShapeKind::kCapsule ? body.shape.half_height : 0.0;
    }
    return frame;
}

/* { "責務": "剛体の中心から形状を包む半径を返す", "処理": ["形状の寸法から外接球の半径を求める"], "引数": { "shape": "形状" }, "戻り値": { "radius": "外接球の半径以上の値" }, "副作用": {}, "エラー": {}, "補足": ["離れた組を軸の計算なしで除くために使う"] } */
double bounding_radius(const ShapeDesc& shape) {
    if (shape.kind == ShapeKind::kBox) {
        return std::hypot(shape.half_extents.x, shape.half_extents.y, shape.half_extents.z);
    }
    return shape.radius + (shape.kind == ShapeKind::kCapsule ? shape.half_height : 0.0);
}

/* { "責務": "形状を軸へ射影した半幅を返す（丸みを除く）", "処理": ["各軸の半幅と内積の絶対値の積を足す"], "引数": { "f": "形状", "axis": "射影する単位軸" }, "戻り値": { "projection": "半幅" }, "副作用": {}, "エラー": {}, "補足": [] } */
double project(const Frame& f, const Vec3& axis) {
    double result = 0.0;
    for (std::size_t i = 0; i < 3; ++i) {
        result += f.half[i] * std::fabs(dot(f.axes[i], axis));
    }
    return result;
}

/* { "責務": "分離軸定理で2つの有向箱（半幅0を含む）の最小の重なりを求める", "処理": ["面の法線6本と辺の外積9本を調べ、重なりが最小の軸を選ぶ"], "引数": { "a": "形状", "b": "形状" }, "戻り値": { "contact": "分離軸があれば空、なければ最小の重なり" }, "副作用": {}, "エラー": {}, "補足": ["丸みの半径は呼び出し側が加える", "平行な辺の外積は長さ0なので飛ばす"] } */
std::optional<Contact> separating_axis(const Frame& a, const Frame& b) {
    const Vec3 offset = subtract(b.center, a.center);
    Contact best{Vec3{0.0, 1.0, 0.0}, std::numeric_limits<double>::infinity()};
    std::array<Vec3, 15> candidates;
    std::size_t count = 0;
    for (std::size_t i = 0; i < 3; ++i) {
        candidates[count++] = a.axes[i];
        candidates[count++] = b.axes[i];
        for (std::size_t j = 0; j < 3; ++j) {
            candidates[count++] = cross(a.axes[i], b.axes[j]);
        }
    }
    for (const Vec3& candidate : candidates) {
        const double length = std::sqrt(dot(candidate, candidate));
        if (length < kEpsilon) {
            continue;
        }
        const Vec3 axis = scale(candidate, 1.0 / length);
        const double distance = dot(offset, axis);
        const double overlap = project(a, axis) + project(b, axis) - std::fabs(distance);
        if (overlap < 0.0) {
            return std::nullopt;
        }
        if (overlap < best.depth) {
            best = Contact{distance < 0.0 ? scale(axis, -1.0) : axis, overlap};
        }
    }
    return best;
}

/* { "責務": "丸い形状（球・capsule）どうしの接触を求める", "処理": ["2つの線分の最近点を求め、距離と半径の和を比べる"], "引数": { "a": "形状", "b": "形状" }, "戻り値": { "contact": "接触または空" }, "副作用": {}, "エラー": {}, "補足": ["中心線が交わる時の法線は +y に固定する"] } */
std::optional<Contact> round_round(const Frame& a, const Frame& b) {
    const Vec3 da = scale(a.axes[1], 2.0 * a.half[1]);
    const Vec3 db = scale(b.axes[1], 2.0 * b.half[1]);
    const Vec3 pa = subtract(a.center, scale(a.axes[1], a.half[1]));
    const Vec3 pb = subtract(b.center, scale(b.axes[1], b.half[1]));
    const Vec3 r = subtract(pa, pb);
    const double aa = dot(da, da);
    const double bb = dot(db, db);
    const double fb = dot(db, r);
    double s = 0.0;
    double t = 0.0;
    if (aa <= kEpsilon) {
        t = bb <= kEpsilon ? 0.0 : std::clamp(fb / bb, 0.0, 1.0);
    } else if (bb <= kEpsilon) {
        s = std::clamp(-dot(da, r) / aa, 0.0, 1.0);
    } else {
        const double ab = dot(da, db);
        const double fa = dot(da, r);
        const double denominator = aa * bb - ab * ab;
        s = denominator > kEpsilon ? std::clamp((ab * fb - fa * bb) / denominator, 0.0, 1.0) : 0.0;
        t = (ab * s + fb) / bb;
        if (t < 0.0 || t > 1.0) {
            t = std::clamp(t, 0.0, 1.0);
            s = std::clamp((ab * t - fa) / aa, 0.0, 1.0);
        }
    }
    const Vec3 delta = subtract(add(pb, scale(db, t)), add(pa, scale(da, s)));
    const double distance = std::sqrt(dot(delta, delta));
    const double depth = a.radius + b.radius - distance;
    if (depth <= 0.0) {
        return std::nullopt;
    }
    return Contact{distance > kEpsilon ? scale(delta, 1.0 / distance) : Vec3{0.0, 1.0, 0.0}, depth};
}

/* { "責務": "丸い形状と箱の接触を求める", "処理": ["線分上で箱に最も近い点を三分探索する", "線分が箱の外なら最近点の距離で、内なら分離軸の重なりに半径を加えて判定する"], "引数": { "round": "球または capsule", "box": "箱" }, "戻り値": { "contact": "法線が丸い形状から箱へ向く接触、または空" }, "副作用": {}, "エラー": {}, "補足": ["点と箱の距離は線分上で凸なので三分探索が使える"] } */
std::optional<Contact> round_box(const Frame& round, const Frame& box) {
    const Vec3 start = subtract(round.center, scale(round.axes[1], round.half[1]));
    const Vec3 direction = scale(round.axes[1], 2.0 * round.half[1]);
    const auto to_box = [&](double t) {
        const Vec3 point = add(start, scale(direction, t));
        const Vec3 local = subtract(point, box.center);
        Vec3 closest = box.center;
        for (std::size_t i = 0; i < 3; ++i) {
            closest = add(closest, scale(box.axes[i], std::clamp(dot(local, box.axes[i]), -box.half[i], box.half[i])));
        }
        return subtract(closest, point);
    };
    double low = 0.0;
    double high = 1.0;
    for (int i = 0; i < kSearchIterations; ++i) {
        const double left = low + (high - low) / 3.0;
        const double right = high - (high - low) / 3.0;
        const Vec3 l = to_box(left);
        const Vec3 r = to_box(right);
        if (dot(l, l) <= dot(r, r)) {
            high = right;
        } else {
            low = left;
        }
    }
    const Vec3 delta = to_box((low + high) / 2.0);
    const double distance = std::sqrt(dot(delta, delta));
    if (distance > kEpsilon) {
        if (distance >= round.radius) {
            return std::nullopt;
        }
        return Contact{scale(delta, 1.0 / distance), round.radius - distance};
    }
    std::optional<Contact> inside = separating_axis(round, box);
    if (inside) {
        inside->depth += round.radius;
    }
    return inside;
}

} // namespace

/* { "責務": "2つの剛体の接触を求める", "処理": ["外接球で離れた組を除き、形状の組に応じた判定を呼ぶ"], "引数": { "a": "剛体", "b": "剛体" }, "戻り値": { "contact": "a から b へ向く接触、または空" }, "副作用": {}, "エラー": {}, "補足": [] } */
std::optional<Contact> find_contact(const PhysicsBodyDesc& a, const PhysicsBodyDesc& b) {
    const Vec3 offset = subtract(b.position, a.position);
    const double reach = bounding_radius(a.shape) + bounding_radius(b.shape);
    if (dot(offset, offset) > reach * reach) {
        return std::nullopt;
    }
    const Frame fa = make_frame(a);
    const Frame fb = make_frame(b);
    const bool box_a = a.shape.kind == ShapeKind::kBox;
    const bool box_b = b.shape.kind == ShapeKind::kBox;
    if (box_a && box_b) {
        std::optional<Contact> contact = separating_axis(fa, fb);
        return contact && contact->depth > 0.0 ? contact : std::nullopt;
    }
    if (box_b) {
        return round_box(fa, fb);
    }
    if (box_a) {
        std::optional<Contact> contact = round_box(fb, fa);
        if (contact) {
            contact->normal = scale(contact->normal, -1.0);
        }
        return contact;
    }
    return round_round(fa, fb);
}

/* { "責務": "剛体の中心から最下点までの鉛直距離を返す", "処理": ["y 軸への射影に半径を加える"], "引数": { "body": "剛体" }, "戻り値": { "extent": "鉛直方向の半幅" }, "副作用": {}, "エラー": {}, "補足": [] } */
double vertical_extent(const PhysicsBodyDesc& body) {
    const Frame frame = make_frame(body);
    return frame.radius + project(frame, Vec3{0.0, 1.0, 0.0});
}

} // namespace kadoka::physics
