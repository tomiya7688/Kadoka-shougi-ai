#include "kadoka/ai_package/integrity_checker.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::shogi::ai_package {
namespace {

// SHA-256の16進表記の桁数。
constexpr std::size_t kSha256HexLength = 64;
// シンボリックリンクを辿る最大回数。循環や過度な連鎖を打ち切るために使う。
constexpr std::size_t kMaxSymlinkHops = 32;

// シンボリックリンクのパス（ルート相対）から参照先への対応表。
using SymlinkTable = std::map<std::string, std::string, std::less<>>;

/*
{
  "責務": {
    "Problem": "字句検査で見つかった問題の指摘コードと説明を一時的に保持する"
  },
  "フィールド": {
    "code": "指摘コード",
    "message": "説明文"
  }
}
*/
struct Problem {
    IntegrityFindingCode code{IntegrityFindingCode::UnsafePath};
    std::string message{};
};

/*
{
  "責務": {
    "is_control_char": "制御文字（0x00-0x1Fと0x7F）かを判定する"
  },
  "処理": [
    "1: 符号なし値として範囲を比べる"
  ],
  "引数": {
    "c": "判定する1文字"
  },
  "戻り値": {
    "result": "制御文字ならtrue"
  }
}
*/
bool is_control_char(char c) noexcept {
    const auto value = static_cast<unsigned char>(c);
    return value < 0x20U || value == 0x7fU;
}

/*
{
  "責務": {
    "is_absolute_path": "絶対パス（先頭の/またはドライブ指定）かを判定する"
  },
  "処理": [
    "1: 先頭が/かを調べる",
    "2: 英字と:の並びによるドライブ指定を調べる"
  ],
  "引数": {
    "path": "判定するパス"
  },
  "戻り値": {
    "result": "絶対パスならtrue"
  }
}
*/
bool is_absolute_path(std::string_view path) noexcept {
    if (!path.empty() && path.front() == '/') {
        return true;
    }
    return path.size() >= 2 && std::isalpha(static_cast<unsigned char>(path[0])) != 0 && path[1] == ':';
}

/*
{
  "責務": {
    "split_components": "スラッシュ区切りのパスを要素の列に分ける"
  },
  "処理": [
    "1: 区切り文字ごとに要素を切り出す",
    "2: 空の要素も残す（検査で扱うため）"
  ],
  "引数": {
    "path": "分割するパス"
  },
  "戻り値": {
    "parts": "要素の列"
  }
}
*/
std::vector<std::string> split_components(std::string_view path) {
    std::vector<std::string> parts;
    std::string current;
    for (const char c : path) {
        if (c == '/') {
            parts.push_back(std::move(current));
            current.clear();
        } else {
            current.push_back(c);
        }
    }
    parts.push_back(std::move(current));
    return parts;
}

/*
{
  "責務": {
    "join_components": "要素の列をスラッシュで連結してパスに戻す"
  },
  "処理": [
    "1: 要素を順に / で連結する"
  ],
  "引数": {
    "parts": "連結する要素の列"
  },
  "戻り値": {
    "path": "連結したパス"
  }
}
*/
std::string join_components(const std::vector<std::string>& parts) {
    std::string path;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (i > 0) {
            path.push_back('/');
        }
        path += parts[i];
    }
    return path;
}

/*
{
  "責務": {
    "check_entry_path": "エントリまたはマニフェストのパスを字句的に検査する"
  },
  "処理": [
    "1: 空・制御文字・バックスラッシュを拒否する",
    "2: 絶対パスとドライブ指定を拒否する",
    "3: .. を含むパスを走査違反として拒否する",
    "4: 空要素や . を含むパスを拒否する"
  ],
  "引数": {
    "path": "検査するパス"
  },
  "戻り値": {
    "problem": "問題があればその指摘、無ければ空"
  }
}
*/
std::optional<Problem> check_entry_path(std::string_view path) {
    if (path.empty()) {
        return Problem{IntegrityFindingCode::UnsafePath, "パスが空です"};
    }
    for (const char c : path) {
        if (is_control_char(c)) {
            return Problem{IntegrityFindingCode::UnsafePath, "制御文字を含むパスです"};
        }
    }
    // バックスラッシュは区切りとして解釈されうるため、曖昧さを避けて拒否する。
    if (path.find('\\') != std::string_view::npos) {
        return Problem{IntegrityFindingCode::UnsafePath, "バックスラッシュを含むパスです"};
    }
    if (is_absolute_path(path)) {
        return Problem{IntegrityFindingCode::AbsolutePath, "絶対パスです"};
    }
    const auto parts = split_components(path);
    for (const auto& part : parts) {
        if (part == "..") {
            return Problem{IntegrityFindingCode::PathTraversal, "親ディレクトリへの参照 .. を含みます"};
        }
    }
    for (const auto& part : parts) {
        if (part.empty() || part == ".") {
            return Problem{IntegrityFindingCode::UnsafePath, "空の要素または . を含むパスです"};
        }
    }
    return std::nullopt;
}

/*
{
  "責務": {
    "check_symlink_target_syntax": "シンボリックリンクの参照先文字列の形式を検査する"
  },
  "処理": [
    "1: 空の参照先を拒否する",
    "2: 制御文字とバックスラッシュを拒否する"
  ],
  "引数": {
    "target": "参照先の文字列"
  },
  "戻り値": {
    "problem": "問題があればその指摘、無ければ空"
  }
}
*/
std::optional<Problem> check_symlink_target_syntax(std::string_view target) {
    if (target.empty()) {
        return Problem{IntegrityFindingCode::UnsafePath, "シンボリックリンクの参照先が空です"};
    }
    for (const char c : target) {
        if (is_control_char(c) || c == '\\') {
            return Problem{IntegrityFindingCode::UnsafePath, "参照先に制御文字またはバックスラッシュを含みます"};
        }
    }
    return std::nullopt;
}

/*
{
  "責務": {
    "is_sha256_hex": "SHA-256の16進文字列（64桁）の形式かを判定する"
  },
  "処理": [
    "1: 桁数が64かを確認する",
    "2: 全桁が16進数字かを確認する"
  ],
  "引数": {
    "value": "判定する文字列"
  },
  "戻り値": {
    "result": "形式が正しければtrue"
  }
}
*/
bool is_sha256_hex(std::string_view value) noexcept {
    if (value.size() != kSha256HexLength) {
        return false;
    }
    return std::all_of(value.begin(), value.end(),
                       [](char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; });
}

/*
{
  "責務": {
    "to_lower_ascii": "ASCIIの大文字を小文字に変換してハッシュ比較を大文字小文字非依存にする"
  },
  "処理": [
    "1: 各文字をASCIIの範囲で小文字化する"
  ],
  "引数": {
    "value": "変換する文字列"
  },
  "戻り値": {
    "lower": "小文字化した文字列"
  }
}
*/
std::string to_lower_ascii(std::string_view value) {
    std::string lower(value);
    for (char& c : lower) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return lower;
}

/*
{
  "責務": {
    "escapes_root": "解決すべき経路がシンボリックリンクを辿ってルートの外に出るかを静的に判定する"
  },
  "処理": [
    "1: 要素を先頭から順に取り出し、.を読み飛ばす",
    "2: ..は直前の実要素を戻し、戻る先が無ければルート外とみなす",
    "3: 実要素を積み、その位置がシンボリックリンクなら参照先で置き換えて先頭へ差し込む",
    "4: 参照先が絶対パスなら、または辿る回数が上限を超えたら、ルート外とみなす"
  ],
  "引数": {
    "pending": "解決する要素の列（親ディレクトリと必要ならリンク参照先）",
    "links": "シンボリックリンクの対応表（キーはASCIIの小文字に正規化したルート相対パス）"
  },
  "戻り値": {
    "escapes": "ルート外に出る経路ならtrue"
  },
  "補足": [
    "スタックにはシンボリックリンクを残さないため、循環は回数上限で打ち切る"
  ]
}
*/
bool escapes_root(std::deque<std::string> pending, const SymlinkTable& links) {
    // 解決済みのルート相対の実ディレクトリ要素
    std::vector<std::string> stack;
    std::size_t hops = 0;
    while (!pending.empty()) {
        std::string part = std::move(pending.front());
        pending.pop_front();
        if (part.empty() || part == ".") {
            continue;
        }
        if (part == "..") {
            // ルートより上へ戻る経路は外に出ることになる
            if (stack.empty()) {
                return true;
            }
            stack.pop_back();
            continue;
        }
        stack.push_back(std::move(part));
        // 表のキーは ASCII の小文字に正規化して登録しているため、同じ形で引き当てる
        const auto link = links.find(to_lower_ascii(join_components(stack)));
        if (link == links.end()) {
            continue;
        }
        if (++hops > kMaxSymlinkHops) {
            return true;
        }
        // 絶対パスの参照先は、ルートの外を指すとみなす
        if (is_absolute_path(link->second)) {
            return true;
        }
        // リンク自体は経路に残さず、参照先の要素を今の位置から解決する
        stack.pop_back();
        const auto target = split_components(link->second);
        for (auto it = target.rbegin(); it != target.rend(); ++it) {
            pending.push_front(*it);
        }
    }
    return false;
}

} // namespace

/*
{
  "責務": {
    "error_count": "Error重大度の指摘数を数える"
  },
  "処理": [
    "1: findingsを走査し、Errorの件数を数える"
  ],
  "戻り値": {
    "count": "Errorの指摘数"
  }
}
*/
std::size_t IntegrityReport::error_count() const noexcept {
    return static_cast<std::size_t>(
        std::count_if(findings.begin(), findings.end(),
                      [](const IntegrityFinding& finding) { return finding.severity == IntegritySeverity::Error; }));
}

/*
{
  "責務": {
    "passed": "パッケージが検査に合格したかを返す"
  },
  "処理": [
    "1: Errorの指摘が0件かを判定する"
  ],
  "戻り値": {
    "passed": "Errorが無ければtrue"
  }
}
*/
bool IntegrityReport::passed() const noexcept {
    return error_count() == 0;
}

/*
{
  "責務": {
    "contains": "指定コードの指摘が含まれるかを返す"
  },
  "処理": [
    "1: findingsを走査し、一致するcodeがあるかを調べる"
  ],
  "引数": {
    "code": "検索する指摘コード"
  },
  "戻り値": {
    "found": "一致する指摘があればtrue"
  }
}
*/
bool IntegrityReport::contains(IntegrityFindingCode code) const noexcept {
    return std::any_of(findings.begin(), findings.end(),
                       [code](const IntegrityFinding& finding) { return finding.code == code; });
}

/*
{
  "責務": {
    "check_package_integrity": "展開前の記述からパッケージの整合性を静的に検査し、構造化された指摘を返す"
  },
  "処理": [
    "1: APIバージョンとエントリ数の上限を検査する",
    "2: 各エントリのパスを字句的に検査し、重複を検出し、シンボリックリンクの参照先を表に登録する",
    "3: 各エントリの親経路とシンボリックリンクの参照先がルート内に収まるかを解決する",
    "4: 通常ファイルのサイズ上限、ハッシュ文字列の形式、マニフェスト未宣言を検査する",
    "5: マニフェストとエントリを突き合わせ、欠落・種別不一致・ハッシュ不一致・サイズ不一致を検出する",
    "6: 合計サイズの上限を検査する"
  ],
  "引数": {
    "input": "検査対象の入力一式"
  },
  "戻り値": {
    "report": "入力順に並んだ指摘一覧と合否判定"
  },
  "副作用": {
    "なし": "入力を変更せず、ファイルや外部状態を読み書きしない"
  },
  "エラー": {
    "std::bad_alloc": "指摘の記録にメモリが足りない場合のみ送出する"
  },
  "補足": [
    "実行時サンドボックスではなく、インストール時の静的検査である",
    "SHA-256の計算は行わず、与えられた16進文字列を比較する",
    "重複したパスは2件目以降を検査対象から外す"
  ]
}
*/
IntegrityReport check_package_integrity(const IntegrityPackageInput& input) {
    IntegrityReport report;
    const auto add = [&report](IntegrityFindingCode code, IntegritySeverity severity, const std::string& path,
                               std::string message) {
        report.findings.push_back(IntegrityFinding{code, severity, path, std::move(message)});
    };

    // 1: APIバージョンは完全一致のみ許可する
    if (input.api_version != input.supported_api_version) {
        add(IntegrityFindingCode::ApiVersionMismatch, IntegritySeverity::Error, "",
            "APIバージョンが一致しません: パッケージ=" + input.api_version + ", ホスト=" + input.supported_api_version);
    }
    if (input.entries.size() > input.limits.max_entries) {
        add(IntegrityFindingCode::SizeLimitExceeded, IntegritySeverity::Error, "", "エントリ数が上限を超えています");
    }

    // 2: 字句検査・重複検出・シンボリックリンク表の作成。比較のキーはASCIIの小文字に正規化する
    SymlinkTable links;
    std::map<std::string, std::size_t, std::less<>> usable_index;
    std::set<std::string> seen_entries;
    for (std::size_t i = 0; i < input.entries.size(); ++i) {
        const auto& entry = input.entries[i];
        if (const auto problem = check_entry_path(entry.path)) {
            add(problem->code, IntegritySeverity::Error, entry.path, problem->message);
            continue;
        }
        const std::string key = to_lower_ascii(entry.path);
        // 大文字小文字だけが違うパスも同じパスとみなし、2件目以降は検査対象から外して重複として記録する
        if (!seen_entries.insert(key).second) {
            add(IntegrityFindingCode::DuplicatePath, IntegritySeverity::Error, entry.path,
                "同じパスのエントリが複数あります（大文字小文字の違いは区別しません）");
            continue;
        }
        if (entry.kind == IntegrityEntryKind::Symlink) {
            if (const auto problem = check_symlink_target_syntax(entry.symlink_target)) {
                add(problem->code, IntegritySeverity::Error, entry.path, problem->message);
                continue;
            }
            links.emplace(key, entry.symlink_target);
        }
        usable_index.emplace(key, i);
    }

    // マニフェストが宣言するパス（種別は問わない）。比較のキーは2と同じ正規化を使う
    std::set<std::string> manifest_paths;
    for (const auto& declared : input.manifest) {
        manifest_paths.insert(to_lower_ascii(declared.path));
    }

    // 3〜4: 経路解決・サイズ・ハッシュ形式・未宣言の検査
    std::uint64_t total_bytes = 0;
    bool total_exceeded = false;
    for (std::size_t i = 0; i < input.entries.size(); ++i) {
        const auto& entry = input.entries[i];
        const std::string key = to_lower_ascii(entry.path);
        if (usable_index.find(key) == usable_index.end() || usable_index.at(key) != i) {
            continue;
        }
        // 親ディレクトリの経路（ルートからの実要素）
        auto parent = split_components(entry.path);
        parent.pop_back();

        if (entry.kind == IntegrityEntryKind::Symlink) {
            if (is_absolute_path(entry.symlink_target)) {
                add(IntegrityFindingCode::SymlinkEscape, IntegritySeverity::Error, entry.path,
                    "絶対パスを参照するシンボリックリンクです: " + entry.symlink_target);
                continue;
            }
            std::deque<std::string> pending(parent.begin(), parent.end());
            const auto target = split_components(entry.symlink_target);
            pending.insert(pending.end(), target.begin(), target.end());
            if (escapes_root(std::move(pending), links)) {
                add(IntegrityFindingCode::SymlinkEscape, IntegritySeverity::Error, entry.path,
                    "参照先がルートの外に出るシンボリックリンクです: " + entry.symlink_target);
                continue;
            }
            // マニフェストに宣言されていないシンボリックリンクは、ルート内を指していても拒否する
            if (manifest_paths.find(key) == manifest_paths.end()) {
                add(IntegrityFindingCode::UndeclaredFile, IntegritySeverity::Error, entry.path,
                    "マニフェストに宣言されていないシンボリックリンクです");
                continue;
            }
            // 宣言されたシンボリックリンクは、ルート内に収まる限り許可し、記録のみ残す
            add(IntegrityFindingCode::SymlinkInsideRoot, IntegritySeverity::Warning, entry.path,
                "ルート内を参照するシンボリックリンクです: " + entry.symlink_target);
            continue;
        }

        // 通常ファイルとディレクトリは、親経路にルート外へ出るリンクが無いことを求める
        if (escapes_root(std::deque<std::string>(parent.begin(), parent.end()), links)) {
            add(IntegrityFindingCode::SymlinkEscape, IntegritySeverity::Error, entry.path,
                "親ディレクトリがシンボリックリンク経由でルートの外に出ます");
            continue;
        }
        if (entry.kind == IntegrityEntryKind::Directory) {
            continue;
        }

        // 通常ファイルのサイズを、1件の上限と合計の上限の両方で検査する
        if (entry.size_bytes > input.limits.max_entry_bytes) {
            add(IntegrityFindingCode::SizeLimitExceeded, IntegritySeverity::Error, entry.path,
                "ファイルサイズが1件の上限を超えています");
        }
        if (!total_exceeded) {
            if (entry.size_bytes > input.limits.max_total_bytes - total_bytes) {
                total_exceeded = true;
            } else {
                total_bytes += entry.size_bytes;
            }
        }
        if (!is_sha256_hex(entry.sha256_hex)) {
            add(IntegrityFindingCode::InvalidDigest, IntegritySeverity::Error, entry.path,
                "エントリのSHA-256形式が不正です");
        }
        if (manifest_paths.find(key) == manifest_paths.end()) {
            add(IntegrityFindingCode::UndeclaredFile, IntegritySeverity::Error, entry.path,
                "マニフェストに宣言されていないファイルです");
        }
    }

    // 5: マニフェストとの突き合わせ（比較は大文字小文字を区別しない）
    std::set<std::string> seen_manifest;
    for (const auto& declared : input.manifest) {
        if (const auto problem = check_entry_path(declared.path)) {
            add(problem->code, IntegritySeverity::Error, declared.path, problem->message);
            continue;
        }
        const std::string key = to_lower_ascii(declared.path);
        if (!seen_manifest.insert(key).second) {
            add(IntegrityFindingCode::DuplicatePath, IntegritySeverity::Error, declared.path,
                "マニフェストに同じパスが複数あります（大文字小文字の違いは区別しません）");
            continue;
        }
        if (declared.kind != IntegrityEntryKind::Regular && declared.kind != IntegrityEntryKind::Symlink) {
            add(IntegrityFindingCode::KindMismatch, IntegritySeverity::Error, declared.path,
                "マニフェストで宣言できる種別は通常ファイルかシンボリックリンクです");
            continue;
        }
        // シンボリックリンクの宣言はハッシュとサイズを持たないため、通常ファイルの宣言だけ形式を検査する
        const bool regular_declaration = declared.kind == IntegrityEntryKind::Regular;
        const bool declared_digest_ok = is_sha256_hex(declared.sha256_hex);
        if (regular_declaration && !declared_digest_ok) {
            add(IntegrityFindingCode::InvalidDigest, IntegritySeverity::Error, declared.path,
                "マニフェストのSHA-256形式が不正です");
        }
        const auto found = usable_index.find(key);
        if (found == usable_index.end()) {
            add(IntegrityFindingCode::MissingFile, IntegritySeverity::Error, declared.path,
                "マニフェストに宣言されたファイルがアーカイブにありません");
            continue;
        }
        const auto& entry = input.entries[found->second];
        if (entry.kind != declared.kind) {
            add(IntegrityFindingCode::KindMismatch, IntegritySeverity::Error, declared.path,
                "マニフェストの宣言とアーカイブ内の種別が異なります");
            continue;
        }
        if (!regular_declaration) {
            continue;
        }
        if (declared_digest_ok && is_sha256_hex(entry.sha256_hex) &&
            to_lower_ascii(declared.sha256_hex) != to_lower_ascii(entry.sha256_hex)) {
            add(IntegrityFindingCode::HashMismatch, IntegritySeverity::Error, declared.path,
                "SHA-256がマニフェストと一致しません");
        }
        if (entry.size_bytes != declared.size_bytes) {
            add(IntegrityFindingCode::SizeMismatch, IntegritySeverity::Error, declared.path,
                "バイト数がマニフェストと一致しません");
        }
    }

    // 6: 合計サイズ
    if (total_exceeded) {
        add(IntegrityFindingCode::SizeLimitExceeded, IntegritySeverity::Error, "",
            "通常ファイルの合計サイズが上限を超えています");
    }
    return report;
}

/*
{
  "責務": {
    "to_string(IntegrityFindingCode)": "指摘コードを安定した英字の名前へ変換する"
  },
  "処理": [
    "1: 列挙値に対応する名前を返す"
  ],
  "引数": {
    "code": "変換する指摘コード"
  },
  "戻り値": {
    "name": "指摘コードの名前（例: HashMismatch）"
  }
}
*/
std::string_view to_string(IntegrityFindingCode code) noexcept {
    switch (code) {
    case IntegrityFindingCode::HashMismatch:
        return "HashMismatch";
    case IntegrityFindingCode::SizeMismatch:
        return "SizeMismatch";
    case IntegrityFindingCode::MissingFile:
        return "MissingFile";
    case IntegrityFindingCode::UndeclaredFile:
        return "UndeclaredFile";
    case IntegrityFindingCode::KindMismatch:
        return "KindMismatch";
    case IntegrityFindingCode::PathTraversal:
        return "PathTraversal";
    case IntegrityFindingCode::AbsolutePath:
        return "AbsolutePath";
    case IntegrityFindingCode::UnsafePath:
        return "UnsafePath";
    case IntegrityFindingCode::SymlinkEscape:
        return "SymlinkEscape";
    case IntegrityFindingCode::SymlinkInsideRoot:
        return "SymlinkInsideRoot";
    case IntegrityFindingCode::SizeLimitExceeded:
        return "SizeLimitExceeded";
    case IntegrityFindingCode::ApiVersionMismatch:
        return "ApiVersionMismatch";
    case IntegrityFindingCode::DuplicatePath:
        return "DuplicatePath";
    case IntegrityFindingCode::InvalidDigest:
        return "InvalidDigest";
    }
    return "Unknown";
}

/*
{
  "責務": {
    "to_string(IntegritySeverity)": "重大度を英字の名前へ変換する"
  },
  "処理": [
    "1: 列挙値に対応する名前を返す"
  ],
  "引数": {
    "severity": "変換する重大度"
  },
  "戻り値": {
    "name": "重大度の名前（Warning または Error）"
  }
}
*/
std::string_view to_string(IntegritySeverity severity) noexcept {
    switch (severity) {
    case IntegritySeverity::Warning:
        return "Warning";
    case IntegritySeverity::Error:
        return "Error";
    }
    return "Unknown";
}

} // namespace kadoka::shogi::ai_package
