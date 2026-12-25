#!/usr/bin/env python3
# {
#   責務: [check_python_cert: 実行中の Python で pip と certifi が Issue #151 の最低版以上か確認する]
#   処理: [1: importlib.metadata で pip と certifi の版を読む] [2: 版を数値の組に変換して最低版と比べる] [3: certifi.where() の CA bundle の場所を表示する] [4: 不足があれば違反として表示する]
#   引数: なし
#   戻り値: [終了コード: 最低版を満たせば0、不足または読めない時は1]
#   副作用: [標準出力へ結果を表示する。ファイルは変更しない]
#   エラー: [版が読めない、または certifi が無い時は違反として終了コード1]
#   補足: [最低版は Issue #151 の必須版。tools/requirements-cert.txt と同じ値を保つ]
# }
import importlib.metadata
import re
import sys

MIN_VERSIONS: dict[str, tuple[int, ...]] = {
    "pip": (26, 2, 2),
    "certifi": (2026, 10, 19),
}


# {
#   責務: [parse_version: 版の文字列を数値の組に変換する]
#   引数: [text: 版の文字列（例: 26.3、2026.11.20）]
#   戻り値: [数値の組。先頭の数字だけを各区切りから取り出す]
#   副作用: [なし]
#   エラー: [数字で始まる区切りが無い時は ValueError]
# }
def parse_version(text: str) -> tuple[int, ...]:
    parts: list[int] = []
    for piece in text.split("."):
        match = re.match(r"\d+", piece)
        if match is None:
            raise ValueError(f"版を解釈できません: {text}")
        parts.append(int(match.group(0)))
    return tuple(parts)


# {
#   責務: [is_at_least: 版の組が最低版以上か比べる（桁数が違う時は不足分を0とみなす）]
#   引数: [actual: 実際の版の組] [minimum: 最低版の組]
#   戻り値: [最低版以上なら True]
#   副作用: [なし]
#   エラー: [なし]
# }
def is_at_least(actual: tuple[int, ...], minimum: tuple[int, ...]) -> bool:
    width = max(len(actual), len(minimum))
    a = actual + (0,) * (width - len(actual))
    m = minimum + (0,) * (width - len(minimum))
    return a >= m


# {
#   責務: [installed_version: 配布物名の版を、実行中の環境から読む]
#   引数: [name: 配布物名（pip、certifi）]
#   戻り値: [版の文字列]
#   副作用: [なし]
#   エラー: [配布物が無い時は importlib.metadata.PackageNotFoundError]
# }
def installed_version(name: str) -> str:
    return importlib.metadata.version(name)


# {
#   責務: [main: pip と certifi の版を検査し、結果を表示する]
#   引数: [なし]
#   戻り値: [終了コード: 全て満たせば0、それ以外は1]
#   副作用: [標準出力へ版と CA bundle の場所を表示する]
#   エラー: [版が読めない・解釈できない時は違反として1を返す]
# }
def main() -> int:
    failures: list[str] = []
    for name, minimum in MIN_VERSIONS.items():
        try:
            text = installed_version(name)
            actual = parse_version(text)
        except (importlib.metadata.PackageNotFoundError, ValueError) as error:
            failures.append(f"{name}: 版を確認できません ({error})")
            continue
        shown = ".".join(str(n) for n in minimum)
        print(f"{name} {text} (必要: >= {shown})")
        if not is_at_least(actual, minimum):
            failures.append(f"{name} {text} は最低版 {shown} 未満です")
    try:
        import certifi

        print(f"certifi.where() = {certifi.where()}")
    except ImportError as error:
        failures.append(f"certifi を import できません ({error})")
    for failure in failures:
        print(f"NG: {failure}", file=sys.stderr)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
