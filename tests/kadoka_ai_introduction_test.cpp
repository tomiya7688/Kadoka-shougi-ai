#include "kadoka/best/ai_introduction.hpp"

#include <cstddef>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

// {
//   責務: [expect: 失敗した契約検証を位置と共にテスト失敗へ変換する]
//   引数: [condition: 成立を期待する条件] [message: 失敗理由]
//   処理: [1: 条件が偽なら例外を送出する]
//   戻り値: [なし]
// }
void expect(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [count_occurrences: 文書内に部分文字列が現れる回数を数える]
//   引数: [text: 検索対象の文書] [needle: 数える部分文字列]
//   戻り値: [出現回数]
//   処理: [1: 見つかった位置から順に次の検索を続ける]
// }
std::size_t count_occurrences(const std::string& text, const std::string& needle) {
    std::size_t count = 0;
    std::size_t pos = text.find(needle);
    while (pos != std::string::npos) {
        ++count;
        pos = text.find(needle, pos + needle.size());
    }
    return count;
}

// {
//   責務: [make_complete_entry: 出典・キャラクター設定・うんちくが揃った紹介を作る]
//   引数: [なし]
//   戻り値: [完成した紹介メタデータ]
//   処理: [1: 全項目を埋めて返す]
// }
kadoka::best::AiIntroduction make_complete_entry() {
    kadoka::best::AiIntroduction entry;
    entry.name = "テスト用AI";
    entry.issue = "#471";
    entry.source_doc = "doc/ai/tree/NOT_MINUS_V1.md";
    entry.character = "落ち着いた性格で、最初の良い手を選びます。";
    entry.trivia = {"名前の由来は候補順です。"};
    return entry;
}

} // namespace

// {
//   責務: [main: 紹介メタデータの完成判定と一覧文書の生成規則をCTestで検証する]
//   引数: [なし]
//   戻り値: [全検証が通れば0、失敗すれば1]
//   処理: [1: 完成判定を確かめる 2: 完成済みと未完了の描画を確かめる 3: 名簿の全行が#471付きで出ることを確かめる]
// }
int main() {
    try {
        const kadoka::best::AiIntroduction complete = make_complete_entry();
        expect(kadoka::best::is_introduction_complete(complete), "complete entry must be complete");

        kadoka::best::AiIntroduction no_character = complete;
        no_character.character.clear();
        expect(!kadoka::best::is_introduction_complete(no_character), "entry without character must be incomplete");

        kadoka::best::AiIntroduction no_trivia = complete;
        no_trivia.trivia.clear();
        expect(!kadoka::best::is_introduction_complete(no_trivia), "entry without trivia must be incomplete");

        kadoka::best::AiIntroduction no_source = complete;
        no_source.source_doc.clear();
        expect(!kadoka::best::is_introduction_complete(no_source), "entry without source doc must be incomplete");

        const std::string rendered_complete = kadoka::best::render_introduction_markdown({complete});
        expect(rendered_complete.find("## テスト用AI") != std::string::npos, "complete entry must have a heading");
        expect(rendered_complete.find("落ち着いた性格") != std::string::npos, "character text must be rendered");
        expect(rendered_complete.find("- 名前の由来は候補順です。") != std::string::npos,
               "trivia must be rendered as a list item");
        expect(rendered_complete.find("紹介文が完成したAIはまだありません") == std::string::npos,
               "complete entry must not show the empty notice");

        const std::string rendered_missing = kadoka::best::render_introduction_markdown({no_character});
        expect(rendered_missing.find("| テスト用AI | #471 | doc/ai/tree/NOT_MINUS_V1.md | 紹介文が未完了 #471 |") !=
                   std::string::npos,
               "incomplete row must show its issue, source and the #471 marker on one line");
        expect(rendered_missing.find("紹介文が完成したAIはまだありません") != std::string::npos,
               "empty completed section must show the notice");

        const std::string rendered_empty = kadoka::best::render_introduction_markdown({});
        expect(rendered_empty.find("紹介文が完成したAIはまだありません") != std::string::npos,
               "empty input must still render the notice");

        const auto& official = kadoka::best::official_ai_introductions();
        expect(!official.empty(), "official AI list must not be empty");
        std::size_t incomplete_count = 0;
        for (const auto& entry : official) {
            if (!kadoka::best::is_introduction_complete(entry))
                ++incomplete_count;
        }
        const std::string rendered_official = kadoka::best::render_introduction_markdown(official);
        expect(count_occurrences(rendered_official, "紹介文が未完了 #471 |") == incomplete_count,
               "every incomplete official AI must have exactly one #471 row");
        expect(rendered_official.find("| ノットマイナス | #358 | doc/ai/tree/NOT_MINUS_V1.md |") != std::string::npos,
               "NOT MINUS must keep its issue and design doc");
        expect(rendered_official.find("| 賢者メリースライム | #443 | なし |") != std::string::npos,
               "an AI without a design doc must be marked as none");

        // ユーザー確定の8体の設定は、完成判定を変えずに設定の節で見える
        const std::size_t settings_pos = rendered_official.find("## 設定が決まったAI");
        const std::size_t table_pos = rendered_official.find("## 紹介文が未完了のAI");
        expect(settings_pos != std::string::npos && table_pos != std::string::npos && settings_pos < table_pos,
               "settings section must come before the incomplete table");
        expect(rendered_official.find("- **おばけ かどか**（参照Issue: #216）: おばけの中では意外と賢い。") !=
                   std::string::npos,
               "confirmed setting of Kadoka must be rendered in the settings section");
        expect(rendered_official.find("- **おばけのヒイラギ**（参照Issue: #470）: 木に穴を開けて住んでいる。") !=
                   std::string::npos,
               "confirmed setting of Hiiragi must be rendered in the settings section");
        expect(rendered_official.find("- **夜のおばけ なな**") != std::string::npos,
               "confirmed setting of Nana must be rendered in the settings section");
        // ユーザー確定の8体それぞれの設定文が、設定の節に1回ずつ出ること（#471 の受入条件）
        const char* const confirmed_settings[] = {
            "おばけの中でもかなりアホ。",
            "おばけの中では意外と賢い。",
            "木に穴を開けて住んでいる。",
            "川辺に住む。おバカだけど勘が鋭い。",
            "廃小屋の屋根裏に住み着いている。",
            "洞窟に住む。夜になると外に出て",
            "岩。命名者はかどかくん。",
            "箱。命名者はかどかくん。",
        };
        for (const char* setting : confirmed_settings) {
            expect(count_occurrences(rendered_official, setting) == 1,
                   "each confirmed setting must be rendered exactly once in the settings section");
        }
        expect(!kadoka::best::is_introduction_complete(official.front()),
               "settings alone must not make an introduction complete");
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
