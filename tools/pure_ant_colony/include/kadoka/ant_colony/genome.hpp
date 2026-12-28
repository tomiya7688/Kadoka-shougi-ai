#pragma once

/*
{
  "責務": "アリ集団の遺伝子（Genome）の v1 スキーマ、範囲検査、正規化ハッシュを提供する（Issue #324）",
  "依存": ["標準ライブラリのみ"]
}
*/

#include <cstdint>
#include <optional>
#include <string>

namespace kadoka::ant_colony {

/*
{
  "責務": { "AntGenome": "巣の全アリが共有する遺伝子。v1 は局所 controller の数値パラメータだけを持つ" },
  "フィールド": {
    "sensor_radius": "餌と仲間を感知する半径。0より大きい値（単位は世界座標）",
    "turn_rate": "1ティックで向きを変える割合。0以上1以下",
    "max_speed": "アリの最高速度。0より大きい値（単位は世界座標/ティック）",
    "pheromone_deposit": "1ティックに置くフェロモンの量の割合。0以上1以下",
    "persistence": "直前の進行方向を保つ慣性の割合。0以上1以下",
    "noise": "進行方向に加える乱雑さの割合。0以上1以下"
  },
  "補足": [
    "既定値は持たない。呼び出し側が明示的に設定する（確定値は実測後に決める。Issue #324 の確定待ち）",
    "数値の範囲は v1 の検査範囲であり、性能の目標値ではない"
  ]
}
*/
struct AntGenome {
    double sensor_radius = 0.0;
    double turn_rate = 0.0;
    double max_speed = 0.0;
    double pheromone_deposit = 0.0;
    double persistence = 0.0;
    double noise = 0.0;
};

/*
{
  "責務": { "validate_genome": "遺伝子の各値が v1 の範囲内かを調べる" },
  "引数": { "genome": "調べる遺伝子" },
  "処理": [
    "1: 半径と速度が正の有限値かを調べる",
    "2: 割合の項目が0以上1以下の有限値かを調べる",
    "3: 最初に外れた項目の名前を返す"
  ],
  "戻り値": { "error": "範囲外の項目名と理由。全て範囲内なら std::nullopt" },
  "副作用": ["なし"]
}
*/
std::optional<std::string> validate_genome(const AntGenome& genome);

/*
{
  "責務": { "genome_hash": "遺伝子の値から決まるハッシュ値を返す。系譜の記録と同一性の確認に使う" },
  "引数": { "genome": "ハッシュを求める遺伝子" },
  "処理": [
    "1: 各 double をビット表現（IEEE 754）に変換する",
    "2: フィールドの順にそのビット列を FNV-1a で混ぜる"
  ],
  "戻り値": { "hash": "64bitのハッシュ値。同じ値なら同じハッシュになる" },
  "副作用": ["なし"],
  "補足": ["-0.0 と 0.0 は別のビット列として扱う"]
}
*/
std::uint64_t genome_hash(const AntGenome& genome);

} // namespace kadoka::ant_colony
