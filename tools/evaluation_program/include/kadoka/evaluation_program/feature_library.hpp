#pragma once

/*
{
  "責務": {},
  "補足": ["#319 Feature Library v1。名前と順序は feature_library_version の一部。変更時は版を上げる", "FeatureLibrary v1: 局面から計算できる観測量（駒数・持ち駒・利き・王周り・機動力・王手・手数）を固定順の整数の列にする。駒の点数などの完成した価値判断は含めない", "kadoka_shogi_core（局面・利き判定・合法手生成）"]
}
*/

#include "kadoka/position.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::evaluation_program {

// 特徴量表の版。Evaluation Program の identity に含める。
inline constexpr std::string_view kFeatureLibraryVersion = "feature_library_v2";

/*
{
  "責務": {"FeatureLibrary": "特徴量の名前と計算を固定順で提供する"},
  "フィールド": {"names_": "特徴量の名前（添字が特徴量の番号）"},
  "処理": ["名前の表を作る（手番側・相手側の各15項目と、局面全体の3項目）", "局面から全項目を同じ順で計算する"],
  "補足": ["手番側（own）は局面の手番の側、相手側（opp）はその反対。相手側の機動力は反転局面の合法手で数える。手番側が王手されている時は玉を取る手を除いた疑似合法手で近似する（#319 MobilityTerm と同じ近似）"]
}
*/
class FeatureLibrary {
  public:
    /*
    {
      "責務": {"v1": "固定の特徴量表を返す"},
      "引数": {},
      "戻り値": {"library": "静的な寿命を持つ特徴量表への参照"},
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] static const FeatureLibrary& v1();

    /*
    {
      "責務": {"size": "特徴量の個数を返す"},
      "引数": {},
      "戻り値": {"count": "特徴量の個数"},
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] std::size_t size() const noexcept;

    /*
    {
      "責務": {"name": "番号に対応する特徴量の名前を返す"},
      "処理": ["範囲を確かめる", "名前を返す"],
      "引数": {"index": "特徴量の番号"},
      "戻り値": {"name": "特徴量の名前"},
      "副作用": {},
      "エラー": {},
      "補足": ["範囲外の番号は std::out_of_range"]
    }
    */
    [[nodiscard]] std::string_view name(std::size_t index) const;

    /*
    {
      "責務": {"index_of": "名前から特徴量の番号を求める"},
      "引数": {"name": "特徴量の名前"},
      "戻り値": {"index": "見つかった番号。無ければ空"},
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] std::optional<std::size_t> index_of(std::string_view name) const;

    /*
    {
      "責務": {"compute": "局面の全特徴量を番号順の整数の列にする"},
      "処理": ["手番側の項目を計算する", "相手側の項目を同じ順で計算する", "局面全体の項目を足す"],
      "引数": {"position": "計算する局面（変更しない）"},
      "戻り値": {"values": "names_ と同じ順の特徴量の値"},
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] std::vector<std::int64_t> compute(const shogi::Position& position) const;

  private:
    /*
    {
      "責務": {"FeatureLibrary": "名前の表を作る（v1 の表だけを作る）"},
      "引数": {},
      "戻り値": {},
      "副作用": {},
      "エラー": {},
      "補足": ["names_ を設定する"]
    }
    */
    FeatureLibrary();

    std::vector<std::string> names_;
};

} // namespace kadoka::evaluation_program
