#include "kadoka/tsumero/mate_threat.hpp"

namespace kadoka::tsumero {

/*
{
  "責務": "判定結果の識別名を返す",
  "引数": { "verdict": "判定結果" },
  "戻り値": "proven / not_proven / unknown / not_applicable のいずれか（未知の値は unknown）"
}
*/
const char* to_string(ProofVerdict verdict) {
    switch (verdict) {
    case ProofVerdict::kProven:
        return "proven";
    case ProofVerdict::kNotProven:
        return "not_proven";
    case ProofVerdict::kUnknown:
        return "unknown";
    case ProofVerdict::kNotApplicable:
        return "not_applicable";
    }
    return "unknown";
}

} /* namespace kadoka::tsumero */
