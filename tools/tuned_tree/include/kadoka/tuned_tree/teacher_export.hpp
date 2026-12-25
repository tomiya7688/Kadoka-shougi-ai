#pragma once

#include "kadoka/tree/pure_tree.hpp"

#include <cstddef>
#include <functional>
#include <iosfwd>
#include <optional>
#include <string>
#include <string_view>

namespace kadoka::tuned_tree {

/*
{
  "責務": {
    "kTeacherFormatName": "教師候補の1行（JSON Lines の1レコード）の形式名を表す"
  },
  "補足": [
    "形式名は kadoka.tuned_tree_teacher.v1 で固定する。形式を変えるときは別の版を作る",
    "Issue #47 時点では Kadoka Best の教師候補形式の正式仕様が無いため、本形式を v1 として定める（doc/training/TUNED_TREE_TEACHER_EXPORT_V1.md）"
  ]
}
*/
inline constexpr std::string_view kTeacherFormatName = "kadoka.tuned_tree_teacher.v1";

/*
{
  "責務": {
    "TeacherExportOptions": "教師候補を出力するときの来歴（アルゴリズム名・版・事前確率の供給元）と、辺から事前確率を得る関数を保持する"
  },
  "フィールド": {
    "algorithm": "探索アルゴリズムの名前。空では拒否する",
    "version": "探索アルゴリズムの版。空では拒否する",
    "prior_source": "事前確率の供給元の名前。prior_of が空なら必ず \"none\"、prior_of があるなら \"none\" と空以外を使う",
    "prior_of": "辺から事前確率を得る関数。空なら事前確率は不明として JSON の null で出力する"
  },
  "処理": [
    "出力前に来歴と事前確率の組み合わせを検査する",
    "事前確率が無い場合は既定値の 0 を使わず、不明（null）として記録する"
  ],
  "補足": [
    "事前確率は PureTree に保存されていないため、呼び出し側が与える。Issue #47 では学習を行わないため、既定の供給元は none である",
    "退けた案: 事前確率の欄を PureTreeEdge に追加する案は、Pure Tree の永続形式を変えるため採用しない"
  ]
}
*/
struct TeacherExportOptions {
    std::string algorithm{};
    std::string version{};
    std::string prior_source{"none"};
    std::function<std::optional<double>(const kadoka::shogi::tree::PureTreeEdge& edge)> prior_of{};
};

/*
{
  "責務": {
    "export_teacher_jsonl": "探索木を、局面ごとに1行の教師候補（JSON Lines）へ変換する"
  },
  "処理": [
    "オプションの来歴と事前確率の組み合わせを検査する",
    "木を検証し、ルートからの深さを求める",
    "辺を持つ局面ノードだけを、木の並び順で1レコードにする（候補の無い葉は教師にしない）",
    "各レコードの候補は辺の並び順で、訪問・勝敗・平均価値・出所別統計・事前確率を含める",
    "各行を改行で終える"
  ],
  "引数": {
    "tree": "出力する探索木（空木なら空文字列を返す）",
    "options": "来歴と事前確率の供給元"
  },
  "戻り値": {
    "jsonl": "UTF-8の JSON Lines。1行が1局面の教師候補"
  },
  "副作用": {
    "なし": "木とオプションを変更しない"
  },
  "エラー": {
    "invalid_argument": "アルゴリズム名・版が空、来歴と事前確率の組み合わせが不整合、事前確率が負または非有限、文字列が不正なUTF-8、木が不正"
  },
  "補足": [
    "レコードの形式は doc/training/TUNED_TREE_TEACHER_EXPORT_V1.md の規則に従う",
    "result は局面ノード自身の勝敗・訪問の統計、post_search_value は局面ノードの探索後の平均評価値とする"
  ]
}
*/
[[nodiscard]] std::string export_teacher_jsonl(const kadoka::shogi::tree::PureTree& tree,
                                               const TeacherExportOptions& options);

/*
{
  "責務": {
    "write_teacher_jsonl": "教師候補のJSON Linesを出力ストリームへ書き込み、書き込みの成否を確かめる"
  },
  "処理": [
    "export_teacher_jsonl で文字列を作る",
    "文字列を出力ストリームへ書き込む",
    "ストリームの状態を確認し、失敗なら例外を送出する"
  ],
  "引数": {
    "out": "書き込み先の出力ストリーム",
    "tree": "出力する探索木",
    "options": "来歴と事前確率の供給元"
  },
  "戻り値": {},
  "副作用": {
    "out": "教師候補の行を末尾へ書き込む"
  },
  "エラー": {
    "invalid_argument": "export_teacher_jsonl と同じ条件",
    "std::runtime_error": "書き込みに失敗した（ストリームの状態が不正）"
  }
}
*/
void write_teacher_jsonl(std::ostream& out, const kadoka::shogi::tree::PureTree& tree,
                         const TeacherExportOptions& options);

} // namespace kadoka::tuned_tree
