#pragma once

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/engine.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::sage_meta {

/* {"責務": {"Clock": "期限判定に使う差し替え可能な単調時計"}} */
using Clock = std::function<std::chrono::steady_clock::time_point()>;

/* {"責務": {"ScoreType": "根の証拠の評価値の尺度を区別する"}} */
enum class ScoreType { centipawn, monte_carlo_value, proven_win };

/* {"責務": {"EvidenceKind": "証明・境界・推定を区別する"}} */
enum class EvidenceKind { proof, lower_bound, upper_bound, estimate };

/*
{"責務": {"ExpertManifest": "expert の能力・版・費用・中断契約・出所の宣言"},
 "フィールド": {"family": "相関する expert を1票にまとめる系統名", "typical_ms": "標準の費用（ミリ秒）",
   "cooperative_cancel": "CancelToken を見て中断するか", "supports_history": "対局履歴を使うか",
   "supported_rules": "対応ルール", "input_scale": "入力の形式"}}
*/
struct ExpertManifest {
    std::string id;
    std::string version;
    std::string family;
    std::string capability;
    ScoreType output_scale = ScoreType::centipawn;
    bool supports_history = false;
    bool cooperative_cancel = true;
    std::uint32_t typical_ms = 1;
    std::uint32_t memory_mb = 1;
    std::string device = "cpu";
    std::string provenance;
    std::string license;
    std::string supported_rules = "standard_shogi";
    std::string input_scale = "position";
};

/* {"責務": {"validate_manifest": "必須項目の欠落と範囲外を検査する"}, "引数": {"manifest": "検査対象"}, "戻り値": ["問題の一覧。空なら有効"]} */
[[nodiscard]] std::vector<std::string> validate_manifest(const ExpertManifest& manifest);

/*
{"責務": {"RootEvidence": "根の1手に対する expert の証拠を、尺度と種類を保ったまま保持する"},
 "フィールド": {"move・pv": "根の手と読み筋", "score": "尺度 score_type の値（根の手番視点）", "perspective": "視点の手番",
   "depth・nodes・time_ms": "完了した探索量", "uncertainty": "0以上1以下の不確かさ", "proof_certificate": "詰み手順（USI、空なら証明なし）",
   "expert_id・version・family": "出所の版"}}
*/
struct RootEvidence {
    shogi::Move move{};
    std::vector<shogi::Move> pv{};
    double score = 0.0;
    ScoreType score_type = ScoreType::centipawn;
    EvidenceKind kind = EvidenceKind::estimate;
    shogi::Color perspective = shogi::Color::Black;
    unsigned depth = 0;
    std::uint64_t nodes = 0;
    std::uint64_t time_ms = 0;
    double uncertainty = 1.0;
    std::vector<std::string> proof_certificate{};
    std::string expert_id;
    std::string version;
    std::string family;
};

/*
{"責務": {"CancelToken": "共通の時計で hard deadline と外部 cancel を管理する"},
 "フィールド": {"clock_": "単調時計", "deadline_": "期限（空なら無制限）", "cancelled_": "cancel() の中断要求", "external_": "呼び出し側が持つ中断フラグ（任意）"}}
*/
class CancelToken {
  public:
    /* {"責務": {"CancelToken": "時計・期限・外部の中断フラグを受け取る"}, "引数": {"clock": "空なら steady_clock", "budget": "開始からの持ち時間。空なら無制限", "external": "true で中断するフラグ。呼び出し中は生存させる"}} */
    explicit CancelToken(Clock clock = {}, std::optional<std::chrono::milliseconds> budget = {},
                         const std::atomic<bool>* external = nullptr);
    /* {"責務": {"cancel": "中断を要求する"}, "副作用": ["以後 expired が true になる"]} */
    void cancel() noexcept;
    /* {"責務": {"expired": "中断要求か期限切れかを返す"}, "戻り値": ["中断すべきなら true"]} */
    [[nodiscard]] bool expired() const;
    /* {"責務": {"remaining": "期限までの残り時間を返す"}, "戻り値": ["無制限なら空、期限切れなら0"]} */
    [[nodiscard]] std::optional<std::chrono::milliseconds> remaining() const;

  private:
    Clock clock_;
    std::optional<std::chrono::steady_clock::time_point> deadline_{};
    std::atomic<bool> cancelled_{false};
    const std::atomic<bool>* external_ = nullptr;
};

/* {"責務": {"Budget": "1回の expert 実行の上限"}, "フィールド": {"nodes": "ノードまたは試行の上限", "max_depth": "深さ上限", "root_moves": "調べる根の手（空なら全合法手）"}} */
struct Budget {
    std::uint64_t nodes = 20000;
    unsigned max_depth = 2;
    std::vector<shogi::Move> root_moves{};
};

/* {"責務": {"Expert": "root で接続する expert の共通境界。#305 NNUE/AB・#436 証明探索・#435 router/専門家の接続口"}} */
class Expert {
  public:
    /* {"責務": {"~Expert": "派生クラスを安全に破棄する"}} */
    virtual ~Expert() = default;
    /* {"責務": {"manifest": "宣言を返す"}, "戻り値": ["ExpertManifest"]} */
    [[nodiscard]] virtual const ExpertManifest& manifest() const = 0;
    /*
    {"責務": {"analyze": "局面の根の手の証拠を返す"}, "引数": {"request": "局面・制限・履歴", "budget": "上限", "cancel": "中断"},
     "戻り値": ["完了した証拠の一覧。完了が無ければ空"], "エラー": {"std::exception": "expert の障害。呼び出し側は他の expert を続ける"}}
    */
    [[nodiscard]] virtual std::vector<RootEvidence> analyze(const shogi::SearchRequest& request, const Budget& budget,
                                                            const CancelToken& cancel) = 0;
};

/*
{"責務": {"AlphaBetaExpert": "単一AB baseline。根の各手を反復深化で比較可能な値にする"},
 "フィールド": {"manifest_": "宣言", "evaluator_": "葉の評価（借用）"}}
*/
class AlphaBetaExpert final : public Expert {
  public:
    /* {"責務": {"AlphaBetaExpert": "評価関数と系統名を受け取る"}, "引数": {"evaluator": "寿命が expert より長い評価関数", "id": "expert ID"}} */
    explicit AlphaBetaExpert(const alpha_beta::Evaluator& evaluator, std::string id = "alpha_beta");
    /* {"責務": {"manifest": "宣言を返す"}, "戻り値": ["ExpertManifest"]} */
    [[nodiscard]] const ExpertManifest& manifest() const override;
    /* {"責務": {"analyze": "全根手を同じ深さで評価し、最後に完了した深さを返す"}, "引数": {"request": "局面", "budget": "上限", "cancel": "中断"}, "戻り値": ["推定の証拠"]} */
    [[nodiscard]] std::vector<RootEvidence> analyze(const shogi::SearchRequest& request, const Budget& budget,
                                                    const CancelToken& cancel) override;

  private:
    ExpertManifest manifest_;
    const alpha_beta::Evaluator& evaluator_;
};

/*
{"責務": {"MctsExpert": "AB と独立な UCT の木探索。葉は短い rollout の後に駒価値で打ち切る"},
 "フィールド": {"manifest_": "宣言", "seed_": "乱数 seed", "rollout_plies_": "rollout の手数"}}
*/
class MctsExpert final : public Expert {
  public:
    /* {"責務": {"MctsExpert": "seed と rollout 手数を受け取る"}, "引数": {"seed": "再現用", "rollout_plies": "手数"}} */
    explicit MctsExpert(std::uint64_t seed = 1, unsigned rollout_plies = 4);
    /* {"責務": {"manifest": "宣言を返す"}, "戻り値": ["ExpertManifest"]} */
    [[nodiscard]] const ExpertManifest& manifest() const override;
    /* {"責務": {"analyze": "budget.nodes 回の試行を行い根の手ごとの平均値を返す"}, "引数": {"request": "局面と履歴", "budget": "試行上限", "cancel": "中断"}, "戻り値": ["訪問した根手の証拠"]} */
    [[nodiscard]] std::vector<RootEvidence> analyze(const shogi::SearchRequest& request, const Budget& budget,
                                                    const CancelToken& cancel) override;

  private:
    ExpertManifest manifest_;
    std::uint64_t seed_;
    unsigned rollout_plies_;
};

/* {"責務": {"MateSolverExpert": "王手の連続だけを読む詰み solver。証明手順を証拠に付ける"}, "フィールド": {"manifest_": "宣言", "max_plies_": "最大手数（奇数）"}} */
class MateSolverExpert final : public Expert {
  public:
    /* {"責務": {"MateSolverExpert": "最大手数を受け取る"}, "引数": {"max_plies": "詰み手数の上限"}} */
    explicit MateSolverExpert(unsigned max_plies = 3);
    /* {"責務": {"manifest": "宣言を返す"}, "戻り値": ["ExpertManifest"]} */
    [[nodiscard]] const ExpertManifest& manifest() const override;
    /* {"責務": {"analyze": "詰みがある根手だけを証明として返す"}, "引数": {"request": "局面", "budget": "ノード上限", "cancel": "中断"}, "戻り値": ["証明の証拠。無ければ空"]} */
    [[nodiscard]] std::vector<RootEvidence> analyze(const shogi::SearchRequest& request, const Budget& budget,
                                                    const CancelToken& cancel) override;

  private:
    ExpertManifest manifest_;
    unsigned max_plies_;
};

/*
{"責務": {"check_mate_proof": "証明手順を solver と別の経路で検証する"},
 "処理": ["各攻め手が合法かつ王手であることを確認する", "受けの全合法手で詰みが残ることを手数内で再確認する"],
 "引数": {"position": "根局面", "certificate": "USI の手順（攻め手・受け手の順）", "max_plies": "手数上限"},
 "戻り値": ["検証に成功すれば true"]}
*/
[[nodiscard]] bool check_mate_proof(const shogi::Position& position, const std::vector<std::string>& certificate,
                                    unsigned max_plies);

/* {"責務": {"same_move": "2つの着手が同じかを判定する"}, "引数": {"a": "着手", "b": "着手"}, "戻り値": ["同じなら true"]} */
[[nodiscard]] bool same_move(const shogi::Move& a, const shogi::Move& b);

} // namespace kadoka::sage_meta
