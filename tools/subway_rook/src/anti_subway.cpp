#include "kadoka/subway/anti_subway.hpp"

#include <vector>

namespace kadoka::shogi::subway {

std::vector<AntiSubwayFinding> detect_static_anti_subway(const TerritoryFeatures& features) {
    std::vector<AntiSubwayFinding> findings;
    /* 飛車が無ければ、止める対象が無い */
    if (!features.has_rook) {
        return findings;
    }
    /* 地下に無く降下路が塞がれている時は、最下段へ降ろせなくする対策 */
    if (!features.underground && !features.descent_clear) {
        AntiSubwayFinding finding;
        finding.tactic = AntiSubwayTactic::BlockBottomRank;
        findings.push_back(finding);
    }
    /* 地下にあり横の到達幅が 1 以下の時は、横移動を制限する対策 */
    if (features.underground && features.horizontal_reach <= 1) {
        AntiSubwayFinding finding;
        finding.tactic = AntiSubwayTactic::RestrictLateral;
        findings.push_back(finding);
    }
    return findings;
}

} /* namespace kadoka::shogi::subway */
