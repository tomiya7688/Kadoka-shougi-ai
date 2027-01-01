#include "kadoka/ai_package/sandbox_backend.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::shogi::ai_package {
namespace {

/*
{
  "責務": {
    "contains_feature": "項目の一覧に指定の項目が含まれるかを判定する"
  },
  "引数": {
    "features": "項目の一覧",
    "feature": "探す項目"
  },
  "戻り値": {
    "found": "含まれていればtrue"
  }
}
*/
bool contains_feature(const std::vector<SandboxFeature>& features, SandboxFeature feature) {
    return std::find(features.begin(), features.end(), feature) != features.end();
}

/*
{
  "責務": {
    "contains_nul": "文字列にNUL文字が含まれるかを判定する"
  },
  "引数": {
    "text": "検査する文字列"
  },
  "戻り値": {
    "found": "NUL文字が含まれていればtrue"
  }
}
*/
bool contains_nul(const std::string& text) {
    return text.find('\0') != std::string::npos;
}

/*
{
  "責務": {
    "add_issue": "起動設定の問題1件を一覧へ追加する"
  },
  "引数": {
    "issues": "問題の一覧（追加先）",
    "code": "問題の種類",
    "path": "問題のある場所",
    "message": "人が読むための理由"
  },
  "副作用": {
    "内部状態": "issues に1件加える"
  }
}
*/
void add_issue(std::vector<LaunchConfigIssue>& issues, LaunchConfigIssueCode code, std::string path,
               std::string message) {
    issues.push_back(LaunchConfigIssue{code, std::move(path), std::move(message)});
}

} // namespace

/*
{
  "責務": {
    "validate_launch_config": "起動設定の形式を検査し、問題の一覧を返す（起動はしない）"
  },
  "処理": [
    "実行ファイルが空なら問題にする",
    "実行ファイル・引数・作業ディレクトリ・環境変数の名前と値にNUL文字があれば問題にする",
    "環境変数名の空・'='の混入・重複を問題にする",
    "作業ディレクトリが空の場合は既定（runner または backend が決める）として扱い、検査しない"
  ],
  "引数": {
    "launch": "検査する起動設定"
  },
  "戻り値": {
    "issues": "見つかった問題の一覧。空なら形式は正しい"
  },
  "副作用": {
    "内部状態": "なし。プロセスは起動しない"
  }
}
*/
std::vector<LaunchConfigIssue> validate_launch_config(const SandboxLaunchConfig& launch) {
    std::vector<LaunchConfigIssue> issues;

    // 実行ファイルが無い起動は、どの隔離方式でも意味がない
    if (launch.executable.empty()) {
        add_issue(issues, LaunchConfigIssueCode::empty_executable, "$.executable",
                  "実行ファイルが空のため、起動できません");
    }
    if (contains_nul(launch.executable)) {
        add_issue(issues, LaunchConfigIssueCode::nul_character, "$.executable",
                  "実行ファイルの名前にNUL文字が含まれています");
    }

    // 引数はOSへそのまま渡されるため、NUL文字があると途中で切れてしまう
    for (std::size_t i = 0; i < launch.arguments.size(); ++i) {
        if (contains_nul(launch.arguments[i])) {
            add_issue(issues, LaunchConfigIssueCode::nul_character, "$.arguments[" + std::to_string(i) + "]",
                      "引数にNUL文字が含まれています");
        }
    }

    // 作業ディレクトリが空なら既定に任せる。空でなければNUL文字だけを検査する
    if (contains_nul(launch.working_directory)) {
        add_issue(issues, LaunchConfigIssueCode::nul_character, "$.working_directory",
                  "作業ディレクトリにNUL文字が含まれています");
    }

    // 環境変数の名前と値を検査する。重複は後から出現したものを報告する
    std::vector<std::string> seen_names;
    for (std::size_t i = 0; i < launch.environment.size(); ++i) {
        const std::string& name = launch.environment[i].first;
        const std::string path = "$.environment[" + std::to_string(i) + "]";
        if (name.empty()) {
            add_issue(issues, LaunchConfigIssueCode::empty_environment_name, path + ".name", "環境変数名が空です");
        } else if (name.find('=') != std::string::npos) {
            add_issue(issues, LaunchConfigIssueCode::environment_name_has_equals, path + ".name",
                      "環境変数名に '=' が含まれています");
        }
        if (contains_nul(name) || contains_nul(launch.environment[i].second)) {
            add_issue(issues, LaunchConfigIssueCode::nul_character, path,
                      "環境変数の名前または値にNUL文字が含まれています");
        }
        if (std::find(seen_names.begin(), seen_names.end(), name) != seen_names.end()) {
            add_issue(issues, LaunchConfigIssueCode::duplicate_environment_name, path + ".name",
                      "環境変数名が重複しています");
        } else {
            seen_names.push_back(name);
        }
    }
    return issues;
}

/*
{
  "責務": {
    "can_enforce": "指定の項目を強制できるかを判定する"
  },
  "引数": {
    "feature": "判定する項目"
  },
  "戻り値": {
    "enforceable": "強制できる項目の一覧に含まれていればtrue"
  }
}
*/
bool SandboxCapabilityReport::can_enforce(SandboxFeature feature) const noexcept {
    // 一覧の要素数は小さいため、線形探索で十分
    return contains_feature(enforceable_features, feature);
}

/*
{
  "責務": {
    "prepare": "ポリシーと起動設定を検査し、起動してよいかを判定する"
  },
  "処理": [
    "validate_launch_config で起動設定の形式に問題があれば拒否する（実行ファイルが空を含む）",
    "ポリシーの要求項目を required_enforcement で求める",
    "capabilities の報告に無い要求項目を未対応として集める",
    "未対応が無ければ accepted、あれば allows_unenforced_policy の許可に応じて判定する"
  ],
  "引数": {
    "policy": "判定するサンドボックスポリシー",
    "launch": "起動しようとするプロセスの設定"
  },
  "戻り値": {
    "result": "判定の結果、未対応の項目、理由"
  },
  "副作用": {
    "内部状態": "なし。プロセスは起動しない"
  }
}
*/
SandboxPrepareResult SandboxBackend::prepare(const SandboxPolicy& policy, const SandboxLaunchConfig& launch) const {
    SandboxPrepareResult result{};

    // 起動設定の形式が不正なら、どの隔離方式でも起動の意味がないので最初に拒否する
    const std::vector<LaunchConfigIssue> issues = validate_launch_config(launch);
    if (!issues.empty()) {
        result.status = SandboxPrepareStatus::refused;
        result.message = issues.front().message;
        return result;
    }

    // ポリシーが要求する項目のうち、backend が強制できないものを集める
    const SandboxCapabilityReport report = capabilities();
    for (SandboxFeature feature : required_enforcement(policy)) {
        if (!report.can_enforce(feature)) {
            result.unsupported_features.push_back(feature);
        }
    }

    // 全て強制できるなら、隔離された状態で受理する
    if (result.unsupported_features.empty()) {
        result.status = SandboxPrepareStatus::accepted;
        result.message = "要求された全ての項目を強制できるため、受理します";
        return result;
    }

    // 強制できない項目がある。明示の許可が無ければ拒否する（fail closed）
    if (!allows_unenforced_policy()) {
        result.status = SandboxPrepareStatus::refused;
        result.message = "強制できない要求項目があるため、未隔離では起動を拒否します";
        return result;
    }

    // 明示の許可がある場合だけ、未隔離のまま受理する。未対応の一覧は残す
    result.status = SandboxPrepareStatus::accepted_unisolated;
    result.message = "明示の許可により未隔離で受理します（強制できない項目があります）";
    return result;
}

/*
{
  "責務": {
    "NullSandboxBackend": "オプションつきの未隔離backendを作る"
  },
  "引数": {
    "options": "明示の許可などの設定。既定は全て拒否"
  },
  "副作用": {
    "内部状態": "オプションを保持する"
  }
}
*/
NullSandboxBackend::NullSandboxBackend(NullSandboxBackendOptions options) : options_(options) {}

/*
{
  "責務": {
    "name": "backendの識別名（null-sandbox）を返す"
  },
  "戻り値": {
    "name": "固定の識別名"
  }
}
*/
std::string NullSandboxBackend::name() const {
    return "null-sandbox";
}

/*
{
  "責務": {
    "capabilities": "隔離なし、強制できる項目なしを報告する"
  },
  "戻り値": {
    "report": "provides_isolation=false、enforceable_features は空"
  }
}
*/
SandboxCapabilityReport NullSandboxBackend::capabilities() const {
    // 何も強制しないことを、そのまま報告する
    SandboxCapabilityReport report{};
    report.backend_name = name();
    report.provides_isolation = false;
    report.enforceable_features = {};
    return report;
}

/*
{
  "責務": {
    "allows_unenforced_policy": "未隔離での受理を明示の許可に従って返す"
  },
  "戻り値": {
    "allowed": "オプションで許可された場合のみtrue"
  }
}
*/
bool NullSandboxBackend::allows_unenforced_policy() const noexcept {
    return options_.allow_unenforced_policy;
}

} // namespace kadoka::shogi::ai_package
