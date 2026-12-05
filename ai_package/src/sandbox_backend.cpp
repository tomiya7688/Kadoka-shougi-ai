#include "kadoka/ai_package/sandbox_backend.hpp"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::shogi::ai_package {
namespace {

// {
//   "責務": { "contains_feature": "項目の一覧に指定の項目が含まれるかを判定する" },
//   "引数": {
//     "features": "項目の一覧",
//     "feature": "探す項目"
//   },
//   "戻り値": { "found": "含まれていればtrue" }
// }
bool contains_feature(const std::vector<SandboxFeature>& features, SandboxFeature feature) {
    return std::find(features.begin(), features.end(), feature) != features.end();
}

} // namespace

// {
//   "責務": { "can_enforce": "指定の項目を強制できるかを判定する" },
//   "引数": { "feature": "判定する項目" },
//   "戻り値": { "enforceable": "強制できる項目の一覧に含まれていればtrue" }
// }
bool SandboxCapabilityReport::can_enforce(SandboxFeature feature) const noexcept {
    // 一覧の要素数は小さいため、線形探索で十分
    return contains_feature(enforceable_features, feature);
}

// {
//   "責務": { "prepare": "ポリシーと起動設定を検査し、起動してよいかを判定する" },
//   "処理": [
//     "起動設定の実行ファイルが空なら拒否する",
//     "ポリシーの要求項目を required_enforcement で求める",
//     "capabilities の報告に無い要求項目を未対応として集める",
//     "未対応が無ければ accepted、あれば allows_unenforced_policy の許可に応じて判定する"
//   ],
//   "引数": {
//     "policy": "判定するサンドボックスポリシー",
//     "launch": "起動しようとするプロセスの設定"
//   },
//   "戻り値": { "result": "判定の結果、未対応の項目、理由" },
//   "副作用": { "内部状態": "なし。プロセスは起動しない" }
// }
SandboxPrepareResult SandboxBackend::prepare(
    const SandboxPolicy& policy,
    const SandboxLaunchConfig& launch
) const {
    SandboxPrepareResult result{};

    // 実行ファイルが無い起動は、どの隔離方式でも意味がないので最初に拒否する
    if (launch.executable.empty()) {
        result.status = SandboxPrepareStatus::refused;
        result.message = "実行ファイルが空のため、起動できません";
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

// {
//   "責務": { "NullSandboxBackend": "オプションつきの未隔離backendを作る" },
//   "引数": { "options": "明示の許可などの設定。既定は全て拒否" },
//   "副作用": { "内部状態": "オプションを保持する" }
// }
NullSandboxBackend::NullSandboxBackend(NullSandboxBackendOptions options)
    : options_(options) {}

// {
//   "責務": { "name": "backendの識別名（null-sandbox）を返す" },
//   "戻り値": { "name": "固定の識別名" }
// }
std::string NullSandboxBackend::name() const {
    return "null-sandbox";
}

// {
//   "責務": { "capabilities": "隔離なし、強制できる項目なしを報告する" },
//   "戻り値": { "report": "provides_isolation=false、enforceable_features は空" }
// }
SandboxCapabilityReport NullSandboxBackend::capabilities() const {
    // 何も強制しないことを、そのまま報告する
    SandboxCapabilityReport report{};
    report.backend_name = name();
    report.provides_isolation = false;
    report.enforceable_features = {};
    return report;
}

// {
//   "責務": { "allows_unenforced_policy": "未隔離での受理を明示の許可に従って返す" },
//   "戻り値": { "allowed": "オプションで許可された場合のみtrue" }
// }
bool NullSandboxBackend::allows_unenforced_policy() const noexcept {
    return options_.allow_unenforced_policy;
}

} // namespace kadoka::shogi::ai_package
