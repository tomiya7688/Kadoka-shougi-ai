#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace kadoka::best {

// {
//   責務: [AiIntroduction: 公式AIの紹介メタデータ（キャラクター設定・うんちく）を保持する]
//   制約: [紹介文が完成とみなせるのは、character と trivia が空でなく、source_doc が空でない時だけ。空の項目は未完了として一覧に #471 付きで出す]
//   フィールド: [name: 表示名 / issue: 参照Issue（例: "#358"） / source_doc: 元の設計書のリポジトリ相対パス（無ければ空） / character: キャラクター設定の本文 / trivia: うんちくの箇条書き]
// }
struct AiIntroduction {
    std::string name;
    std::string issue;
    std::string source_doc;
    std::string character;
    std::vector<std::string> trivia;
};

// {
//   責務: [is_introduction_complete: 紹介文が設計書の出典つきで完成しているかを判定する]
//   引数: [entry: 判定する紹介メタデータ]
//   戻り値: [source_doc・character・trivia がすべて埋まっていればtrue、それ以外はfalse]
//   処理: [1: 出典・キャラクター設定・うんちくの空でない有無を確かめる]
// }
[[nodiscard]] bool is_introduction_complete(const AiIntroduction& entry) noexcept;

// {
//   責務: [official_ai_introductions: 名前付き公式AIの紹介メタデータの一覧を返す]
//   引数: [なし]
//   戻り値: [名簿（第1次リーグ名簿の名前付きAI）順の紹介メタデータ。紹介文が未作成の行は character と trivia が空]
//   処理: [1: 静的な一覧を返す。出典が無い行は source_doc を空のままにする]
// }
[[nodiscard]] const std::vector<AiIntroduction>& official_ai_introductions();

// {
//   責務: [render_introduction_markdown: 紹介メタデータの一覧からAI紹介の一覧文書（Markdown）を作る]
//   引数: [entries: 一覧にする紹介メタデータ]
//   戻り値: [完成した紹介を節ごとに並べ、未完了の行を参照Issueと#471付きの表で示したMarkdown文書]
//   処理: [1: 完成済みの紹介を節として出す 2: 未完了の行を表にし、状態列へ紹介文が未完了と#471を書く]
// }
[[nodiscard]] std::string render_introduction_markdown(const std::vector<AiIntroduction>& entries);

} // namespace kadoka::best
