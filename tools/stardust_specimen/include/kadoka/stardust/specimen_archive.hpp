#pragma once

/*
{
  "責務": "星屑の標本箱の純粋な部分（方策・記述子・品質・標本箱）を提供する。局面や合法手生成に依存しない",
  "依存": ["標準ライブラリのみ"],
  "補足": ["設計は doc/ai/STARDUST_SPECIMEN_QD_V1.md に従う", "区画数・区分の境界・事前分布の K は暫定値（#556）"]
}
*/

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace kadoka::stardust {

// 戦型の区分数（記述子の style 軸）
inline constexpr int kStyleBins = 4;
// 攻守の区分数（記述子の attack 軸）
inline constexpr int kAttackBins = 3;
// 局面難度の区分数（記述子の difficulty 軸）
inline constexpr int kDifficultyBins = 3;
// 駒交換の区分数（記述子の exchange 軸）
inline constexpr int kExchangeBins = 3;
// 区画の総数（108区画）
inline constexpr std::size_t kCellCount =
    static_cast<std::size_t>(kStyleBins * kAttackBins * kDifficultyBins * kExchangeBins);
// 品質の事前分布の強さ K（暫定値 #556）
inline constexpr double kPriorStrength = 10.0;

/*
{
  "責務": { "StrategyParams": "方策（手の評価の重みの組）を保持する" },
  "フィールド": {
    "material_percent": "駒の価値に掛ける%（範囲 50〜150）",
    "mobility_weight": "葉で手番側の合法手数に掛ける重み（範囲 0〜30）"
  },
  "補足": ["既定の方策は駒得だけの評価（100, 0）で、標本が無い時の fallback に使う"]
}
*/
struct StrategyParams {
    int material_percent = 100;
    int mobility_weight = 0;
};

// 既定の方策（標本箱が空の時の fallback）
[[nodiscard]] StrategyParams default_strategy_params() noexcept;

/*
{
  "責務": { "Descriptor": "標本の区画を決める記述子（戦型・攻守・局面難度・駒交換の区分）を保持する" },
  "フィールド": {
    "style": "戦型の区分（0〜kStyleBins-1）",
    "attack": "攻守の区分（0〜kAttackBins-1。0が攻め、最大が守り）",
    "difficulty": "局面難度の区分（0〜kDifficultyBins-1）",
    "exchange": "駒交換の区分（0〜kExchangeBins-1。対局で計測した駒取り率から決める）"
  }
}
*/
struct Descriptor {
    int style = 0;
    int attack = 0;
    int difficulty = 0;
    int exchange = 0;

    friend bool operator==(const Descriptor& lhs, const Descriptor& rhs) = default;
};

/*
{
  "責務": { "difficulty_bin": "合法手数から局面難度の区分を決める" },
  "引数": { "legal_move_count": "局面の合法手数（0以上）" },
  "戻り値": { "bin": "0（20以下）、2（51以上）、1（それ以外）" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "legal_move_count が負の時" }
}
*/
[[nodiscard]] int difficulty_bin(int legal_move_count);

/*
{
  "責務": { "exchange_bin": "対局で計測した駒取りの割合から駒交換の区分を決める" },
  "引数": { "captures": "駒を取った手の数", "moves": "指した手の数（captures 以上）" },
  "戻り値": { "bin": "0（割合が10%未満または手が無い）、1（20%未満）、2（それ以外）。境界は暫定値 #556" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "captures が moves より大きい時" }
}
*/
[[nodiscard]] int exchange_bin(std::uint32_t captures, std::uint32_t moves);

/*
{
  "責務": { "describe": "方策・局面難度・駒交換の区分から記述子を決める" },
  "処理": [
    "1: 方策の範囲（material_percent 50〜150、mobility_weight 0〜30）を確かめる",
    "2: 戦型を mobility_weight / 8 を3で頭打ちにして決める",
    "3: 攻守を material_percent から決める（90未満は攻め、111以上は守り）"
  ],
  "引数": { "params": "方策", "difficulty": "局面難度の区分（0〜2）", "exchange": "駒交換の区分（0〜2、計測が無ければ0）" },
  "戻り値": { "descriptor": "記述子" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "方策の範囲の外、または difficulty・exchange の範囲の外の時" }
}
*/
[[nodiscard]] Descriptor describe(const StrategyParams& params, int difficulty, int exchange = 0);

/*
{
  "責務": { "cell_index": "記述子の区画番号（0〜kCellCount-1）を返す" },
  "処理": ["1: ((difficulty * kStyleBins + style) * kAttackBins + attack) * kExchangeBins + exchange を計算する"],
  "引数": { "descriptor": "区画を調べる記述子（各軸は範囲内であること）" },
  "戻り値": { "index": "区画番号" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "いずれかの軸が範囲の外の時" }
}
*/
[[nodiscard]] std::size_t cell_index(const Descriptor& descriptor);

/*
{
  "責務": { "descriptor_of": "区画番号から記述子を戻す（cell_index の逆）" },
  "引数": { "index": "区画番号（0〜kCellCount-1）" },
  "戻り値": { "descriptor": "記述子" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "index が範囲の外の時" }
}
*/
[[nodiscard]] Descriptor descriptor_of(std::size_t index);

/*
{
  "責務": { "Outcome": "対局の結果（手番側の視点ではなく、標本側の視点）を表す" },
  "値": { "Win": "勝ち", "Draw": "引き分け", "Loss": "負け" }
}
*/
enum class Outcome : std::uint8_t {
    Win,
    Draw,
    Loss,
};

/*
{
  "責務": { "Record": "勝ち・引き分け・負けの対局数を保持する" },
  "フィールド": {
    "wins": "勝ち数",
    "draws": "引き分け数",
    "losses": "負け数"
  },
  "補足": ["得点は勝ち + 0.5 × 引き分け"]
}
*/
struct Record {
    std::uint32_t wins = 0;
    std::uint32_t draws = 0;
    std::uint32_t losses = 0;

    [[nodiscard]] std::uint32_t games() const noexcept;
    [[nodiscard]] double score() const noexcept;
};

/*
{
  "責務": { "Specimen": "区画に保存する標本（方策と、経験の対局記録）を保持する" },
  "フィールド": {
    "id": "標本の識別子（空でないこと）",
    "params": "方策",
    "total": "全相手に対する対局記録",
    "by_opponent": "相手の識別子ごとの対局記録（空の識別子は使わない）"
  }
}
*/
struct Specimen {
    std::string id;
    StrategyParams params{};
    Record total{};
    std::map<std::string, Record, std::less<>> by_opponent{};
};

/*
{
  "責務": { "quality": "勝敗の比率を事前分布（0.5、強さ K）で縮めた品質を返す" },
  "処理": ["1: (得点 + K × 0.5) / (対局数 + K) を計算する"],
  "引数": { "record": "対局記録", "prior_strength": "事前分布の強さ K（0より大きい）" },
  "戻り値": { "quality": "0〜1 の品質。対局が無い時は 0.5" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "prior_strength が0以下の時" }
}
*/
[[nodiscard]] double quality(const Record& record, double prior_strength = kPriorStrength);

/*
{
  "責務": { "opponent_quality": "相手ごとの品質を、全体の品質へ縮めて返す" },
  "処理": [
    "1: 相手の識別子が空なら全体の品質を返す",
    "2: 相手での得点と K × 全体の品質の和を、相手での対局数 + K で割る"
  ],
  "引数": { "specimen": "標本", "opponent": "相手の識別子（空なら全体）" },
  "戻り値": { "quality": "相手に応じた品質" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "K が0以下の時（既定では起きない）" }
}
*/
[[nodiscard]] double opponent_quality(const Specimen& specimen, std::string_view opponent,
                                      double prior_strength = kPriorStrength);

/*
{
  "責務": { "SpecimenArchive": "区画ごとに品質の最も高い標本を1体保存し、経験から更新し、局面と相手に応じて選ぶ" },
  "フィールド": { "cells_": "108区画の標本（空の区画は std::nullopt）" },
  "補足": [
    "区画の置き換えは、候補の品質が現在の標本より厳密に高い時だけ行う（同点は残す）",
    "保存形式は版付きのタブ区切りテキスト（serialize / parse）",
    "標本の id と相手の識別子は、タブと改行を含められない"
  ]
}
*/
class SpecimenArchive {
  public:
    /*
    {
      "責務": "offer: 候補の標本を区画に入れる。空の区画、または品質が厳密に高い時だけ入れる",
      "処理": ["1: 区画番号を求める", "2: 空なら入れる", "3: 候補の品質が現在より厳密に高ければ置き換える"],
      "引数": { "candidate": "入れる標本", "descriptor": "標本の区画を決める記述子" },
      "戻り値": { "stored": "入れたか" },
      "副作用": { "cells_": "区画の標本を置き換え得る" },
      "エラー": { "std::invalid_argument": "記述子が範囲の外の時" }
    }
    */
    bool offer(const Specimen& candidate, const Descriptor& descriptor);

    /*
    {
      "責務": "record_result: 区画の標本の対局記録に、相手との1局の結果を加える",
      "処理": ["1: 区画の標本があるか確かめる", "2: 全体の記録と相手の記録を1つ増やす"],
      "引数": { "descriptor": "対局の時に使った区画の記述子", "opponent": "相手の識別子（空なら全体だけ増やす）", "outcome": "標本側の結果" },
      "戻り値": { "recorded": "記録したか（区画が空なら false）" },
      "副作用": { "cells_": "区画の標本の対局記録を増やす" },
      "エラー": { "std::invalid_argument": "記述子が範囲の外の時" }
    }
    */
    bool record_result(const Descriptor& descriptor, std::string_view opponent, Outcome outcome);

    /*
    {
      "責務": "select: 局面難度と相手に応じて標本を1体選ぶ（駒交換の区分は局面から決まらないため全区分を対象にする）",
      "処理": [
        "1: 同じ難度の区画で、相手に応じた品質が最も高い標本を選ぶ（同点は区画番号の小さい方）",
        "2: 同じ難度の区画が空なら、全区画から同じ基準で選ぶ",
        "3: 標本箱が空なら何も返さない（呼び出し側が既定の方策を使う）"
      ],
      "引数": { "difficulty": "局面難度の区分（0〜2）", "opponent": "相手の識別子（空なら全体）" },
      "戻り値": { "specimen": "選んだ標本。無ければ std::nullopt" },
      "副作用": "なし",
      "エラー": { "std::invalid_argument": "difficulty が範囲の外の時" }
    }
    */
    [[nodiscard]] std::optional<Specimen> select(int difficulty, std::string_view opponent) const;

    /*
    {
      "責務": "cell: 区画の標本を返す（無ければ空）",
      "引数": { "descriptor": "区画を決める記述子" },
      "戻り値": { "specimen": "区画の標本。無ければ std::nullopt" },
      "副作用": "なし",
      "エラー": { "std::invalid_argument": "記述子が範囲の外の時" }
    }
    */
    [[nodiscard]] const std::optional<Specimen>& cell(const Descriptor& descriptor) const;

    /*
    {
      "責務": "filled_count: 標本が入っている区画の数を返す",
      "戻り値": { "count": "標本のある区画の数（0〜kCellCount）" },
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] std::size_t filled_count() const noexcept;

    /*
    {
      "責務": "digest_source: 標本箱の内容を、正規化した文字列にする（archive の digest の入力。Participant に model_digest は無く、search_config_hash に含める）",
      "処理": ["1: 区画ごとに、番号・方策・全体の記録・相手の記録を順に連結する", "2: 空の区画は空の項目にする"],
      "戻り値": { "text": "区画順に並べた正規化した文字列" },
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] std::string digest_source() const;

    /*
    {
      "責務": "serialize: 標本箱を版付きのテキストにする",
      "処理": ["1: 版の行を書く", "2: 区画番号順に cell 行と opp 行（タブ区切り）を書く"],
      "戻り値": { "text": "parse で同じ内容に戻せる文字列" },
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] std::string serialize() const;

    /*
    {
      "責務": "parse: serialize の出力から標本箱を復元する",
      "処理": ["1: 版を確かめる", "2: 各行の項目数・数値・範囲・区画と方策の整合を確かめて入れる"],
      "引数": { "text": "保存したテキスト" },
      "戻り値": { "archive": "復元した標本箱" },
      "副作用": "なし",
      "エラー": { "std::invalid_argument": "版の違い、壊れた行、区画の重複や方策との不整合の時" }
    }
    */
    [[nodiscard]] static SpecimenArchive parse(std::string_view text);

  private:
    std::array<std::optional<Specimen>, kCellCount> cells_{};
};

} // namespace kadoka::stardust
