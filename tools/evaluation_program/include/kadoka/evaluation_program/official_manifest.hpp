#pragma once

#include "kadoka/evaluation_program/program.hpp"

#include <string>
#include <string_view>

namespace kadoka::evaluation_program {

// { 責務: [OfficialManifest: 公式 AI「不気味な種」の固定された式と版の記録], 処理: ["式の正準表記とハッシュを固定して持つ", "探索の結果は自動では反映せず、手順により差し替える"], フィールド: {"name": "AI の名前", "dsl_version": "DSL の版", "feature_library_version": "Feature Library の版", "program_text": "固定した式の正準表記", "program_hash": "固定した式のハッシュ", "generation": "由来の世代（0は手で書いた基準）", "optimizer": "由来の生成方法"}, 補足: ["League 登録と Pure 参照の接続は #302 と #317 で行う"] }
struct OfficialManifest {
    std::string name;
    std::string dsl_version;
    std::string feature_library_version;
    std::string program_text;
    std::string program_hash;
    std::size_t generation{0};
    std::string optimizer;
};

// { 責務: [official_baseline_manifest: 手で書いた最小の基準の公式 manifest を返す], 処理: ["材料数の差と合法手数の重みを固定する", "式のハッシュを固定する"], 引数: {}, 戻り値: {"manifest": "公式 manifest"}, 補足: ["数値はすべて仮の値 #319 で、実測後に手順で差し替える"] }
[[nodiscard]] OfficialManifest official_baseline_manifest();

// { 責務: [verify_manifest: manifest の式が記録どおりか検査する], 処理: ["版を照合する", "式の正準表記を読み、文法と上限を検査する", "読んだ式のハッシュを記録と比べる"], 引数: {"manifest": "検査する manifest", "error": "失敗理由の出力先（省略可）"}, 戻り値: {"valid": "記録どおりならtrue"}, エラー: {"mismatch": "版・文法・ハッシュのいずれかが一致しない"} }
[[nodiscard]] bool verify_manifest(const OfficialManifest& manifest, std::string* error = nullptr);

} // namespace kadoka::evaluation_program
