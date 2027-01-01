#include "kadoka/tsumeru_yatsu/proof_status.hpp"

#include <stdexcept>

namespace kadoka::tsumeru_yatsu {

namespace {

/* {
  "責務": "validate_result: 1件の結果の状態と理由の組が正しいかを確かめる",
  "処理": ["1: Unknownかどうかと理由がNone以外かどうかが一致するか見る", "2: 一致しなければ例外を送出する"],
  "引数": {"result": "検査する結果"},
  "戻り値": [],
  "副作用": [],
  "エラー": {"invalid_argument": "Unknownで理由がNone、または決定済みで理由がNone以外"}
} */
void validate_result(const ProofResult& result) {
    /* Unknownは理由を持ち、決定済みは理由を持たない */
    const bool unknown = result.status == ProofStatus::Unknown;
    const bool has_reason = result.reason != UnknownReason::None;
    if (unknown != has_reason) {
        throw std::invalid_argument("証明状態と未決定の理由の組み合わせが不正です");
    }
}

} /* namespace */

ProofResult make_proof_result(const ProofStatus status, const UnknownReason reason) {
    /* 検査はvalidate_resultに任せる */
    const ProofResult result{status, reason};
    validate_result(result);
    return result;
}

ProofResult proven_result() {
    return ProofResult{ProofStatus::Proven, UnknownReason::None};
}

ProofResult disproven_unbounded_result() {
    return ProofResult{ProofStatus::DisprovenUnbounded, UnknownReason::None};
}

ProofResult disproven_within_depth_result() {
    return ProofResult{ProofStatus::DisprovenWithinDepth, UnknownReason::None};
}

ProofResult unknown_result(const UnknownReason reason) {
    /* 理由がNoneのUnknownは不正なので、make_proof_resultで拒否する */
    return make_proof_result(ProofStatus::Unknown, reason);
}

bool is_decided(const ProofResult& result) noexcept {
    return result.status != ProofStatus::Unknown;
}

ProofResult combine_or(const std::span<const ProofResult> children) {
    /* 子が無いときは候補が未展開なので、不詰とは扱わない */
    if (children.empty()) {
        return unknown_result(UnknownReason::Unexplored);
    }

    /* 先に全子を検査し、不正な入力を結果より優先して拒否する */
    for (const ProofResult& child : children) {
        validate_result(child);
    }

    /* 1つでも証明済みなら、OR節点は証明済み */
    for (const ProofResult& child : children) {
        if (child.status == ProofStatus::Proven) {
            return proven_result();
        }
    }

    /* 未決定の子が残るなら、並び順で最初の理由を使う */
    for (const ProofResult& child : children) {
        if (child.status == ProofStatus::Unknown) {
            return unknown_result(child.reason);
        }
    }

    /* 全子が不詰のときだけ不詰になり、全子が無制限不詰のときだけ無制限とする */
    for (const ProofResult& child : children) {
        if (child.status == ProofStatus::DisprovenWithinDepth) {
            return disproven_within_depth_result();
        }
    }
    return disproven_unbounded_result();
}

ProofResult combine_and(const std::span<const ProofResult> children) {
    /* 合法応手が無ければ、玉方に逃れが無いので詰み */
    if (children.empty()) {
        return proven_result();
    }

    /* 先に全子を検査し、不正な入力を結果より優先して拒否する */
    for (const ProofResult& child : children) {
        validate_result(child);
    }

    /* 1つでも不詰なら、玉方の逃れが示されたのでAND節点は不詰（未決定より優先する） */
    bool refuted_unbounded = false;
    bool refuted = false;
    for (const ProofResult& child : children) {
        if (child.status == ProofStatus::DisprovenUnbounded) {
            refuted_unbounded = true;
            refuted = true;
        } else if (child.status == ProofStatus::DisprovenWithinDepth) {
            refuted = true;
        }
    }
    if (refuted_unbounded) {
        return disproven_unbounded_result();
    }
    if (refuted) {
        return disproven_within_depth_result();
    }

    /* 不詰が無く未決定の子が残るなら、並び順で最初の理由を使う */
    for (const ProofResult& child : children) {
        if (child.status == ProofStatus::Unknown) {
            return unknown_result(child.reason);
        }
    }

    /* 全子が証明済みのときだけ詰み */
    return proven_result();
}

std::string to_string(const ProofStatus status) {
    switch (status) {
    case ProofStatus::Proven:
        return "proven";
    case ProofStatus::DisprovenUnbounded:
        return "disproven_unbounded";
    case ProofStatus::DisprovenWithinDepth:
        return "disproven_within_depth";
    case ProofStatus::Unknown:
        return "unknown";
    }
    throw std::invalid_argument("定義外の証明状態です");
}

std::string to_string(const UnknownReason reason) {
    switch (reason) {
    case UnknownReason::None:
        return "none";
    case UnknownReason::BudgetExhausted:
        return "budget_exhausted";
    case UnknownReason::Cycle:
        return "cycle";
    case UnknownReason::Unexplored:
        return "unexplored";
    }
    throw std::invalid_argument("定義外の未決定の理由です");
}

} /* namespace kadoka::tsumeru_yatsu */
