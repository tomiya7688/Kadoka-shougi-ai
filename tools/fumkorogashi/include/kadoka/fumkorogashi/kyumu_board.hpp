#pragma once

// フンコロガシ（Issue #342）の局面に基づく評価と着手選択。合法手・王手・持将棋は Core（#217）を使う。

#include "kadoka/fumkorogashi/kyumu_scoring.hpp"
#include "kadoka/position.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::fumkorogashi {

/* { "責務": "着手仕様の版を trace に残す" } */
inline constexpr std::string_view kKyumuVersion = "fumkorogashi-v1";

/* { "責務": "敵陣とみなす最小の前進段数（自陣最下段を0とする）" } */
inline constexpr int kEnemyCampProgress = 6;

/* { "責務": "玉の前進段数（0から8）を返す", "引数": { "square": "玉の升", "color": "玉の色" }, "戻り値": "自陣最下段を0とした段数" } */
int forward_progress_of(shogi::Square square, shogi::Color color);

/* { "責務": "指定色の玉の升を探す", "引数": { "position": "局面", "color": "色" }, "戻り値": "玉の升。無ければ std::nullopt" } */
std::optional<shogi::Square> find_king(const shogi::Position& position, shogi::Color color);

/* {
  "責務": "King-Forward Territory の特徴と親和度 K(position) を保持する",
  "フィールド": {
    "forward_distance": "玉の前進段数", "front_line_distance": "自軍の最前の駒との段差（正は玉が後ろ）",
    "support_capture": "玉が利く敵味方の駒の割合", "friendly_cover": "隣接升の味方の割合",
    "checking_resources": "相手が指せる王手の数", "escape_volume": "安全な逃げ場の割合",
    "mating_net_risk": "隣接升に相手の利きがある割合", "mobility": "合法な玉の移動先の割合",
    "contact": "玉の隣に相手の駒があるか（0か1）", "enemy_proximity": "距離2以内の相手の駒（8枚で1）",
    "corridor_safety": "前方3升の安全な割合", "embedding_similarity": "学習埋め込みの類似度（未接続なら空）",
    "affinity": "上記を平均した [0, 1] の親和度"
  }
} */
struct TerritoryFeatures {
    int forward_distance = 0;
    int front_line_distance = 0;
    double support_capture = 0.0;
    double friendly_cover = 0.0;
    int checking_resources = 0;
    double escape_volume = 0.0;
    double mating_net_risk = 0.0;
    double mobility = 0.0;
    double contact = 0.0;
    double enemy_proximity = 0.0;
    double corridor_safety = 0.0;
    std::optional<double> embedding_similarity{};
    double affinity = 0.0;
};

/* { "責務": "学習埋め込みの類似度を返す接続口（#342。学習モデルの接続は依存）" } */
using EmbeddingSimilarity = std::function<double(const shogi::Position&, shogi::Color)>;

/* {
  "責務": "局面から King-Forward Territory を計算する",
  "引数": { "position": "局面", "color": "フンコロガシ側", "embedding": "任意の類似度（空なら使わない）" },
  "戻り値": "特徴と親和度。玉が無ければ全て0",
  "エラー": "類似度が [0, 1] の外なら std::invalid_argument"
} */
TerritoryFeatures king_forward_territory(const shogi::Position& position, shogi::Color color,
                                         const EmbeddingSimilarity& embedding = {});

/* { "責務": "Dung Beetle State（Issue #342 の §3）" } */
enum class DungBeetleState : std::uint8_t {
    Nest,
    Rolling,
    EscortedRoll,
    FrontKing,
    Contact,
    CheckStorm,
    Trapped,
    Retreating,
    SecondAdvance,
    Descendant,
    Outside
};

/* { "責務": "久夢流の進行状態（Issue #342 の Kyumu State）" } */
enum class KyumuState : std::uint8_t {
    DreamSeed,
    ThirdRankKing,
    FrontierClearing,
    GoldRam,
    BishopSilverDrill,
    KingRoll,
    EnemyBorder,
    EnteringKing,
    EnemyCampFortress,
    DeclarationBuild,
    RetreatRetry,
    Descendant
};

/* {
  "責務": "履歴から玉の進行を要約する",
  "フィールド": { "previous": "直前の段数", "peak": "最高の段数", "retreated": "後退したことがある", "recent_checks": "直近8局面の被王手の数", "front_duration": "段数4以上の局面の割合" }
} */
struct KingHistory {
    int previous = 0;
    int peak = 0;
    bool retreated = false;
    int recent_checks = 0;
    double front_duration = 0.0;
};

/* { "責務": "局面履歴から KingHistory を作る", "引数": { "history": "古い順の局面（現在を末尾に含む）", "color": "対象の色" }, "戻り値": "要約" } */
KingHistory summarize_history(const std::vector<shogi::Position>& history, shogi::Color color);

/* { "責務": "Dung Beetle State を危険な状態から優先して分類する", "引数": { "position": "局面", "color": "色", "history": "履歴の要約" }, "戻り値": "状態" } */
DungBeetleState classify_dung_state(const shogi::Position& position, shogi::Color color, const KingHistory& history);

/* { "責務": "久夢流の進行状態を分類する", "引数": { "position": "局面", "color": "色", "history": "履歴の要約" }, "戻り値": "状態" } */
KyumuState classify_kyumu_state(const shogi::Position& position, shogi::Color color, const KingHistory& history);

/* { "責務": "状態名を返す", "引数": { "state": "状態" }, "戻り値": "Issue の表記の名前" } */
std::string_view to_string(DungBeetleState state);

/* { "責務": "局面から ActiveKingValue の10成分を求める", "引数": { "position": "局面", "color": "色" }, "戻り値": "active_king_value へ渡せる成分" } */
ActiveKingFeatures active_king_features(const shogi::Position& position, shogi::Color color);

/* {
  "責務": "Forward Corridor の探索結果を保持する",
  "フィールド": { "path": "敵陣までの升の列（始点を除く）", "reaches_camp": "敵陣へ届く経路がある", "best_step_score": "1手目の CorridorScore の最大", "first_steps": "合法な玉の手の数" }
} */
struct Corridor {
    std::vector<shogi::Square> path{};
    bool reaches_camp = false;
    double best_step_score = 0.0;
    int first_steps = 0;
};

/* {
  "責務": "玉の到達升のグラフで、CorridorScore が良い敵陣までの経路を探す",
  "処理": ["味方の駒が無く相手の利きが無い升を節にする", "費用 4.5 - CorridorScore の最短経路（Dijkstra）を求める"],
  "引数": { "position": "局面", "color": "色" },
  "戻り値": "経路。敵陣へ届かなければ path は空"
} */
Corridor find_forward_corridor(const shogi::Position& position, shogi::Color color);

/* {
  "責務": "護衛の評価を保持する",
  "フィールド": { "coverage": "隣接升を護衛が守る割合", "mobility": "護衛の周囲の空き升の割合", "sacrifice_value": "隣接護衛の駒価値（20点相当で1）", "retreat_lane": "後方の退路が空いて安全な割合", "congestion": "隣接升を味方が塞ぐ割合", "escorts": "距離2以内の護衛の枚数", "score": "前4項の和から congestion を引いた値" }
} */
struct EscortReport {
    double coverage = 0.0;
    double mobility = 0.0;
    double sacrifice_value = 0.0;
    double retreat_lane = 0.0;
    double congestion = 0.0;
    int escorts = 0;
    double score = 0.0;
};

/* { "責務": "玉の周りの護衛（金銀歩飛角桂香と成駒）を評価する", "引数": { "position": "局面", "color": "色" }, "戻り値": "護衛の評価" } */
EscortReport evaluate_escort(const shogi::Position& position, shogi::Color color);

/* {
  "責務": "相手番の局面の王手の経済を保持する",
  "フィールド": { "checks": "相手の王手の数", "useful_checks": "王手駒がただで取られない王手の数", "tax": "CheckTax の成分" }
} */
struct CheckEconomy {
    int checks = 0;
    int useful_checks = 0;
    CheckTaxFeatures tax{};
};

/* { "責務": "相手の王手を列挙して CheckTax の成分を作る", "引数": { "position": "color の相手の手番の局面", "color": "王手される側" }, "戻り値": "王手の経済。手番が合わなければ全て0" } */
CheckEconomy analyze_checks(const shogi::Position& position, shogi::Color color);

/* { "責務": "詰み探索の結果" } */
enum class MateVerdict : std::uint8_t { NoMate, Mate, Unknown };

/* { "責務": "詰み探索の深さと節点の上限", "フィールド": { "plies": "手数（奇数）", "node_budget": "着手を調べる数の上限" } } */
struct MateBudget {
    int plies = 1;
    std::uint64_t node_budget = 2000;
};

/* { "責務": "棒玉の領域（玉の段数3以上）では詰み探索を深くし予算を4倍にする", "引数": { "king_progress": "玉の段数", "base": "通常の予算" }, "戻り値": "調整後の予算" } */
MateBudget mate_budget_for(int king_progress, MateBudget base = {});

/* { "責務": "手番側が王手の連続で詰ませられるかを予算内で調べる", "引数": { "position": "局面", "budget": "予算" }, "戻り値": "詰み・不詰・予算切れ" } */
MateVerdict solve_mate(const shogi::Position& position, const MateBudget& budget);

/* { "責務": "退却と再前進の判断" } */
enum class KingPlan : std::uint8_t { Advance, Retreat, RebuildEscort, SecondAdvance };

/* { "責務": "安全度・護衛・履歴から次の方針を決める", "引数": { "safety": "現局面の安全度", "safety_floor": "安全下限", "escort": "護衛", "history": "履歴の要約" }, "戻り値": "方針" } */
KingPlan decide_king_plan(double safety, double safety_floor, const EscortReport& escort, const KingHistory& history);

/* { "責務": "指定色の玉の安全度（[0, 1]）を王手数・隣接升の利き・逃げ場から求める", "引数": { "position": "局面", "color": "色" }, "戻り値": "1が安全。係数は実測前の仮値（#342）" } */
double tactical_safety_of(const shogi::Position& position, shogi::Color color);

/* {
  "責務": "観測値に応じて λ を調整する",
  "処理": ["同一性の率が目標未満なら上げる", "そうでなく勝率が目標未満なら下げる", "[0, 4] に収める"],
  "引数": { "lambda": "現在値", "win_rate": "勝率", "identity_rate": "同一性を保った手の率", "target_win_rate": "目標勝率", "target_identity_rate": "目標率" },
  "戻り値": "新しい λ。刻み 0.1 は仮値（#342）",
  "エラー": "λ が負、率が [0, 1] の外なら std::invalid_argument"
} */
double adjust_lambda(double lambda, double win_rate, double identity_rate, double target_win_rate = 0.5,
                     double target_identity_rate = 0.6);

/* { "責務": "着手選択の設定", "フィールド": { "lambda": "同一性の重み", "safety_floor": "安全下限", "search_depth": "WinValue の探索深さ", "node_limit": "1手ごとの探索節点", "mate": "詰み探索の基本予算", "seed": "同点の順序", "cancel": "取消（空可）" } } */
struct KyumuConfig {
    double lambda = 1.0;
    double safety_floor = kDefaultSafetyFloor;
    int search_depth = 1;
    std::int64_t node_limit = 2000;
    MateBudget mate{};
    std::uint32_t seed = 0;
    const std::atomic<bool>* cancel = nullptr;
};

/* { "責務": "着手選択の停止理由" } */
enum class StopReason : std::uint8_t { Selected, ImmediateMate, DeclareWin, IdentityFallback, NoLegalMove, Cancelled };

/* { "責務": "着手選択の出力と固有 trace", "フィールド": { "move": "着手（宣言・取消・合法手なしは空）", "reason": "停止理由", "plan": "方針", "state": "Dung Beetle State", "identity_compliant": "制約内の手", "safety": "着手後の安全度", "trace": "版・seed・状態・方針" } } */
struct KyumuDecision {
    std::optional<shogi::Move> move{};
    StopReason reason = StopReason::NoLegalMove;
    KingPlan plan = KingPlan::Advance;
    DungBeetleState state = DungBeetleState::Outside;
    bool identity_compliant = false;
    double safety = 0.0;
    std::string trace{};
};

/* {
  "責務": "同一性制約と安全下限の下で WinValue + λ × IdentityScore が最大の手を選ぶ",
  "処理": ["宣言勝ちと即詰みを先に確認する", "相手に詰みを与える手の安全度を0にする", "最高段数から許容幅を超える後退と、CheckTax に見合わない玉の前進を制約外にする", "対象が無ければ安全度と WinValue で代替手を選ぶ"],
  "引数": { "position": "現局面", "history": "古い順の局面（現局面は無くてもよい）", "config": "設定" },
  "戻り値": "判断",
  "エラー": "設定が不正なら std::invalid_argument"
} */
KyumuDecision choose_kyumu_move(const shogi::Position& position, const std::vector<shogi::Position>& history = {},
                                const KyumuConfig& config = {});

/* { "責務": "Issue #342 の §17 の参照AI" } */
enum class PureReference : std::uint8_t { BougyokuPolicy, ActiveKing, ForwardKingCorridor, ConstrainedSearch };

/* { "責務": "参照AIの登録用の識別子を返す", "引数": { "reference": "参照AI" }, "戻り値": "pure_..._v1" } */
std::string_view pure_reference_id(PureReference reference);

/* { "責務": "参照AIの着手を選ぶ", "引数": { "reference": "参照AI", "position": "局面", "history": "履歴", "seed": "同点の順序" }, "戻り値": "合法手。無ければ std::nullopt" } */
std::optional<shogi::Move> choose_pure_move(PureReference reference, const shogi::Position& position,
                                            const std::vector<shogi::Position>& history, std::uint32_t seed);

} // namespace kadoka::fumkorogashi
