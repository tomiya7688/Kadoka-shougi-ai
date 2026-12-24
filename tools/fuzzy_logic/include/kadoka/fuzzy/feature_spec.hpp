#pragma once

// {
//   責務: [将棋特徴の仕様（FeatureSpec）と、観測値の正規化・手番視点への変換を局面非依存の純粋関数として提供する。欠損（nullopt）と値0を区別する],
//   依存: [標準ライブラリのみ]
// }

#include <optional>
#include <string>

namespace kadoka::fuzzy {

// {
//   責務: [Side: 手番の先後を表す],
//   値: [Sente: 先手, Gote: 後手]
// }
enum class Side { Sente, Gote };

/*
{
  "責務": { "FeatureSpec": "1つの観測特徴の名前・単位・値の範囲・視点・版を保持する" },
  "フィールド": {
    "name": "特徴の名前（空でない）",
    "unit": "単位の表記（例: 点、枚、升）。空でもよい",
    "min": "値の下限（有限）",
    "max": "値の上限（有限で min より大きい）",
    "balance": "trueなら先後差の特徴で、後手視点では min+max-x に反転する。falseなら先後に依らない値として扱う",
    "version": "仕様の版（1以上）"
  },
  "不変条件": ["factory（make_feature_spec）以外から作らない。不正な仕様は作られない"],
  "補足": ["balance の反転は、範囲が先後対称な差の特徴（例: 駒得 -M..M）に限る。値の数え上げ（例: 持駒数）には使わない（仕様不足の項目は後続で定める）"]
}
*/
struct FeatureSpec {
    std::string name;
    std::string unit;
    double min = 0.0;
    double max = 1.0;
    bool balance = false;
    int version = 1;
};

// {
//   責務: [make_feature_spec: 検証済みの FeatureSpec を作る],
//   引数: [name: 特徴の名前] [unit: 単位] [min: 下限] [max: 上限] [balance: 先後差かどうか] [version: 仕様の版],
//   戻り値: [作成できた場合はFeatureSpec。名前が空、値が有限でない、min>=max、version<1 の場合はstd::nullopt],
//   処理: [1: 名前の空判定と版を検査する] [2: min と max の有限性と順序を検査する] [3: 各フィールドを設定する],
//   副作用: [なし],
//   エラー: [不正な仕様はstd::nulloptで返し、例外は送出しない]
// }
std::optional<FeatureSpec> make_feature_spec(std::string name, std::string unit, double min, double max, bool balance,
                                             int version);

// {
//   責務: [normalize_feature: 観測値を範囲 [min,max] で0以上1以下に線形正規化する],
//   引数: [spec: 特徴の仕様] [raw: 観測値（欠損は nullopt）],
//   戻り値: [正規化した値。raw が nullopt または有限でない場合は nullopt（欠損扱い）。値0は 0 として返る],
//   処理: [1: 欠損と非有限を除外する] [2: (x-min)/(max-min) を求める] [3: 0以上1以下に切り詰める],
//   副作用: [なし],
//   エラー: [欠損と非有限は nullopt で返し、例外は送出しない]
// }
std::optional<double> normalize_feature(const FeatureSpec& spec, std::optional<double> raw);

// {
//   責務: [view_for_mover: 先手視点で与えられた観測値を、手番側の視点へ変換する],
//   引数: [spec: 特徴の仕様] [mover: 手番の先後] [sente_view: 先手視点の観測値（欠損は nullopt）],
//   戻り値: [手番視点の値。欠損と非有限は nullopt。balance が偽、または手番が先手なら値をそのまま返す。後手で balance が真なら min+max-x],
//   処理: [1: 欠損と非有限を除外する] [2: 反転が不要なら値を返す] [3: 後手かつ balance なら min+max-x を返す],
//   副作用: [なし],
//   エラー: [欠損と非有限は nullopt で返し、例外は送出しない]
// }
std::optional<double> view_for_mover(const FeatureSpec& spec, Side mover, std::optional<double> sente_view);

} // namespace kadoka::fuzzy
