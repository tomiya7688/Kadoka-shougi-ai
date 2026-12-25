#pragma once

/* { "責務": "つめるやつの証明結果（証明済み・不詰・不確定）を表す判定型と、OR節点・AND節点の結果を合成する純粋関数を提供する", "依存": "標準ライブラリのみ", "補足": ["局面と手には依存しない。探索本体（#191）と必至検証（#192）が子の結果を渡して使う", "無制限の不詰と深さ制限内の不詰は別の状態にする（混同しない）"] } */

#include <cstdint>
#include <span>
#include <string>

namespace kadoka::tsumeru_yatsu {

/* {
  "責務": "ProofStatus: 節点の証明状態を表す",
  "補足": ["Provenは攻め方の詰み証明", "DisprovenUnboundedは深さ制限なしの不詰証明", "DisprovenWithinDepthは深さ制限内だけの不詰", "Unknownは未決定で、理由をUnknownReasonに持つ"]
} */
enum class ProofStatus : std::uint8_t {
    Proven,
    DisprovenUnbounded,
    DisprovenWithinDepth,
    Unknown,
};

/* {
  "責務": "UnknownReason: 未決定の理由を表す。決定済みの結果は None を持つ",
  "補足": ["BudgetExhaustedは探索予算（ノード数・時間）の切れ", "Cycleは循環により証明を打ち切ったこと", "Unexploredは候補や応手が未展開であること"]
} */
enum class UnknownReason : std::uint8_t {
    None,
    BudgetExhausted,
    Cycle,
    Unexplored,
};

/* {
  "責務": "ProofResult: 1節点の証明状態と、未決定なら理由の組を保持する",
  "フィールド": {"status": "証明状態", "reason": "未決定の理由（決定済みならNone）"},
  "補足": ["Unknownのときだけreasonが None 以外になる。組み合わせはmake_proof_resultで検査する"]
} */
struct ProofResult {
    ProofStatus status = ProofStatus::Unknown;
    UnknownReason reason = UnknownReason::Unexplored;
};

/* {
  "責務": "make_proof_result: 状態と理由の組を検査して ProofResult を作る",
  "処理": ["1: Unknownなら理由が None 以外か確かめる", "2: 決定済みなら理由が None か確かめる", "3: 結果を返す"],
  "引数": {"status": "証明状態", "reason": "未決定の理由"},
  "戻り値": {"result": "検査済みの結果"},
  "副作用": [],
  "エラー": {"invalid_argument": "Unknownで理由がNone、または決定済みで理由がNone以外"}
} */
[[nodiscard]] ProofResult make_proof_result(ProofStatus status, UnknownReason reason);

/* {
  "責務": "proven_result: 詰み証明済みの結果を返す",
  "処理": ["1: 証明済みの状態を理由なしで作る"],
  "引数": [],
  "戻り値": {"result": "Provenの結果"},
  "副作用": [],
  "エラー": []
} */
[[nodiscard]] ProofResult proven_result();

/* {
  "責務": "disproven_unbounded_result: 深さ制限なしの不詰結果を返す",
  "処理": ["1: DisprovenUnboundedの結果を理由なしで作る"],
  "引数": [],
  "戻り値": {"result": "DisprovenUnboundedの結果"},
  "副作用": [],
  "エラー": []
} */
[[nodiscard]] ProofResult disproven_unbounded_result();

/* {
  "責務": "disproven_within_depth_result: 深さ制限内だけの不詰結果を返す",
  "処理": ["1: DisprovenWithinDepthの結果を理由なしで作る"],
  "引数": [],
  "戻り値": {"result": "DisprovenWithinDepthの結果"},
  "副作用": [],
  "エラー": []
} */
[[nodiscard]] ProofResult disproven_within_depth_result();

/* {
  "責務": "unknown_result: 理由つきの未決定結果を返す",
  "処理": ["1: Unknownの状態と理由から結果を作る"],
  "引数": {"reason": "未決定の理由（None以外）"},
  "戻り値": {"result": "Unknownの結果"},
  "副作用": [],
  "エラー": {"invalid_argument": "reasonがNoneの場合"}
} */
[[nodiscard]] ProofResult unknown_result(UnknownReason reason);

/* {
  "責務": "is_decided: 結果が決定済み（証明済みまたは不詰）かを返す。分母の扱いに使う",
  "処理": ["1: 状態がUnknownでなければtrueを返す"],
  "引数": {"result": "判定する結果"},
  "戻り値": {"decided": "決定済みならtrue"},
  "副作用": [],
  "エラー": []
} */
[[nodiscard]] bool is_decided(const ProofResult& result) noexcept;

/* {
  "責務": "combine_or: 攻め方の節点（王手候補の OR）の子結果を1つにまとめる",
  "処理": ["1: 子が空なら Unknown(Unexplored) を返す", "2: 子の結果をすべて検査する", "3: 1つでも Proven なら Proven を返す", "4: 1つでも Unknown なら、その並び順で最初の理由の Unknown を返す", "5: 全子が不詰なら、全子が無制限不詰のときだけ DisprovenUnbounded、それ以外は DisprovenWithinDepth を返す"],
  "引数": {"children": "子節点の結果（並び順が理由の選び方に使われる）"},
  "戻り値": {"result": "合成した結果"},
  "副作用": [],
  "エラー": {"invalid_argument": "子の状態と理由の組が不正"}
} */
[[nodiscard]] ProofResult combine_or(std::span<const ProofResult> children);

/* {
  "責務": "combine_and: 玉方の節点（全応手の AND）の子結果を1つにまとめる",
  "処理": ["1: 子が空なら Proven を返す（合法応手が無い詰み）", "2: 子の結果をすべて検査する", "3: 1つでも不詰なら、無制限の不詰があれば DisprovenUnbounded、なければ DisprovenWithinDepth を返す", "4: 不詰が無く1つでも Unknown なら、その並び順で最初の理由の Unknown を返す", "5: 全子が Proven なら Proven を返す"],
  "引数": {"children": "玉方の全合法応手に対応する子節点の結果"},
  "戻り値": {"result": "合成した結果"},
  "副作用": [],
  "エラー": {"invalid_argument": "子の状態と理由の組が不正"}
} */
[[nodiscard]] ProofResult combine_and(std::span<const ProofResult> children);

/* {
  "責務": "to_string: 証明状態の表示名を返す（ログとtrace用）",
  "処理": ["1: 状態ごとの名前を返す"],
  "引数": {"status": "証明状態"},
  "戻り値": {"name": "snake_caseの表示名"},
  "副作用": [],
  "エラー": {"invalid_argument": "定義外の値"}
} */
[[nodiscard]] std::string to_string(ProofStatus status);

/* {
  "責務": "to_string: 未決定の理由の表示名を返す（ログとtrace用）",
  "処理": ["1: 理由ごとの名前を返す"],
  "引数": {"reason": "未決定の理由"},
  "戻り値": {"name": "snake_caseの表示名"},
  "副作用": [],
  "エラー": {"invalid_argument": "定義外の値"}
} */
[[nodiscard]] std::string to_string(UnknownReason reason);

} // namespace kadoka::tsumeru_yatsu
