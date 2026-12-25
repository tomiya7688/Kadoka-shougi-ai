#pragma once

/* {"責務": "王手限定のAND/OR詰み証明探索の参照実装を提供する。攻め側は王手となる合法手の存在を証明し、受け側は全合法応手に対して詰みを要求する。詰み証明・深さ制限内の不詰・無制限（王手限定の範囲）の不詰・予算切れや履歴打ち切りによる未確定を区別する", "依存": ["kadoka_shogi_core（局面・合法手生成・王手判定・千日手の調停）"]} */

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstdint>
#include <optional>
#include <vector>

namespace kadoka::mate_search {

/* {"責務": "探索の結論を表す。ProvenMate は詰み証明あり、DisprovenInChecks は王手限定の範囲で深さ・予算・履歴の打ち切りなしに不詰が確定したこと、NoMateWithinDepth は深さ制限内に詰みがないこと（より深い詰みは未確認）、Unknown は予算切れまたは履歴依存の打ち切りで確定できないことを表す"} */
enum class MateSearchStatus : std::uint8_t {
    ProvenMate,
    DisprovenInChecks,
    NoMateWithinDepth,
    Unknown,
};

/* {"責務": "探索の設定を保持する", "フィールド": {"max_plies": "攻め側の手と受け側の手を合わせた最大手数。1以上の奇数（1手詰は1、3手詰は3）", "node_limit": "攻め側の節を展開する上限。1以上"}, "エラー": "max_plies が0以下・偶数、または node_limit が0ならinvalid_argument"} */
struct MateSearchOptions {
    std::uint32_t max_plies{1};       /* 最大手数（奇数） */
    std::uint64_t node_limit{100000}; /* 攻め側の節の展開上限 */
};

/* {"責務": "証明木の1節を表す。攻め側の節は、局面で攻め側が指す王手（attacker_move）と、その後の受け側の全合法応手（defender_replies）および各応手の子節（children）からなる。受け側の合法応手がなければ、この節が詰みの証明になり defender_replies と children は空になる", "フィールド": {"attacker_move": "この節で攻め側が指す王手。詰みの検証では必須", "defender_replies": "王手の後に受け側が指せる全合法応手（生成順）", "children": "defender_replies[i] の後の子節（同じ添字で対応）"}} */
struct MateProofNode {
    std::optional<shogi::Move> attacker_move{};  /* 攻め側が指す王手 */
    std::vector<shogi::Move> defender_replies{}; /* 受け側の全合法応手 */
    std::vector<MateProofNode> children{};       /* 応手ごとの子節 */
};

/* {"責務": "探索1回の結果を表す", "フィールド": {"status": "結論", "proven_plies": "証明された詰みの手数（ProvenMate の時だけ正の値）", "nodes": "攻め側の節を展開した数（ノード数の比較に使う）", "depth_cut": "深さ制限により先を読まなかった分岐があったか", "history_cut": "千日手や連続王手の調停により結論を出せない手が出たか", "budget_exhausted": "node_limit に達したか", "proof": "詰み証明の木（ProvenMate の時だけ値を持つ）", "elapsed_ns": "経過時間（ナノ秒、steady_clock）。比較の記録に使い、結論の判定には使わない"}} */
struct MateSearchResult {
    MateSearchStatus status{MateSearchStatus::Unknown}; /* 結論 */
    std::uint32_t proven_plies{0};                      /* 証明された手数 */
    std::uint64_t nodes{0};                             /* 展開した攻め側の節の数 */
    bool depth_cut{false};                              /* 深さ制限による打ち切りの有無 */
    bool history_cut{false};                            /* 履歴依存の調停による打ち切りの有無 */
    bool budget_exhausted{false};                       /* 予算切れの有無 */
    std::optional<MateProofNode> proof{};               /* 詰み証明の木 */
    std::uint64_t elapsed_ns{0};                        /* 経過時間（ナノ秒、比較の記録用） */
};

/* {"責務": "局面から王手だけを指して詰ませる手順を、深さ max_plies と節の上限 node_limit の範囲で探索する。結果は決定的（合法手の生成順に探索する）", "処理": ["1: 設定を検証する", "2: 攻め側（局面の手番）の王手を合法手から列挙し、順に試す", "3: 王手の後、受け側の全合法応手を生成する。0個なら詰み", "4: 応手が1つ以上あれば、残り手数が3以上の時だけ、全応手について再帰的に詰みを証明する", "5: 千日手や連続王手の調停で結論が出る局面は打ち切り、history_cut を立てる", "6: 結論を、証明・無制限の不詰・深さ制限内の不詰・未確定に分ける"], "引数": {"root": "攻め側の手番の局面（変更しない）", "options": "最大手数と節の上限"}, "戻り値": {"result": "結論と証明木（詰みの時）と計数"}, "副作用": "なし（局面は変更しない）", "エラー": "options が不正なら invalid_argument"} */
[[nodiscard]] MateSearchResult search_checkmate_by_checks(const shogi::Position& root,
                                                          const MateSearchOptions& options);

/* {"責務": "手数 1, 3, ... と深くしながら search_checkmate_by_checks を繰り返し、最短の王手詰みを探す。節の上限は全反復で共有する", "処理": ["1: 設定を検証する", "2: 手数 1 から max_plies_limit まで奇数で探索する", "3: 詰みが見つかればその時点の結果を返す", "4: 王手限定の範囲で不詰が確定、または未確定なら、その結果を返す", "5: 深さ制限内の不詰なら次の手数へ進む", "6: 全反復が深さ制限内の不詰なら NoMateWithinDepth を返す"], "引数": {"root": "攻め側の手番の局面（変更しない）", "max_plies_limit": "最大手数（1以上の奇数）", "node_limit": "全反復で共有する節の上限（1以上）"}, "戻り値": {"result": "結論と証明木・計数（nodes は全反復の合計）"}, "副作用": "なし", "エラー": "max_plies_limit が0以下・偶数、または node_limit が0なら invalid_argument"} */
[[nodiscard]] MateSearchResult search_shortest_checkmate_by_checks(const shogi::Position& root,
                                                                   std::uint32_t max_plies_limit,
                                                                   std::uint64_t node_limit);

/* {"責務": "詰み証明の木を、局面から独立に再検証する。各攻め側の節で王手が合法か、受け側の応手が全合法応手と一致するか、各子節が詰みを示すかを確かめる", "処理": ["1: 攻め側の王手が合法な王手か確かめる", "2: 受け側の合法応手を生成し、0個なら詰みを確かめて終える", "3: 受け側の応手の集合が合法応手の集合と一致するか確かめる（余分・不足・重複を拒否）", "4: 各応手の後の局面を、残り手数で再帰的に検証する"], "引数": {"root": "攻め側の手番の局面（変更しない）", "proof": "検証する詰み証明の木", "max_plies": "許す最大手数"}, "戻り値": {"valid": "木が詰みを示せば true"}, "副作用": "なし", "エラー": "なし（不正な木は false）"} */
[[nodiscard]] bool verify_checkmate_proof(const shogi::Position& root, const MateProofNode& proof,
                                          std::uint32_t max_plies);

/* clang-format off */
} /* namespace kadoka::mate_search */
/* clang-format on */
