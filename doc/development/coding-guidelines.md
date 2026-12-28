# Coding Guidelines

- 目的: Kadoka Shougi AI の既定の実装規約の英語版（補助翻訳）を定めます。
- 状態: 補助翻訳（日本語正本は coding-guidelines.ja.md。全節を日本語へ移行済み）
- 最終確認日: 2026-12-05
- 行数の理由: 既定の実装規約を全項目1文書にまとめているため。分割は別作業とします。

The Japanese document [コーディング規約](coding-guidelines.ja.md) is the canonical text for all sections. This English document is a supplemental translation; if the two differ, the Japanese document governs.

This document defines the default implementation rules for Kadoka Shougi AI. The goal is to keep the codebase easy to extend while preserving direct, low-overhead implementations in performance-critical engine code.

## 1. Language and build baseline

- Application and engine code use C++20 by default.
- C-style or C implementations are allowed when profiling or the component contract makes the performance reason clear.
- New code must build without compiler extensions unless there is a documented platform requirement.
- Prefer standard-library facilities over adding dependencies for small utilities.

## 2. Architecture boundary: shogi core vs AI

The shogi core is the source of truth for rules and legality. AI implementations must not duplicate or redefine the rules.

The intended boundary is:

```text
Position / game state
        ↓
common AI interface
        ↓
AI implementation / adapter
        ↓
Move
        ↓
shogi core legality validation
```

Rules:

- Adding a new AI must not require changing the shogi rule implementation.
- AI-specific settings must not leak into the core move or position types unless they are genuinely game-level concepts.
- External engines, Python models, learned models, and experimental implementations connect through adapters.
- If an AI returns an illegal move, the core reports the illegal result; the AI does not become a second rules authority.
- Shared rule logic such as nifu, promotion restrictions, king safety, and pawn-drop mate belongs in the core.

## 3. UPD Commander Base Design policy

For non-hot-path application logic, use the design principles from:

- https://github.com/tomiya7688/upd-commander-base-design

The default responsibility split is:

- **Commander**: coordinates a use case and controls the sequence of work.
- **Messenger**: carries requests, results, and cross-boundary communication.
- **Processing**: performs the actual domain operation.

Avoid bypassing layers casually. A UI component should not directly reach into unrelated processing internals when a Commander/Messenger boundary is appropriate.

### Good candidates for Commander/Messenger/Processing

- UI flows
- configuration management
- match orchestration
- dataset management
- model management
- training-job management
- model download / registry operations
- non-hot-path application services

### Performance-first exceptions

Do not mechanically apply the Commander structure to code where abstraction overhead harms the purpose of the component.

Performance-first areas include:

- board representation
- attack detection
- move generation
- legality filtering
- search loops
- evaluation hot paths
- model inference inner loops
- time-critical routing
- Hyper Fast and similar latency-oriented engines

In these areas, prefer direct data flow, cache-friendly layouts, fewer allocations, and measurable performance. Keep the public boundary clean even when the internals are intentionally low-level.

## 4. Naming

Use these defaults:

- types, classes, structs, enums: `PascalCase`
- functions and variables: `snake_case`
- constants: `kPascalCase`
- files: `snake_case.hpp` / `snake_case.cpp`
- private data members: `snake_case_`

Prefer domain names over generic names such as `Manager`, `Util`, or `Helper` when a more precise responsibility exists.

## 5. Ownership and lifetime

- Prefer automatic storage and value types first.
- Use `std::unique_ptr` for exclusive heap ownership.
- Use `std::shared_ptr` only when shared ownership is actually required.
- Raw pointers and references are non-owning unless a local API explicitly documents otherwise.
- Use RAII for resources.
- Avoid global mutable state.
- Keep ownership visible at API boundaries.

## 6. Const-correctness and data access

- Mark read-only member functions `const`.
- Pass large read-only objects by `const&` where copying is not intentional.
- Use immutable transformations when they simplify correctness; optimize to make/unmake or mutable buffers only when profiling justifies the change.
- Prefer narrow interfaces over exposing internal containers for modification.

## 7. Enums and configuration

- Use `enum class` for piece types, colors, modes, states, and similar closed sets.
- Avoid magic integers and magic strings.
- Use named constants for fixed implementation constants.
- Use a configuration struct when a function would otherwise gain multiple boolean or loosely related scalar parameters.
- Configuration used for training, benchmarking, or official model generation must be serializable or otherwise reproducible.

## 8. Errors and expected failures

Do not use exceptions as normal control flow.

Expected runtime outcomes should use explicit result/status handling when practical, for example:

- illegal move
- timeout
- cancelled search
- unavailable model
- incompatible model format
- invalid training sample

Exceptions remain appropriate for programmer errors, invalid construction input, parse failures where the caller explicitly expects exception-based parsing, and unrecoverable invariant violations.

## 9. Logging and reproducibility

Library and engine code should not write arbitrary output directly to `std::cout`.

Use a controlled logging or reporting boundary so CLI, GUI, tests, and dataset-generation tools can choose how output is handled.

For training, league matches, benchmarks, and reproducibility-sensitive runs, retain enough metadata to reconstruct the run, including as applicable:

- random seed
- model and checkpoint version
- AI configuration
- search configuration
- time limit / time-control settings
- dataset version or manifest
- opponent identity / configuration
- build or package version

## 10. Tests

Rule changes require focused regression tests.

Prefer compact SFEN positions that isolate one rule. Important shogi-specific cases include:

- nifu
- pawn-drop mate (`uchi-fuzume`)
- leaving the king in check
- discovered attacks on the king
- promotion and non-promotion
- mandatory promotion / dead-rank movement
- drops and hand accounting
- check and checkmate behavior
- repetition / perpetual-check adjudication when implemented

Keep rule fixes separate from AI-strength tuning when possible. A rules regression should be reviewable without also evaluating evaluation weights or search heuristics.

## 11. Structured comments

New or changed C++ class/struct and function/method declarations must have a
JSON-like comment block immediately before the declaration. Use the semantic
keys from the
[JSON-like Comment Outs specification](https://github.com/tomiya7688/Json-like-comment-outs/blob/main/docs/jp/SPECIFICATION.md)
in the language the team reads most easily.

- Classes and structs must describe their responsibility and principal fields.
- Functions and methods must describe responsibility, action, parameters, and return value.
- Comments inside implementations remain ordinary comments. Use them to explain intent,
  non-obvious algorithms, and non-obvious local state rather than restating each line.
- Keep the comment accurate when the declaration or behavior changes.

C++ example:

```cpp
// {
//   責務: [TrainingRecipe: 学習recipeと検証対象の項目を保持する]
//   フィールド: [datasets: 使用datasetと重み / config_hash: 学習設定の識別子]
// }
struct TrainingRecipe {
    // ...
};

// {
//   責務: [validate_recipe: 学習recipeの制約を検証する]
//   処理: [1: 必須値と重みを確認する]
//   引数: [recipe: 検証対象]
//   戻り値: [void: 不正ならinvalid_argumentを送出する]
// }
void validate_recipe(const TrainingRecipe& recipe);
```

A code change that adds or changes declarations without these blocks is returned
for correction.

## 12. Formatting

`.clang-format` is the repository formatting source of truth. Install the pinned
`clang-format==18.1.8` from `tools/requirements-format.txt` into your development
environment. Check `clang-format --version` before formatting.

Typical usage:

```bash
python -m pip install --no-deps -r tools/requirements-format.txt
clang-format -i path/to/changed.cpp path/to/changed.hpp
clang-format --dry-run --Werror path/to/changed.cpp path/to/changed.hpp
```

Pass only the C/C++ files changed by the task. Do not pass generated build
output, vendor files, or unrelated working-tree changes. Run `-i`, then
`--dry-run --Werror` and the related tests before review. Avoid large
format-only rewrites mixed with functional changes.

## 13. Static analysis

`.clang-tidy` defines the baseline static-analysis policy.

The initial check set focuses on:

- bug-prone constructs
- performance issues
- portability problems

Example CMake usage:

```bash
cmake -S . -B build -DCMAKE_CXX_CLANG_TIDY=clang-tidy
cmake --build build
```

Static-analysis fixes should remain understandable and should not introduce abstraction or allocations into hot paths merely to silence a warning. Suppressions must be local and justified.

The CI-equivalent quality gate on Ubuntu uses these commands from the repository root:

```bash
python -m pip install --no-deps -r tools/requirements-format.txt
sudo apt-get update && sudo apt-get install --yes clang-tidy
BASE_SHA="$(git merge-base origin/main HEAD)"
git diff --diff-filter=ACMR --name-only -z "$BASE_SHA...HEAD" -- '*.cpp' '*.hpp' '*.h' | xargs -0 --no-run-if-empty clang-format --dry-run --Werror
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON -DCMAKE_CXX_CLANG_TIDY=clang-tidy
cmake --build build --config Release --parallel 2
ctest --test-dir build -C Release --output-on-failure
```

The format check covers C++ source and header files changed since the branch point. CMake runs clang-tidy as each target is compiled; the normal CTest suite remains the test gate.

### Running through CMake

A configured build directory provides these targets. They are not part of the default build.

```bash
cmake -S . -B build
cmake --build build --target kadoka_format_check   # check formatting
cmake --build build --target kadoka_format         # format (rewrites files)
cmake --build build --target kadoka_lint           # clang-tidy
```

- They cover `.cpp`, `.hpp` and `.h` files changed since the merge base, including uncommitted and untracked files. The base defaults to `origin/main`; override it with `-DKADOKA_QUALITY_BASE=<rev>`.
- Select tool executables with `-DKADOKA_CLANG_FORMAT=` and `-DKADOKA_CLANG_TIDY=`. A missing tool is a failure, not a skip.
- `kadoka_lint` needs `compile_commands.json`, so use a Ninja or Makefile generator. A changed header selects the translation units that include it directly or indirectly. It fails when a changed file cannot be analyzed in the current configuration.
- clang-tidy warnings are printed but do not fail the target, because `WarningsAsErrors` is empty (the same as CI). Analysis errors do fail it.

## 14. Hot-path review rule

Before adding a layer, allocation, virtual dispatch, lock, container conversion, or string operation to a frequently executed engine path, ask whether the operation is required by the component contract.

If performance is part of the feature contract:

1. keep the implementation direct,
2. measure before and after meaningful changes,
3. document non-obvious optimizations,
4. keep the external API stable where possible.

## 14. Quick rules for implementation agents

Use this checklist before submitting code:

01. Core rules remain centralized in the shogi core.
02. A new AI connects through an interface/adapter rather than editing rule code.
03. Commander/Messenger/Processing is used for non-hot-path application flows where it improves separation.
04. Search, move generation, evaluation, and inference hot paths may use direct low-level code.
05. Names follow repository conventions.
06. Ownership is explicit; `unique_ptr` is preferred over shared ownership.
07. Expected failures use explicit status/result handling where practical.
08. No uncontrolled `std::cout` is added to library code.
09. New rule behavior has a compact regression test.
10. Touched C/C++ files are formatted and major clang-tidy findings are addressed or justified.
11. README stays concise; detailed specifications belong under `doc/`.

## Inheritance conventions (required review criteria)

### Prohibition: multi-level inheritance rooted in a concrete class

- **A class C must not inherit from a class B that inherits from a concrete class A.** In other words, `concrete A → B → C` is prohibited whether B is concrete or abstract.
- **`abstract A → concrete B → C` does not violate this prohibition.** It still requires design and readability review.
- This rule alone does not prohibit a single inheritance step such as `concrete A → B`. Always follow stricter existing project rules, such as a rule that prohibits inheriting from concrete classes at all.
- Implicit root types such as `Object`, `System.Object`, and `java.lang.Object`, along with interface inheritance and implementation, are outside this violation check.

### Design principles before choosing inheritance

- **Avoid inheriting from classes with concrete behavior by default.** The same applies to abstract classes that contain concrete implementations. Prefer delegation or composition when the inheritance relationship has no meaning of its own and exists only to reuse behavior.
- Consider inheritance only when the base and derived types share a meaningful shape or contract, or when there is a reasonable expectation that more types with the same shape will be needed. Do not create an abstraction or hierarchy merely because it might be useful someday.
- Reject inheritance in review when the hierarchy is hard to follow, responsibilities are unclear, changes have excessive impact, or substitutability does not hold, even if it is formally permitted. Passing the prohibition check does not mean the design is approved.

### Scope and exceptions

- A deliberately adopted inheritance structure is exempt only when its rationale and scope are documented in the project's design source of truth. Existing code with the same structure is not, by itself, a reason for an exception.
- Distinguish the inheritance rules of languages accepted as input by compilers or analyzers, samples, and test fixtures from this project's own implementation rules.
- Apply this rule to new and modified project-owned code. It does not require mass changes to unrelated existing code.
