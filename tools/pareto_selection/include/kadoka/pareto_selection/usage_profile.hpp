#pragma once

/* {
  "責務": "パレート最適による AI 選択の用途別プロファイル（Fast・Standard・Strong・Research）と、7つの評価軸の定義を提供する純粋部分",
  "処理": "評価軸ごとの既定の向きを返し、用途ごとに使う評価軸の集合を定め、全評価軸の値からその用途の軸だけを取り出してパレート前線を求める",
  "依存": "kadoka/pareto_selection/pareto_selection.hpp（標準ライブラリのみ）",
  "補足": "評価軸の実測（強さ・速度など）、対局評価、Core への接続は未実装（依存: 対局評価 / Core。Issue #291）。本ヘッダーは既定の割り当てだけを扱う"
} */

#include "kadoka/pareto_selection/pareto_selection.hpp"

#include <cstddef>
#include <span>
#include <vector>

namespace kadoka::pareto_selection {

/* {
  "責務": "Axis: 候補の評価軸（7軸）を表す",
  "処理": "各軸の値は、この列挙の宣言順（Strength から Robustness まで）で並べて渡す",
  "フィールド": "Strength: 強さ（大きいほど良い）/ Latency: 1手あたりの応答時間（小さいほど良い）/ Memory: 使用メモリ（小さいほど良い）/ Energy: 消費エネルギー（小さいほど良い）/ Calibration: 校正誤差（小さいほど良い）/ Diversity: 多様性（大きいほど良い）/ Robustness: 安定性（大きいほど良い）",
  "副作用": "なし",
  "補足": "各軸の単位と測り方は実測の仕様（対局評価、未実装）で定める。この版では向きだけを定める"
} */
enum class Axis { Strength, Latency, Memory, Energy, Calibration, Diversity, Robustness };

/* {
  "責務": "Profile: 用途別の選び方（Fast・Standard・Strong・Research）を表す",
  "処理": "用途ごとに使う評価軸の集合が profile_axes で決まる",
  "フィールド": "Fast: 速さとコストを重視する / Standard: 標準の釣り合い / Strong: 強さと校正・安定性を重視する / Research: 全軸を保持し、弱いが安い候補も残す",
  "副作用": "なし",
  "補足": "用途名と軸の割り当ての既定値は doc/ai/ の設計書に理由を書いた"
} */
enum class Profile { Fast, Standard, Strong, Research };

/* {
  "責務": "kAxisCount: 評価軸の数を表す",
  "処理": "候補の値の列の長さとして検査に使う",
  "フィールド": "7",
  "副作用": "なし"
} */
inline constexpr std::size_t kAxisCount = 7;

/* {
  "責務": "axis_direction: 評価軸の既定の向きを返す",
  "処理": "軸ごとに定めた向き（Strength・Diversity・Robustness は Maximize、その他は Minimize）を返す",
  "引数": "axis: 評価軸",
  "戻り値": "その軸の既定の向き",
  "副作用": "なし",
  "エラー": "なし（列挙の範囲外の値は想定しない）",
  "補足": "Calibration は校正誤差として扱い、小さいほど良いとする"
} */
[[nodiscard]] Direction axis_direction(Axis axis);

/* {
  "責務": "profile_axes: 用途が使う評価軸の集合を、評価軸の宣言順で返す",
  "処理": "Fast = Strength, Latency, Memory, Energy / Standard = Strength, Latency, Memory, Energy, Robustness / Strong = Strength, Calibration, Robustness / Research = 全7軸",
  "引数": "profile: 用途",
  "戻り値": "その用途が使う評価軸の列（宣言順）",
  "副作用": "なし",
  "エラー": "なし（列挙の範囲外の値は想定しない）"
} */
[[nodiscard]] std::vector<Axis> profile_axes(Profile profile);

/* {
  "責務": "profile_front: 用途の評価軸だけを使い、支配されない候補の添字を入力順で返す",
  "処理": "1: 全候補が kAxisCount 個の値を持つか検査する 2: 用途の軸だけを取り出し、軸の向きを並べる 3: pareto_front で前線を求める",
  "引数": "candidates: 候補ごとの全7軸の値（axis の宣言順）/ profile: 用途",
  "戻り値": "前線に属する候補の添字（入力順）。候補が無ければ空",
  "副作用": "なし",
  "エラー": "候補の値の数が kAxisCount と一致しない、非有限値を含む場合は invalid_argument",
  "補足": "同じ値の候補は互いに支配しないため、両方が前線に残る"
} */
[[nodiscard]] std::vector<std::size_t> profile_front(std::span<const std::vector<double>> candidates, Profile profile);

} // namespace kadoka::pareto_selection
