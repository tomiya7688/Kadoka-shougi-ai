#pragma once

#include "kadoka/ai_package/inference_stop_policy.hpp"
#include "kadoka/opening/opening_provider.hpp"
#include "kadoka/sage_meta/expert.hpp"
#include "kadoka/sage_meta/router.hpp"

#include <map>
#include <memory>
#include <tuple>

namespace kadoka::sage_meta {

/*
{"責務": {"WdlCalibration": "尺度・手番・区分（局面群と探索予算）ごとのロジスティック係数で、評価値を勝率 [0,1] へ写す"},
 "フィールド": {"scales_": "(尺度, 手番, 区分)→傾きの逆数。区分が空の係数は区分未学習時に使う"}}
*/
class WdlCalibration {
  public:
    /* {"責務": {"probability": "勝率へ変換する"}, "引数": {"score": "評価値", "type": "尺度", "color": "根の手番", "group": "calibration_group の区分"}, "戻り値": ["0以上1以下"]} */
    [[nodiscard]] double probability(double score, ScoreType type, shogi::Color color,
                                     const std::string& group = {}) const;
    /*
    {"責務": {"fit": "(評価値, 実結果) の組から対数損失が最小の係数を候補から選ぶ"},
     "引数": {"samples": "評価値と結果（勝1・分0.5・負0）", "type": "尺度", "color": "手番", "group": "区分。空は共通"}, "副作用": ["該当区分の係数を置き換える。空なら変えない"]}
    */
    void fit(const std::vector<std::pair<double, double>>& samples, ScoreType type, shogi::Color color,
             const std::string& group = {});

  private:
    std::map<std::tuple<ScoreType, shogi::Color, std::string>, double> scales_;
};

/* {"責務": {"calibration_group": "校正の区分（局面群と探索予算）を作る"}, "引数": {"position": "根局面", "nodes": "証拠の探索量"}, "戻り値": ["check・tactical・quiet と low・high の組"]} */
[[nodiscard]] std::string calibration_group(const shogi::Position& position, std::uint64_t nodes);

/* {"責務": {"Candidate": "統合後の根の候補"}, "フィールド": {"move": "手", "win_probability": "統合勝率", "families": "票の数（系統数）", "proven": "検証済みの証明"}} */
struct Candidate {
    shogi::Move move{};
    double win_probability = 0.0;
    std::size_t families = 0;
    bool proven = false;
};

/*
{"責務": {"fuse_evidence": "証拠を根の候補へ統合する"},
 "処理": ["証明は checker が成功した時だけ優先する", "境界は点推定に使わない", "同じ系統は平均して1票にする", "系統間は Score Fusion (#73) で不確かさの小さい順に重くする"],
 "引数": {"position": "根局面", "evidence": "全 expert の証拠", "calibration": "校正"},
 "戻り値": ["勝率の降順の候補"]}
*/
[[nodiscard]] std::vector<Candidate> fuse_evidence(const shogi::Position& position,
                                                   const std::vector<RootEvidence>& evidence,
                                                   const WdlCalibration& calibration);

/* {"責務": {"TraceEvent": "telemetry の1件"}, "フィールド": {"stage": "段階", "detail": "内容", "nodes": "探索量", "time_ms": "所要"}} */
struct TraceEvent {
    std::string stage;
    std::string detail;
    std::uint64_t nodes = 0;
    std::uint64_t time_ms = 0;
};

/*
{"責務": {"Report": "1手の意思決定の全記録"},
 "フィールド": {"move": "確定手（合法手が無ければ空）", "evidence": "全証拠", "candidates": "統合候補", "trace": "固有 trace", "stop_reason": "停止理由", "refutation": "反論の PV",
   "shadow_evidence": "shadow expert の証拠（着手には使わない）", "rejected_proofs": "checker が再現できなかった証明の数"}}
*/
struct Report {
    std::optional<shogi::Move> move{};
    std::vector<RootEvidence> evidence{};
    std::vector<Candidate> candidates{};
    std::vector<TraceEvent> trace{};
    std::string stop_reason;
    std::vector<shogi::Move> refutation{};
    std::vector<RootEvidence> shadow_evidence{};
    std::uint64_t rejected_proofs = 0;
};

/*
{"責務": {"Config": "賢者の統合設定（数値は仮の値、#443）"},
 "フィールド": {"primary": "主探索の上限", "extra": "追加 expert の上限", "reserve_ms": "最終確定に残す時間", "challenge_margin": "反論で再探索する勝率低下",
   "randomizer_rate・randomizer_threshold・seed": "近似候補 randomizer (#55)。rate 0 は zero mode", "strict_deterministic": "時間制限を使わず固定予算にする",
   "opening_weight": "定跡 prior の重み", "stop": "推論停止 Policy (#56)。空なら使わない"}}
*/
struct Config {
    Budget primary{20000, 2, {}};
    Budget extra{2000, 3, {}};
    std::chrono::milliseconds reserve_ms{20};
    double challenge_margin = 0.1; // 仮の値（#443）
    double randomizer_rate = 0.0;
    double randomizer_threshold = 0.02; // 仮の値（#443）
    std::uint64_t seed = 1;
    bool strict_deterministic = false;
    double opening_weight = 0.1; // 仮の値（#443）
    std::optional<shogi::ai_package::StopPolicyConfig> stop{};
};

/*
{"責務": {"MerrySlimeEngine": "診断→予算→expert実行→証拠統合→反論・検証→着手確定を行う Meta-AI。既存 Engine に接続する"},
 "フィールド": {"primary_": "主探索（AB baseline）", "experts_": "追加 expert", "router_": "選択", "opening_": "定跡（任意）", "calibration_": "校正", "config_": "設定", "clock_": "時計", "shadows_": "記録だけ取る expert", "rejected_proofs_": "棄却した証明の累計"}}
*/
/* {"責務": {"TeacherPosition": "router の教師にする局面"}, "フィールド": {"id": "局面の識別子（重複不可）", "history": "末尾が根局面の履歴", "limits": "探索の制限"}} */
struct TeacherPosition {
    std::string id;
    std::vector<shogi::Position> history;
    shogi::SearchLimits limits{};
};

/* {"責務": {"MoveTeacher": "独立した強い教師への接続口。根局面の手番から見た着手後の勝率を返す"}, "引数": {"position": "根局面", "move": "着手"}, "戻り値": "勝率 0〜1"} */
using MoveTeacher = std::function<double(const shogi::Position&, const shogi::Move&)>;

/* {"責務": {"CounterfactualSet": "router の学習と regret に使う教師データ"}, "フィールド": {"samples": "局面ごと・expert ごとの改善量と所要", "diagnoses": "局面 ID ごとの診断"}} */
struct CounterfactualSet {
    std::vector<Counterfactual> samples;
    std::map<std::string, PositionDiagnosis> diagnoses;
};

/*
{"責務": {"collect_counterfactuals": "同じ局面で全 expert を1つずつ足した時の改善量を集める（#443）"},
"処理": ["主探索だけの1位を基準にする", "選択の有無にかかわらず全 expert を実行する", "改善量は、expert を足して統合した1位と基準の1位の教師勝率の差", "expert の例外は改善量0として所要を残す", "合法手か主探索の候補がない局面は除く"],
"引数": {"positions": "教師局面", "primary": "主探索", "experts": "追加 expert", "primary_budget": "主探索の予算", "extra_budget": "追加 expert の予算", "teacher": "独立した教師", "calibration": "校正", "clock": "時計（空なら steady_clock）"},
"戻り値": ["CounterfactualSet"],
"エラー": "局面 ID の重複・空の履歴・0〜1 の外の教師値は invalid_argument。主探索の例外はそのまま送出"}
*/
[[nodiscard]] CounterfactualSet collect_counterfactuals(const std::vector<TeacherPosition>& positions, Expert& primary,
                                                        const std::vector<Expert*>& experts,
                                                        const Budget& primary_budget, const Budget& extra_budget,
                                                        const MoveTeacher& teacher, const WdlCalibration& calibration,
                                                        const Clock& clock = {});

class MerrySlimeEngine final : public shogi::Engine {
  public:
    /* {"責務": {"MerrySlimeEngine": "構成を受け取る"}, "引数": {"primary": "主探索", "router": "router", "config": "設定", "clock": "時計（空なら steady_clock）"}, "エラー": {"std::invalid_argument": "null や不正な manifest"}} */
    MerrySlimeEngine(std::unique_ptr<Expert> primary, std::unique_ptr<Router> router, Config config = {},
                     Clock clock = {});
    /* {"責務": {"add_expert": "追加 expert を登録する"}, "引数": {"expert": "expert"}, "エラー": {"std::invalid_argument": "manifest 不正か ID 重複"}} */
    void add_expert(std::unique_ptr<Expert> expert);
    /* {"責務": {"add_shadow_expert": "shadow 評価の expert を登録する。着手確定後に実行し、証拠は記録だけする"}, "引数": {"expert": "expert"}, "エラー": {"std::invalid_argument": "manifest 不正か ID 重複"}} */
    void add_shadow_expert(std::unique_ptr<Expert> expert);
    /* {"責務": {"rejected_proofs": "checker が棄却した証明の累計を返す"}, "戻り値": ["件数"]} */
    [[nodiscard]] std::uint64_t rejected_proofs() const noexcept;
    /* {"責務": {"set_opening": "定跡の供給元を接続する (#74)"}, "引数": {"opening": "供給元（共有）"}} */
    void set_opening(std::shared_ptr<const opening::OpeningProvider> opening);
    /* {"責務": {"calibration": "校正を更新する口"}, "戻り値": ["校正"]} */
    [[nodiscard]] WdlCalibration& calibration() noexcept;
    /* {"責務": {"analyze": "1手を決めて全記録を返す"}, "引数": {"request": "局面・制限・履歴", "stop": "外部の中断フラグ（任意）。true なら最後の完了結果を返す"}, "戻り値": ["Report"]} */
    [[nodiscard]] Report analyze(const shogi::SearchRequest& request, const std::atomic<bool>* stop = nullptr);
    /* {"責務": {"name": "名前"}, "戻り値": ["merry_slime_meta.v1"]} */
    [[nodiscard]] std::string name() const override;
    /* {"責務": {"history_aware": "履歴を使う"}, "戻り値": ["true"]} */
    [[nodiscard]] bool history_aware() const override;
    /* {"責務": {"search": "履歴なしの探索"}, "引数": {"position": "局面", "limits": "制限"}, "戻り値": ["SearchResult。score_cp は尺度が混ざるため 0、勝率は info"]} */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;
    /* {"責務": {"search": "履歴つきの探索"}, "引数": {"request": "要求"}, "戻り値": ["SearchResult"]} */
    [[nodiscard]] shogi::SearchResult search(const shogi::SearchRequest& request) override;

  private:
    std::unique_ptr<Expert> primary_;
    std::vector<std::unique_ptr<Expert>> experts_;
    std::unique_ptr<Router> router_;
    std::shared_ptr<const opening::OpeningProvider> opening_;
    WdlCalibration calibration_;
    Config config_;
    Clock clock_;
    std::vector<std::unique_ptr<Expert>> shadows_;
    std::uint64_t rejected_proofs_ = 0;
};

} // namespace kadoka::sage_meta
