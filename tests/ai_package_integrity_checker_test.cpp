#include "kadoka/ai_package/integrity_checker.hpp"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace kadoka::shogi::ai_package;

namespace {

int g_assertions = 0;
int g_failures = 0;

/*
{
  "責務": {
    "expect": "条件を1件の検証として数え、失敗を行番号付きで報告する"
  },
  "処理": [
    "1: 検証件数を増やす",
    "2: 条件が偽なら失敗件数を増やし、式と行番号を標準エラーへ出す"
  ],
  "引数": {
    "condition": "検証する条件",
    "text": "条件の文字列",
    "line": "呼び出し行"
  },
  "副作用": {
    "標準エラー": "失敗時に診断行を書く"
  }
}
*/
void expect(bool condition, const char* text, int line) {
    ++g_assertions;
    if (!condition) {
        ++g_failures;
        std::cerr << "FAIL line " << line << ": " << text << "\n";
    }
}

#define EXPECT(condition) expect((condition), #condition, __LINE__)

/*
{
  "責務": {
    "digest": "検証用の64桁のダイジェストを作る"
  },
  "引数": {
    "c": "繰り返す1文字"
  },
  "戻り値": {
    "digest": "同じ文字を64個並べた文字列"
  }
}
*/
std::string digest(char c) {
    return std::string(64, c);
}

/*
{
  "責務": {
    "expand_digest": "フィクスチャのダイジェスト略記を64桁の文字列へ展開する"
  },
  "処理": [
    "1: \"-\"は空文字列にする",
    "2: \"@x\"は文字xを64桁並べる",
    "3: それ以外はそのまま使う"
  ],
  "引数": {
    "token": "フィクスチャの1トークン"
  },
  "戻り値": {
    "digest": "展開後のダイジェスト文字列"
  }
}
*/
std::string expand_digest(const std::string& token) {
    if (token == "-") {
        return "";
    }
    if (token.size() == 2 && token[0] == '@') {
        return digest(token[1]);
    }
    return token;
}

/*
{
  "責務": {
    "load_fixture": "テキスト形式の記述フィクスチャを検査入力へ読み込む"
  },
  "処理": [
    "1: __FILEの隣のfixtures/integrityから指定ファイルを開く",
    "2: 行ごとにkeyを読み、api・supported・limit・manifest・manifest-symlink・file・symlink・dirの形式で値を積む",
    "3: 未知のkeyは記述の誤りとして例外にする"
  ],
  "引数": {
    "name": "フィクスチャのファイル名"
  },
  "戻り値": {
    "input": "読み込んだ検査入力"
  },
  "エラー": {
    "std::runtime_error": "ファイルが開けない、または未知の記述がある場合"
  }
}
*/
IntegrityPackageInput load_fixture(const std::string& name) {
    const auto path = std::filesystem::path(__FILE__).parent_path() / "fixtures" / "integrity" / name;
    std::ifstream in(path);
    if (!in) {
        throw std::runtime_error("fixture not found: " + path.string());
    }
    IntegrityPackageInput input;
    input.api_version = "1";
    input.supported_api_version = "1";
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line.front() == '#') {
            continue;
        }
        std::istringstream row(line);
        std::string key;
        row >> key;
        if (key == "api") {
            row >> input.api_version;
        } else if (key == "supported") {
            row >> input.supported_api_version;
        } else if (key == "limit") {
            std::string which;
            std::uint64_t value = 0;
            row >> which >> value;
            if (which == "total") {
                input.limits.max_total_bytes = value;
            } else if (which == "entry") {
                input.limits.max_entry_bytes = value;
            } else if (which == "count") {
                input.limits.max_entries = static_cast<std::size_t>(value);
            } else {
                throw std::runtime_error("unknown limit: " + which);
            }
        } else if (key == "manifest") {
            IntegrityManifestEntry entry;
            std::string token;
            row >> entry.size_bytes >> token >> entry.path;
            entry.sha256_hex = expand_digest(token);
            input.manifest.push_back(entry);
        } else if (key == "manifest-symlink") {
            // シンボリックリンクとして宣言する（ハッシュとサイズは持たない）
            IntegrityManifestEntry entry;
            entry.kind = IntegrityEntryKind::Symlink;
            row >> entry.path;
            input.manifest.push_back(entry);
        } else if (key == "file") {
            IntegrityArchiveEntry entry;
            std::string token;
            row >> entry.size_bytes >> token >> entry.path;
            entry.sha256_hex = expand_digest(token);
            entry.kind = IntegrityEntryKind::Regular;
            input.entries.push_back(entry);
        } else if (key == "symlink") {
            IntegrityArchiveEntry entry;
            entry.kind = IntegrityEntryKind::Symlink;
            row >> entry.path >> entry.symlink_target;
            input.entries.push_back(entry);
        } else if (key == "dir") {
            IntegrityArchiveEntry entry;
            entry.kind = IntegrityEntryKind::Directory;
            row >> entry.path;
            input.entries.push_back(entry);
        } else {
            throw std::runtime_error("unknown fixture key: " + key);
        }
    }
    return input;
}

/*
{
  "責務": {
    "has_code_at": "指定コードの指摘が指定パスにあるかを返す"
  },
  "処理": [
    "1: findingsを走査し、codeとpathが一致する指摘を探す"
  ],
  "引数": {
    "report": "検査結果",
    "code": "指摘コード",
    "path": "対象パス"
  },
  "戻り値": {
    "found": "一致する指摘があればtrue"
  }
}
*/
bool has_code_at(const IntegrityReport& report, IntegrityFindingCode code, const std::string& path) {
    for (const auto& finding : report.findings) {
        if (finding.code == code && finding.path == path) {
            return true;
        }
    }
    return false;
}

/*
{
  "責務": {
    "clean_input": "すべての検査に合格する最小のインメモリ入力を作る"
  },
  "戻り値": {
    "input": "正常なパッケージの検査入力"
  }
}
*/
IntegrityPackageInput clean_input() {
    IntegrityPackageInput input;
    input.api_version = "1";
    input.supported_api_version = "1";
    input.entries = {
        {"lib", IntegrityEntryKind::Directory, "", 0, ""},
        {"lib/core.txt", IntegrityEntryKind::Regular, "", 3, digest('a')},
    };
    input.manifest = {
        {"lib/core.txt", digest('a'), 3},
    };
    return input;
}

} // namespace

int main() {
    // 1: 正常系
    {
        const auto report = check_package_integrity(load_fixture("clean.txt"));
        EXPECT(report.passed());
        EXPECT(report.findings.empty());
        EXPECT(check_package_integrity(clean_input()).passed());
    }

    // 2: ハッシュ不一致
    {
        const auto report = check_package_integrity(load_fixture("hash_mismatch.txt"));
        EXPECT(!report.passed());
        EXPECT(has_code_at(report, IntegrityFindingCode::HashMismatch, "lib/core.txt"));
        EXPECT(report.contains(IntegrityFindingCode::HashMismatch));
    }

    // 3: 欠落ファイル
    {
        const auto report = check_package_integrity(load_fixture("missing_file.txt"));
        EXPECT(!report.passed());
        EXPECT(has_code_at(report, IntegrityFindingCode::MissingFile, "lib/missing.txt"));
    }

    // 4: 未宣言ファイル
    {
        const auto report = check_package_integrity(load_fixture("undeclared_file.txt"));
        EXPECT(!report.passed());
        EXPECT(has_code_at(report, IntegrityFindingCode::UndeclaredFile, "lib/extra.txt"));
    }

    // 5: 親ディレクトリへの走査
    {
        const auto report = check_package_integrity(load_fixture("traversal.txt"));
        EXPECT(!report.passed());
        EXPECT(has_code_at(report, IntegrityFindingCode::PathTraversal, "../outside.txt"));
    }

    // 6: 絶対パス
    {
        const auto report = check_package_integrity(load_fixture("absolute_path.txt"));
        EXPECT(!report.passed());
        EXPECT(has_code_at(report, IntegrityFindingCode::AbsolutePath, "/etc/passwd"));
    }

    // 7: シンボリックリンクによるルート外への脱出（直接と連鎖）
    {
        const auto report = check_package_integrity(load_fixture("symlink_escape.txt"));
        EXPECT(!report.passed());
        EXPECT(has_code_at(report, IntegrityFindingCode::SymlinkEscape, "lib/up"));
        EXPECT(has_code_at(report, IntegrityFindingCode::SymlinkEscape, "lib/chain.txt"));
    }

    // 8: ルート内を指すシンボリックリンクは許可し、警告のみ残す
    {
        const auto report = check_package_integrity(load_fixture("symlink_inside_root.txt"));
        EXPECT(report.passed());
        EXPECT(has_code_at(report, IntegrityFindingCode::SymlinkInsideRoot, "lib/alias.txt"));
        EXPECT(!report.contains(IntegrityFindingCode::SymlinkEscape));
    }

    // 8b: マニフェストに宣言されていないシンボリックリンクは、ルート内を指していても UndeclaredFile（エラー）にする
    {
        const auto report = check_package_integrity(load_fixture("symlink_undeclared.txt"));
        EXPECT(!report.passed());
        EXPECT(has_code_at(report, IntegrityFindingCode::UndeclaredFile, "lib/alias.txt"));
        EXPECT(!report.contains(IntegrityFindingCode::SymlinkInsideRoot));
    }

    // 9: サイズ上限（1件と合計）
    {
        const auto report = check_package_integrity(load_fixture("size_limit.txt"));
        EXPECT(!report.passed());
        EXPECT(has_code_at(report, IntegrityFindingCode::SizeLimitExceeded, "big.bin"));
        EXPECT(has_code_at(report, IntegrityFindingCode::SizeLimitExceeded, ""));
    }

    // 10: APIバージョン不一致
    {
        const auto report = check_package_integrity(load_fixture("api_mismatch.txt"));
        EXPECT(!report.passed());
        EXPECT(report.contains(IntegrityFindingCode::ApiVersionMismatch));
    }

    // 11: 重複パス
    {
        const auto report = check_package_integrity(load_fixture("duplicate_path.txt"));
        EXPECT(!report.passed());
        EXPECT(has_code_at(report, IntegrityFindingCode::DuplicatePath, "lib/core.txt"));
    }

    // 12: インメモリ入力による追加の境界
    {
        auto input = clean_input();
        input.entries.push_back({"/abs/evil.txt", IntegrityEntryKind::Regular, "", 1, digest('a')});
        EXPECT(check_package_integrity(input).contains(IntegrityFindingCode::AbsolutePath));

        input = clean_input();
        input.entries.push_back({"lib\\evil.txt", IntegrityEntryKind::Regular, "", 1, digest('a')});
        EXPECT(check_package_integrity(input).contains(IntegrityFindingCode::UnsafePath));

        input = clean_input();
        input.entries.push_back({"lib/abs.txt", IntegrityEntryKind::Symlink, "/etc", 0, ""});
        EXPECT(has_code_at(check_package_integrity(input), IntegrityFindingCode::SymlinkEscape, "lib/abs.txt"));

        input = clean_input();
        input.manifest[0].sha256_hex = "xyz";
        EXPECT(check_package_integrity(input).contains(IntegrityFindingCode::InvalidDigest));

        input = clean_input();
        input.manifest[0].size_bytes = 99;
        EXPECT(check_package_integrity(input).contains(IntegrityFindingCode::SizeMismatch));

        input = clean_input();
        input.entries[1].kind = IntegrityEntryKind::Symlink;
        input.entries[1].symlink_target = "core.txt";
        EXPECT(check_package_integrity(input).contains(IntegrityFindingCode::KindMismatch));

        // 同じ入力は同じ指摘列を返す（決定性）
        const auto first = check_package_integrity(load_fixture("symlink_escape.txt"));
        const auto second = check_package_integrity(load_fixture("symlink_escape.txt"));
        EXPECT(first.findings.size() == second.findings.size());
    }

    // 14: 大文字小文字だけが違うパスは同じパスとみなし、2件目を重複として報告する
    {
        auto input = clean_input();
        input.entries.push_back({"lib/CORE.txt", IntegrityEntryKind::Regular, "", 3, digest('a')});
        const auto report = check_package_integrity(input);
        EXPECT(has_code_at(report, IntegrityFindingCode::DuplicatePath, "lib/CORE.txt"));
        EXPECT(!report.passed());

        // 大文字小文字だけが違うシンボリックリンクの重複も、同じく重複として報告する
        auto links = clean_input();
        links.entries.push_back({"lib/Alias.txt", IntegrityEntryKind::Symlink, "core.txt", 0, ""});
        links.entries.push_back({"lib/alias.txt", IntegrityEntryKind::Symlink, "core.txt", 0, ""});
        EXPECT(has_code_at(check_package_integrity(links), IntegrityFindingCode::DuplicatePath, "lib/alias.txt"));
    }

    // 15: マニフェストとアーカイブのパスの照合は、大文字小文字を区別しない
    {
        auto input = clean_input();
        input.manifest[0].path = "LIB/Core.TXT";
        const auto report = check_package_integrity(input);
        EXPECT(report.passed());
        EXPECT(!report.contains(IntegrityFindingCode::MissingFile));
        EXPECT(!report.contains(IntegrityFindingCode::UndeclaredFile));
    }

    // 16: 宣言の種別とアーカイブの種別が違えば KindMismatch にする
    {
        auto input = clean_input();
        input.manifest[0].kind = IntegrityEntryKind::Symlink;
        EXPECT(has_code_at(check_package_integrity(input), IntegrityFindingCode::KindMismatch, "lib/core.txt"));

        auto not_allowed = clean_input();
        not_allowed.manifest[0].kind = IntegrityEntryKind::Directory;
        EXPECT(check_package_integrity(not_allowed).contains(IntegrityFindingCode::KindMismatch));
    }

    // 17: 宣言されたシンボリックリンクはルート内に収まる限り許可し、宣言が無ければ UndeclaredFile にする
    {
        auto input = clean_input();
        input.entries.push_back({"lib/alias.txt", IntegrityEntryKind::Symlink, "core.txt", 0, ""});
        const auto undeclared = check_package_integrity(input);
        EXPECT(has_code_at(undeclared, IntegrityFindingCode::UndeclaredFile, "lib/alias.txt"));
        EXPECT(!undeclared.passed());

        input.manifest.push_back({"lib/alias.txt", "", 0, IntegrityEntryKind::Symlink});
        const auto declared = check_package_integrity(input);
        EXPECT(declared.passed());
        EXPECT(has_code_at(declared, IntegrityFindingCode::SymlinkInsideRoot, "lib/alias.txt"));
    }

    // 18: 通常ファイルとディレクトリは、親経路にルート外へ出るリンクがあれば SymlinkEscape にする
    {
        auto input = clean_input();
        input.entries.push_back({"lib/up", IntegrityEntryKind::Symlink, "../../secret", 0, ""});
        input.entries.push_back({"lib/up/x.txt", IntegrityEntryKind::Regular, "", 1, digest('a')});
        input.entries.push_back({"lib/up/sub", IntegrityEntryKind::Directory, "", 0, ""});
        const auto report = check_package_integrity(input);
        EXPECT(!report.passed());
        EXPECT(has_code_at(report, IntegrityFindingCode::SymlinkEscape, "lib/up"));
        EXPECT(has_code_at(report, IntegrityFindingCode::SymlinkEscape, "lib/up/x.txt"));
        EXPECT(has_code_at(report, IntegrityFindingCode::SymlinkEscape, "lib/up/sub"));
    }

    // 13: 指摘の名前は安定した英字になる
    EXPECT(to_string(IntegrityFindingCode::HashMismatch) == "HashMismatch");
    EXPECT(to_string(IntegritySeverity::Error) == "Error");

    if (g_failures != 0) {
        std::cerr << "ai_package_integrity_checker_test: " << g_failures << " of " << g_assertions
                  << " assertions failed\n";
        return 1;
    }
    std::cout << "ai_package_integrity_checker_test: " << g_assertions << " assertions passed\n";
    return 0;
}
