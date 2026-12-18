#include "kadoka/obake_kadoka/kadoka_thought_trace.hpp"

namespace kadoka::shogi::obake_kadoka {

std::string KadokaThoughtTrace::summary() const {
    std::string line;
    // 選択理由と無駄な推論を、記録された順に連結する
    auto append = [&line](KadokaReason reason) {
        if (!line.empty()) {
            line += ",";
        }
        line += std::string(reason_code(reason));
    };
    for (const KadokaReason reason : reasons) {
        append(reason);
    }
    for (const KadokaReason reason : distraction_reasons) {
        append(reason);
    }
    return line;
}

} // namespace kadoka::shogi::obake_kadoka
