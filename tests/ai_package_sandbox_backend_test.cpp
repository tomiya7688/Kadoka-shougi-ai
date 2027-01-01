#include "kadoka/ai_package/sandbox_backend.hpp"
#include "kadoka/ai_package/sandbox_policy.hpp"

#include <algorithm>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

using namespace kadoka::shogi::ai_package;

namespace {

// 実行したチェックの件数と失敗件数。main の終了コードに使う。
int g_assertions = 0;
int g_failures = 0;

/*
{
  "責務": {
    "check": "条件を1件検査し、失敗なら場所と説明を表示する"
  },
  "引数": {
    "ok": "検査する条件の結果",
    "expression": "条件の文字列（表示用）",
    "line": "検査の行番号"
  },
  "副作用": {
    "標準出力": "失敗時に場所を表示する",
    "内部状態": "件数を加算する"
  }
}
*/
void check(bool ok, const char* expression, int line) {
    ++g_assertions;
    if (!ok) {
        ++g_failures;
        std::printf("FAILED line %d: %s\n", line, expression);
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

/*
{
  "責務": {
    "sample_manifest": "全種類の権限と資源を含む有効なmanifestを作る"
  },
  "戻り値": {
    "manifest": "検査を通る見本のmanifest"
  }
}
*/
ManifestPermissions sample_manifest() {
    ManifestPermissions manifest;
    manifest.permissions = {
        {PermissionKind::network, "api.example.com", "モデル配布元から重みを取得するため"},
        {PermissionKind::filesystem, "/models/shogi", "学習済みの重みを読み込むため"},
        {PermissionKind::child_process, "python3", "評価用のヘルパーを起動するため"},
        {PermissionKind::native_library, "libonnxruntime.so", "推論ランタイムを読み込むため"},
        {PermissionKind::environment, "CUDA_VISIBLE_DEVICES", "利用するGPUを選ぶため"},
        {PermissionKind::gpu, "", "探索の行列演算を高速化するため"},
    };
    manifest.resources = {
        {ResourceKind::cpu_cores, 4, "", "並列探索に使うため"},
        {ResourceKind::ram_mb, 8192, "", "置換表と局面キャッシュのため"},
        {ResourceKind::vram_mb, 6144, "", "評価ネットワークを載せるため"},
        {ResourceKind::runtime, 0, "onnxruntime-1.18", "推論の実行環境のため"},
    };
    return manifest;
}

/*
{
  "責務": {
    "contains": "一覧に指定の要素があるかを判定する"
  },
  "引数": {
    "values": "探す対象の一覧",
    "value": "探す要素"
  },
  "戻り値": {
    "found": "含まれていればtrue"
  }
}
*/
template <class T> bool contains(const std::vector<T>& values, const T& value) {
    return std::find(values.begin(), values.end(), value) != values.end();
}

/*
{
  "責務": {
    "issues_contain": "問題一覧に指定の種類があるかを判定する"
  },
  "引数": {
    "issues": "問題一覧",
    "code": "探す問題の種類"
  },
  "戻り値": {
    "found": "1件以上あればtrue"
  }
}
*/
bool issues_contain(const std::vector<ManifestIssue>& issues, ManifestIssueCode code) {
    for (const ManifestIssue& issue : issues) {
        if (issue.code == code)
            return true;
    }
    return false;
}

/*
{
  "責務": {
    "launch_issues_contain": "起動設定の問題一覧に指定の種類があるかを判定する"
  },
  "引数": {
    "issues": "起動設定の問題一覧",
    "code": "探す問題の種類"
  },
  "戻り値": {
    "found": "1件以上あればtrue"
  }
}
*/
bool launch_issues_contain(const std::vector<LaunchConfigIssue>& issues, LaunchConfigIssueCode code) {
    for (const LaunchConfigIssue& issue : issues) {
        if (issue.code == code) {
            return true;
        }
    }
    return false;
}

/*
{
  "責務": {
    "FixedCapabilityBackend": "テスト用に、強制できる項目を指定できるbackend"
  },
  "フィールド": {
    "features": "強制できると報告する項目の一覧"
  },
  "補足": [
    "本物のOS backendではない。能力報告と prepare の判定を検査するための見本"
  ]
}
*/
class FixedCapabilityBackend final : public SandboxBackend {
  public:
    /*
    {
      "責務": {
        "FixedCapabilityBackend": "強制できる項目の一覧を受け取る"
      },
      "引数": {
        "features": "強制できると報告する項目"
      },
      "副作用": {
        "内部状態": "項目の一覧を保持する"
      }
    }
    */
    explicit FixedCapabilityBackend(std::vector<SandboxFeature> features) : features_(std::move(features)) {}

    /*
    {
      "責務": {
        "name": "テスト用の識別名を返す"
      },
      "戻り値": {
        "name": "fixed-test"
      }
    }
    */
    [[nodiscard]] std::string name() const override {
        return "fixed-test";
    }

    /*
    {
      "責務": {
        "capabilities": "保持している項目を強制可能として報告する"
      },
      "戻り値": {
        "report": "隔離ありとして、保持している項目を返す"
      }
    }
    */
    [[nodiscard]] SandboxCapabilityReport capabilities() const override {
        SandboxCapabilityReport report{};
        report.backend_name = name();
        report.provides_isolation = true;
        report.enforceable_features = features_;
        return report;
    }

  private:
    std::vector<SandboxFeature> features_;
};

} // namespace

int main() {
    // 1. 空のmanifestは全て拒否のポリシーになる
    {
        const SandboxPolicy empty = PolicyBuilder{}.build(ManifestPermissions{});
        CHECK(!empty.network.allowed);
        CHECK(!empty.child_process.allowed);
        CHECK(!empty.native_library.allowed);
        CHECK(!empty.gpu.allowed);
        CHECK(empty.filesystem.read_roots.empty() && empty.filesystem.write_roots.empty());
        // 2. 空のmanifestでは資源の上限が設定されない（未要求）
        CHECK(!empty.limits.cpu_cores.has_value() && !empty.limits.memory_mb.has_value());
    }

    // 3. network の要求は許可とホスト一覧に反映される
    {
        ManifestPermissions manifest;
        manifest.permissions = {{PermissionKind::network, "api.example.com", "重みを取得するため"}};
        const SandboxPolicy policy = PolicyBuilder{}.build(manifest);
        CHECK(policy.network.allowed);
        CHECK(policy.network.allowed_hosts == std::vector<std::string>{"api.example.com"});
    }

    // 4. filesystem の要求は読み取りのルートになり、書き込みは許可されない
    {
        ManifestPermissions manifest;
        manifest.permissions = {{PermissionKind::filesystem, "/models/shogi", "重みを読むため"}};
        const SandboxPolicy policy = PolicyBuilder{}.build(manifest);
        CHECK(policy.filesystem.read_roots == std::vector<std::string>{"/models/shogi"});
        CHECK(policy.filesystem.write_roots.empty());
    }

    // 5. child_process の要求は起動できるプログラム名に反映される
    {
        ManifestPermissions manifest;
        manifest.permissions = {{PermissionKind::child_process, "python3", "評価ヘルパーのため"}};
        const SandboxPolicy policy = PolicyBuilder{}.build(manifest);
        CHECK(policy.child_process.allowed);
        CHECK(policy.child_process.allowed_programs == std::vector<std::string>{"python3"});
    }

    // 6. native_library の要求はライブラリの一覧に反映される
    {
        ManifestPermissions manifest;
        manifest.permissions = {{PermissionKind::native_library, "libonnxruntime.so", "推論のため"}};
        const SandboxPolicy policy = PolicyBuilder{}.build(manifest);
        CHECK(policy.native_library.allowed);
        CHECK(policy.native_library.libraries == std::vector<std::string>{"libonnxruntime.so"});
    }

    // 7. environment の要求は環境変数の許可一覧に反映される
    {
        ManifestPermissions manifest;
        manifest.permissions = {{PermissionKind::environment, "CUDA_VISIBLE_DEVICES", "GPUを選ぶため"}};
        const SandboxPolicy policy = PolicyBuilder{}.build(manifest);
        CHECK(policy.environment.allowlist == std::vector<std::string>{"CUDA_VISIBLE_DEVICES"});
    }

    // 8. gpu の要求は許可になり、空の対象は既定デバイスを表す
    {
        ManifestPermissions manifest;
        manifest.permissions = {{PermissionKind::gpu, "", "行列演算のため"}};
        const SandboxPolicy policy = PolicyBuilder{}.build(manifest);
        CHECK(policy.gpu.allowed);
        CHECK(policy.gpu.device.empty());
    }

    // 9-12. 資源の要求は上限と実行環境名に反映される
    {
        const SandboxPolicy policy = PolicyBuilder{}.build(sample_manifest());
        CHECK(policy.limits.cpu_cores.has_value() && *policy.limits.cpu_cores == 4);
        CHECK(policy.limits.memory_mb.has_value() && *policy.limits.memory_mb == 8192);
        CHECK(policy.limits.vram_mb.has_value() && *policy.limits.vram_mb == 6144);
        CHECK(policy.limits.runtime == "onnxruntime-1.18");
    }

    // 13. 全種類を含むmanifestは、各項目が同時に反映される
    {
        const SandboxPolicy policy = PolicyBuilder{}.build(sample_manifest());
        CHECK(policy.network.allowed && policy.child_process.allowed && policy.native_library.allowed);
        CHECK(policy.gpu.allowed && policy.filesystem.write_roots.empty());
    }

    // 14. 未知の権限の種類は fail closed で拒否し、unknown_permission を返す
    {
        ManifestPermissions manifest;
        manifest.permissions = {{static_cast<PermissionKind>(99), "x", "理由"}};
        bool thrown = false;
        std::vector<ManifestIssue> issues;
        try {
            (void)PolicyBuilder{}.build(manifest);
        } catch (const SandboxPolicyError& error) {
            thrown = true;
            issues = error.issues();
        }
        CHECK(thrown);
        CHECK(issues_contain(issues, ManifestIssueCode::unknown_permission));
        CHECK(!issues.empty() && issues[0].path == "$.permissions[0].kind");
    }

    // 15. 未知の資源の種類は unknown_resource として拒否する
    {
        ManifestPermissions manifest;
        manifest.resources = {{static_cast<ResourceKind>(99), 1, "", "理由"}};
        bool thrown = false;
        std::vector<ManifestIssue> issues;
        try {
            (void)PolicyBuilder{}.build(manifest);
        } catch (const SandboxPolicyError& error) {
            thrown = true;
            issues = error.issues();
        }
        CHECK(thrown);
        CHECK(issues_contain(issues, ManifestIssueCode::unknown_resource));
    }

    // 16. 理由の欠落など manifest の不備は validate の問題として拒否する
    {
        ManifestPermissions manifest;
        manifest.permissions = {{PermissionKind::network, "api.example.com", ""}};
        bool thrown = false;
        std::vector<ManifestIssue> issues;
        try {
            (void)PolicyBuilder{}.build(manifest);
        } catch (const SandboxPolicyError& error) {
            thrown = true;
            issues = error.issues();
        }
        CHECK(thrown);
        CHECK(issues_contain(issues, ManifestIssueCode::missing_reason));
    }

    // 17. 空のポリシーは、拒否の項目を固定の順序で全て要求する
    {
        const std::vector<SandboxFeature> required = required_enforcement(SandboxPolicy{});
        const std::vector<SandboxFeature> expected = {
            SandboxFeature::network,       SandboxFeature::filesystem_read, SandboxFeature::filesystem_write,
            SandboxFeature::child_process, SandboxFeature::native_library,  SandboxFeature::environment,
            SandboxFeature::gpu,
        };
        CHECK(required == expected);
    }

    // 18. 許可された項目と上限つきの資源は、上限だけが要求になる
    {
        const std::vector<SandboxFeature> required = required_enforcement(PolicyBuilder{}.build(sample_manifest()));
        CHECK(contains(required, SandboxFeature::cpu_limit));
        CHECK(contains(required, SandboxFeature::memory_limit));
        CHECK(contains(required, SandboxFeature::vram_limit));
        CHECK(!contains(required, SandboxFeature::network));
        CHECK(!contains(required, SandboxFeature::gpu));
        CHECK(contains(required, SandboxFeature::filesystem_write));
    }

    // 19. NullSandboxBackend は隔離なしを報告し、強制できる項目を持たない
    {
        const NullSandboxBackend backend{};
        const SandboxCapabilityReport report = backend.capabilities();
        CHECK(backend.name() == "null-sandbox");
        CHECK(report.backend_name == "null-sandbox");
        CHECK(!report.provides_isolation);
        CHECK(report.enforceable_features.empty());
        CHECK(!report.can_enforce(SandboxFeature::network));
    }

    // 20. 拒否の項目を持つ要求は、既定の NullSandboxBackend では拒否される
    {
        const NullSandboxBackend backend{};
        SandboxLaunchConfig launch{};
        launch.executable = "/opt/ai/runner";
        const SandboxPrepareResult result = backend.prepare(SandboxPolicy{}, launch);
        CHECK(result.status == SandboxPrepareStatus::refused);
        CHECK(!result.can_launch());
        CHECK(contains(result.unsupported_features, SandboxFeature::network));
    }

    // 21. 明示の許可があれば、未隔離のまま受理され、未対応の一覧は残る
    {
        const NullSandboxBackend backend{NullSandboxBackendOptions{true}};
        SandboxLaunchConfig launch{};
        launch.executable = "/opt/ai/runner";
        const SandboxPrepareResult result = backend.prepare(SandboxPolicy{}, launch);
        CHECK(result.status == SandboxPrepareStatus::accepted_unisolated);
        CHECK(result.can_launch());
        CHECK(result.unsupported_features == required_enforcement(SandboxPolicy{}));
    }

    // 22. 許可があっても、実行ファイルが空なら拒否される
    {
        const NullSandboxBackend backend{NullSandboxBackendOptions{true}};
        const SandboxPrepareResult result = backend.prepare(SandboxPolicy{}, SandboxLaunchConfig{});
        CHECK(result.status == SandboxPrepareStatus::refused);
        CHECK(result.unsupported_features.empty());
    }

    // 23. 全項目を強制できる backend は、要求が満たされた状態で accepted になる
    {
        const FixedCapabilityBackend backend({
            SandboxFeature::network,
            SandboxFeature::filesystem_read,
            SandboxFeature::filesystem_write,
            SandboxFeature::child_process,
            SandboxFeature::native_library,
            SandboxFeature::environment,
            SandboxFeature::gpu,
            SandboxFeature::cpu_limit,
            SandboxFeature::memory_limit,
            SandboxFeature::vram_limit,
            SandboxFeature::allowlist_contents,
        });
        SandboxLaunchConfig launch{};
        launch.executable = "/opt/ai/runner";
        const SandboxPrepareResult result = backend.prepare(PolicyBuilder{}.build(sample_manifest()), launch);
        CHECK(result.status == SandboxPrepareStatus::accepted);
        CHECK(result.unsupported_features.empty());
        CHECK(backend.capabilities().provides_isolation);
    }

    // 24. 強制できない項目が1つでもあれば、その項目だけが未対応として返る
    {
        const FixedCapabilityBackend backend({SandboxFeature::network});
        SandboxLaunchConfig launch{};
        launch.executable = "/opt/ai/runner";
        const SandboxPrepareResult result = backend.prepare(SandboxPolicy{}, launch);
        CHECK(result.status == SandboxPrepareStatus::refused);
        CHECK(!contains(result.unsupported_features, SandboxFeature::network));
        CHECK(contains(result.unsupported_features, SandboxFeature::child_process));
    }

    // 25. 許可一覧があれば allowlist_contents が要求され、その項目を強制できない未隔離 backend は拒否する
    {
        const NullSandboxBackend backend{};
        SandboxPolicy open{};
        open.network.allowed = true;
        open.filesystem.read_roots = {"/data"};
        open.filesystem.write_roots = {"/data/out"};
        open.child_process.allowed = true;
        open.native_library.allowed = true;
        open.environment.allowlist = {"PATH"};
        open.gpu.allowed = true;
        SandboxLaunchConfig launch{};
        launch.executable = "/opt/ai/runner";
        const SandboxPrepareResult result = backend.prepare(open, launch);
        CHECK(result.status == SandboxPrepareStatus::refused);
        CHECK(required_enforcement(open) == std::vector<SandboxFeature>{SandboxFeature::allowlist_contents});
    }

    // 26. 資源の上限を要求すると、対応する上限の項目が必要になり、未対応なら拒否される
    {
        SandboxPolicy limited{};
        limited.network.allowed = true;
        limited.filesystem.read_roots = {"/data"};
        limited.filesystem.write_roots = {"/data/out"};
        limited.child_process.allowed = true;
        limited.native_library.allowed = true;
        limited.environment.allowlist = {"PATH"};
        limited.gpu.allowed = true;
        limited.limits.memory_mb = 1024;
        CHECK(required_enforcement(limited) ==
              (std::vector<SandboxFeature>{SandboxFeature::allowlist_contents, SandboxFeature::memory_limit}));
        SandboxLaunchConfig launch{};
        launch.executable = "/opt/ai/runner";
        CHECK(NullSandboxBackend{}.prepare(limited, launch).status == SandboxPrepareStatus::refused);
    }

    // 27. 能力報告は強制できる項目だけを can_enforce で返す
    {
        SandboxCapabilityReport report{};
        report.enforceable_features = {SandboxFeature::gpu};
        CHECK(report.can_enforce(SandboxFeature::gpu));
        CHECK(!report.can_enforce(SandboxFeature::network));
    }

    // 28. 項目の名前は固定の文字列で返り、JSON の名前と一致する
    {
        CHECK(sandbox_feature_name(SandboxFeature::network) == "network");
        CHECK(sandbox_feature_name(SandboxFeature::vram_limit) == "vram_limit");
        CHECK(sandbox_feature_name(SandboxFeature::filesystem_write) == "filesystem_write");
    }

    // 29. 正しい起動設定には問題が無く、作業ディレクトリが空でも問題にならない
    {
        SandboxLaunchConfig launch{};
        launch.executable = "/opt/ai/runner";
        launch.arguments = {"--threads", "4"};
        launch.environment = {{"PATH", "/usr/bin"}, {"CUDA_VISIBLE_DEVICES", "0"}};
        CHECK(validate_launch_config(launch).empty());
        CHECK(launch.working_directory.empty());
    }

    // 30. 実行ファイルが空の起動設定は empty_executable として報告される
    {
        const std::vector<LaunchConfigIssue> issues = validate_launch_config(SandboxLaunchConfig{});
        CHECK(issues.size() == 1);
        CHECK(launch_issues_contain(issues, LaunchConfigIssueCode::empty_executable));
        CHECK(!issues.empty() && issues[0].path == "$.executable");
    }

    // 31. 引数・作業ディレクトリ・実行ファイルのNUL文字は、場所つきで報告される
    {
        SandboxLaunchConfig launch{};
        launch.executable = std::string("/opt/ai/run\0ner", 15);
        launch.arguments = {"ok", std::string("bad\0arg", 7)};
        launch.working_directory = std::string("/tmp\0x", 6);
        const std::vector<LaunchConfigIssue> issues = validate_launch_config(launch);
        CHECK(issues.size() == 3);
        CHECK(launch_issues_contain(issues, LaunchConfigIssueCode::nul_character));
        CHECK(!issues.empty() && issues[0].path == "$.executable");
        CHECK(issues.size() == 3 && issues[1].path == "$.arguments[1]");
        CHECK(issues.size() == 3 && issues[2].path == "$.working_directory");
    }

    // 32. 環境変数名の空・'='の混入・重複は、それぞれ区別して報告される
    {
        SandboxLaunchConfig launch{};
        launch.executable = "/opt/ai/runner";
        launch.environment = {{"", "x"}, {"A=B", "y"}, {"PATH", "/usr/bin"}, {"PATH", "/bin"}};
        const std::vector<LaunchConfigIssue> issues = validate_launch_config(launch);
        CHECK(issues.size() == 3);
        CHECK(launch_issues_contain(issues, LaunchConfigIssueCode::empty_environment_name));
        CHECK(launch_issues_contain(issues, LaunchConfigIssueCode::environment_name_has_equals));
        CHECK(launch_issues_contain(issues, LaunchConfigIssueCode::duplicate_environment_name));
        CHECK(!issues.empty() && issues[0].path == "$.environment[0].name");
    }

    // 33. 形式が不正な起動設定は、許可があっても prepare で拒否され、理由が残る
    {
        const NullSandboxBackend backend{NullSandboxBackendOptions{true}};
        SandboxLaunchConfig launch{};
        launch.executable = "/opt/ai/runner";
        launch.environment = {{"PATH", "/usr/bin"}, {"PATH", "/bin"}};
        const SandboxPrepareResult result = backend.prepare(SandboxPolicy{}, launch);
        CHECK(result.status == SandboxPrepareStatus::refused);
        CHECK(result.unsupported_features.empty());
        CHECK(!result.message.empty());
    }

    // 34. 既定の許可は未隔離を認めず、能力報告は同じ内容同士で等しいと判定される
    {
        const FixedCapabilityBackend fixed({SandboxFeature::network});
        CHECK(!fixed.allows_unenforced_policy());
        const NullSandboxBackend null_backend{};
        CHECK(!null_backend.allows_unenforced_policy());
        CHECK(NullSandboxBackend{NullSandboxBackendOptions{true}}.allows_unenforced_policy());
        CHECK(null_backend.capabilities() == NullSandboxBackend{}.capabilities());
        CHECK(!(fixed.capabilities() == null_backend.capabilities()));
    }

    std::printf("assertions: %d, failures: %d\n", g_assertions, g_failures);
    return g_failures == 0 ? 0 : 1;
}
