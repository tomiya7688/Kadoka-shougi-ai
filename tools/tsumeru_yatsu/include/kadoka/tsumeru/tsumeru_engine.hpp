#pragma once

// {
//   "責務": "つめるやつ（#190）を通常対局で動かす Engine と、詰み証明・詰めろ・寄せ評価を差し込む接続口を提供する",
//   "補足": ["依存は kadoka_shogi_core と Registry の個体情報だけ。防御評価（かたいやつ）は使わない"]
// }

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::tsumeru {

// 登録IDと版。個体情報と trace に使う
inline constexpr const char* kTsumeruYatsuId = "tsumeru_yatsu";
inline constexpr const char* kTsumeruYatsuVersion = "v1";
// 勝ちが確定した手の score_cp（推定値の範囲 0〜1000 と重ならない値）
inline constexpr std::int32_t kProvenWinScore = 1000000;

// {
//   "責務": "PortBudget: 接続口へ渡す残り予算",
//   "フィールド": {"nodes": "残りノード数", "deadline": "打ち切り時刻"}
// }
struct PortBudget {
    std::uint64_t nodes{0};
    std::chrono::steady_clock::time_point deadline{};
};

// {
//   "責務": "ProofStatus: 詰み証明の状態。未展開は unknown とし、証明済みと扱わない"
// }
enum class ProofStatus { proven, unproven, unknown };

// {
//   "責務": "MateProofResult: 詰み証明の結果",
//   "フィールド": {"status": "証明の状態", "move": "proven のときの最初の手", "nodes": "使ったノード数"}
// }
struct MateProofResult {
    ProofStatus status{ProofStatus::unknown};
    std::optional<shogi::Move> move{};
    std::uint64_t nodes{0};
};

// {
//   "責務": "MateProver: 詰み証明探索（#191）の接続口"
// }
class MateProver {
  public:
    // {"責務": "~MateProver: 派生クラスを安全に破棄する"}
    virtual ~MateProver() = default;

    // {
    //   "責務": "prove: 手番側の勝ちが証明できる手を探す",
    //   "引数": {"position": "手番側が攻め側の局面", "history": "局面履歴（空なら履歴なし）", "budget": "残り予算"},
    //   "戻り値": {"result": "証明の状態と手"}
    // }
    [[nodiscard]] virtual MateProofResult prove(const shogi::Position& position,
                                                std::span<const shogi::Position> history, const PortBudget& budget) = 0;
};

// {
//   "責務": "ThreatResult: 必至・詰めろ検出の結果",
//   "フィールド": {"moves": "必至または詰めろになる候補手", "nodes": "使ったノード数"}
// }
struct ThreatResult {
    std::vector<shogi::Move> moves{};
    std::uint64_t nodes{0};
};

// {
//   "責務": "ThreatDetector: 必至・詰めろ検出（#192）の接続口"
// }
class ThreatDetector {
  public:
    // {"責務": "~ThreatDetector: 派生クラスを安全に破棄する"}
    virtual ~ThreatDetector() = default;

    // {
    //   "責務": "detect: 必至または詰めろになる候補手を返す",
    //   "引数": {"position": "手番側が攻め側の局面", "history": "局面履歴（空なら履歴なし）", "budget": "残り予算"},
    //   "戻り値": {"result": "候補手。無ければ空"}
    // }
    [[nodiscard]] virtual ThreatResult detect(const shogi::Position& position, std::span<const shogi::Position> history,
                                              const PortBudget& budget) = 0;
};

// {
//   "責務": "AttackEstimate: 証明ではない攻めの推定力。勝ちの報告には使わない",
//   "フィールド": {"value": "0〜1の推定値", "king_escape": "玉の逃げ道の少なさ", "attackers_near": "玉の周囲の攻め駒",
//                  "hand_power": "持ち駒の攻撃力"}
// }
struct AttackEstimate {
    double value{0.0};
    double king_escape{0.0};
    double attackers_near{0.0};
    double hand_power{0.0};
};

// {
//   "責務": "AttackEstimator: 寄せ専用評価器（#193・#194）の接続口"
// }
class AttackEstimator {
  public:
    // {"責務": "~AttackEstimator: 派生クラスを安全に破棄する"}
    virtual ~AttackEstimator() = default;

    // {
    //   "責務": "estimate: 攻め側から見た寄せの推定力を返す",
    //   "引数": {"after": "攻め側が指した後の局面", "attacker": "攻め側の色"},
    //   "戻り値": {"estimate": "0〜1の推定値と内訳"}
    // }
    [[nodiscard]] virtual AttackEstimate estimate(const shogi::Position& after, shogi::Color attacker) const = 0;
};

// {
//   "責務": "BaselineAttackEstimator: 未学習の基準版の寄せ評価（3要素の等重み）",
//   "処理": [
//     "逃げ道: 1 - (受け玉が移れる隣接マス数 / 8)",
//     "周囲の攻め駒: 受け玉から2マス以内の攻め駒数（4枚で1）",
//     "持ち駒: 歩1 香3 桂4 銀5 金6 角8 飛10 の合計（20で1）"
//   ],
//   "補足": ["受け側の駒損や守り駒の数は入れない", "4枚と20点と持ち駒の点は暫定値 #193"]
// }
class BaselineAttackEstimator final : public AttackEstimator {
  public:
    // {
    //   "責務": "estimate: 基準版の推定値を返す",
    //   "引数": {"after": "攻め側が指した後の局面", "attacker": "攻め側の色"},
    //   "戻り値": {"estimate": "受け玉が無ければすべて0"}
    // }
    [[nodiscard]] AttackEstimate estimate(const shogi::Position& after, shogi::Color attacker) const override;
};

// {
//   "責務": "TsumeruPorts: 他 Issue の実装をつなぐ口。nullptr は未接続",
//   "フィールド": {"prover": "詰み証明（#191、未接続なら unknown）", "threats": "必至・詰めろ（#192、未接続なら候補なし）",
//                  "estimator": "寄せ評価（#193、未接続なら基準版）"},
//   "補足": ["所有しない。Engine より長く生存させる"]
// }
struct TsumeruPorts {
    MateProver* prover{nullptr};
    ThreatDetector* threats{nullptr};
    const AttackEstimator* estimator{nullptr};
};

// {
//   "責務": "TsumeruOptions: 予算と版の設定",
//   "フィールド": {
//     "seed": "対局の再現条件の記録用。着手の同点は合法手の生成順で決めるため選択には使わない",
//     "node_limit": "調べる子局面の数の上限（要求に指定が無い時）",
//     "time_limit": "時間の安全弁（要求に指定が無い時）",
//     "cancelled": "true を返したら打ち切る。空なら取消なし"
//   }
// }
struct TsumeruOptions {
    std::uint64_t seed{0};
    std::uint64_t node_limit{100000};
    std::chrono::milliseconds time_limit{2000};
    std::function<bool()> cancelled{};
};

// {
//   "責務": "TsumeruEngine: 即詰み・詰み証明・必至と詰めろ・寄せ評価の順で攻めの手を選ぶ独立AI",
//   "処理": [
//     "合法手が無ければ投了を返す",
//     "履歴があれば、連続王手の千日手で負ける手を除く（全て該当する時は除かない）",
//     "1手で詰む手、接続された証明器の手、詰めろ候補の中の推定最大、全合法手の推定最大の順に選ぶ",
//     "予算切れ・取消では、それまでの最善（無ければ最初の合法手）を返す"
//   ],
//   "フィールド": {"options_": "予算", "ports_": "接続口", "baseline_": "未接続時の寄せ評価"}
// }
class TsumeruEngine final : public shogi::Engine {
  public:
    // {
    //   "責務": "TsumeruEngine: 予算と接続口を保持する",
    //   "引数": {"options": "予算と版の設定", "ports": "接続口（既定は全て未接続）"},
    //   "エラー": {"std::invalid_argument": "node_limit か time_limit が0以下"}
    // }
    explicit TsumeruEngine(TsumeruOptions options = {}, TsumeruPorts ports = {});

    // {"責務": "name: 表示名を返す", "戻り値": {"name": "tsumeru_yatsu"}}
    [[nodiscard]] std::string name() const override;

    // {"責務": "history_aware: 履歴を使うことを知らせる", "戻り値": {"aware": "true"}}
    [[nodiscard]] bool history_aware() const override;

    // {
    //   "責務": "search: 履歴なしで着手を選ぶ",
    //   "引数": {"position": "探索する局面", "limits": "ノード・時間・深さの制限（深さは使わない）"},
    //   "戻り値": {"result": "着手（合法手が無ければ投了）。info に停止理由と内訳"}
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    // {
    //   "責務": "search: 履歴つきで着手を選ぶ",
    //   "引数": {"request": "局面・制限・履歴"},
    //   "戻り値": {"result": "着手と trace"},
    //   "エラー": {"std::invalid_argument": "履歴が空、または末尾が局面と一致しない"}
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::SearchRequest& request) override;

  private:
    // {
    //   "責務": "choose: search の共通本体",
    //   "引数": {"position": "局面", "limits": "制限", "history": "局面履歴（空可）"},
    //   "戻り値": {"result": "着手と trace"}
    // }
    [[nodiscard]] shogi::SearchResult choose(const shogi::Position& position, const shogi::SearchLimits& limits,
                                             std::span<const shogi::Position> history);

    TsumeruOptions options_;
    TsumeruPorts ports_;
    BaselineAttackEstimator baseline_{};
};

// {
//   "責務": "make_tsumeru_participant: Registry に登録できる独立した競技個体を作る",
//   "戻り値": {"participant": "family・model・設定hashを持つ個体"},
//   "補足": ["設定hashは既定の予算だけを表す。接続口を差し替えた個体の登録は #196"]
// }
[[nodiscard]] kadoka::best::Participant make_tsumeru_participant();

} // namespace kadoka::tsumeru
