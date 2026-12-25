#include "kadoka/obake_kadoka/kadoka_telemetry.hpp"

#include <sstream>
#include <string>
#include <vector>

namespace kadoka::obake_kadoka {

std::string validate_provenance(const KadokaProvenance& provenance) {
    // 出どころの記録に空の項目があれば、その項目名を返す
    if (provenance.generator.empty()) {
        return "generator が空です";
    }
    if (provenance.engine_version.empty()) {
        return "engine_version が空です";
    }
    if (provenance.config_hash.empty()) {
        return "config_hash が空です";
    }
    return "";
}

KadokaSplitResult split_attempts(const std::vector<KadokaAttempt>& attempts) {
    KadokaSplitResult result;
    // 受理された手は対局データへ、拒否は sidecar へ、元の順番のまま振り分ける
    for (const KadokaAttempt& attempt : attempts) {
        if (attempt.accepted) {
            result.legal_moves.push_back(attempt.usi);
        } else {
            result.rejected.push_back(attempt);
        }
    }
    return result;
}

std::string provenance_line(const KadokaProvenance& provenance) {
    std::ostringstream out;
    out << "#provenance"
        << "\tgenerator=" << provenance.generator
        << "\tengine_version=" << provenance.engine_version
        << "\tconfig_hash=" << provenance.config_hash
        << "\tseed=" << provenance.seed;
    return out.str();
}

std::string rejected_line(const KadokaAttempt& attempt) {
    std::ostringstream out;
    out << "turn=" << attempt.turn
        << "\tattempt=" << attempt.attempt
        << "\tusi=" << attempt.usi
        << "\taccepted=" << (attempt.accepted ? 1 : 0);
    return out.str();
}

} // namespace kadoka::obake_kadoka
