#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::court {

/*
{
  "責務": { "Role": "司法裁判所の三者（作業者・説明者・評価者）を識別する" },
  "補足": ["評価者の付与は Critic のみ。Appeal の専門 Critic も同じ Role::critic として扱う"]
}
*/
enum class Role { worker, explainer, critic };

/*
{
  "責務": { "Verdict": "1回の審理の判決。ACCEPT 以外は手を採用しない" }
}
*/
enum class Verdict { accept, explanation_remand, move_remand, escalate, deadline_accept_best_so_far };

/*
{
  "責務": { "CourtTier": "残り時間と局面重要度から選ぶ審理の深さ" },
  "補足": ["appeal は escalate 後にのみ入る。開始 tier として選ばれることはない"]
}
*/
enum class CourtTier { summary_judgment, one_hearing, full_trial, appeal };

/*
{
  "責務": { "ExplanationRepresentation": "Explainer が根拠を提出する表現形式" }
}
*/
enum class ExplanationRepresentation {
    structured_claims,
    pv_variation,
    tactical_certificate,
    causal_relation,
    value_decomposition,
    latent_rationale,
    hybrid
};

/*
{
  "責務": { "ObjectionKind": "Critic の反対尋問の種類" }
}
*/
enum class ObjectionKind {
    false_premise,
    omitted_reply,
    tactical_refutation,
    horizon_failure,
    counterexample,
    rule_history_oversight,
    value_inconsistency,
    overconfidence
};

/*
{
  "責務": { "ClaimStatus": "Explainer の主張を検証器が判定した結果" }
}
*/
enum class ClaimStatus { verified, refuted, unverifiable };

/*
{
  "責務": { "RefutationStatus": "Critic が提出した反証線を盤面で再生した結果" }
}
*/
enum class RefutationStatus { proven, unproven, invalid };

/*
{
  "責務": { "FailureKind": "失敗の分類。Case Record への後付けタグに使う" }
}
*/
enum class FailureKind {
    worker_unjustifiable,
    explainer_hallucination,
    explanation_not_faithful,
    critic_false_conviction,
    critic_missed_refutation,
    persuasive_bad_move,
    correct_move_wrong_reason,
    easy_to_explain_bias,
    court_collusion,
    historical_overfit,
    remand_loop,
    appeal_explosion,
    deadline_collapse,
    precedent_misuse,
    fast_court_distillation_loss
};

/*
{
  "責務": { "Quadrant": "正解手と理由の4象限。学習時に2を悪手と誤学習しないために使う" }
}
*/
enum class Quadrant {
    correct_move_correct_reason,
    correct_move_wrong_reason,
    wrong_move_persuasive_reason,
    wrong_move_obviously_wrong_reason
};

/*
{
  "責務": { "RemandTarget": "差し戻し先。説明差戻しは Explainer、着手差戻しは Worker" }
}
*/
enum class RemandTarget { explainer, worker };

/*
{
  "責務": { "to_string": "判決を記録用の英大文字の名前へ変換する" },
  "引数": { "verdict": "変換する判決" },
  "戻り値": { "name": "判決名。定義外の値は例外" },
  "エラー": { "std::invalid_argument": "定義されていない値" }
}
*/
[[nodiscard]] std::string_view to_string(Verdict verdict);

/*
{
  "責務": { "to_string": "失敗分類を記録用の英大文字の名前へ変換する" },
  "引数": { "kind": "変換する失敗分類" },
  "戻り値": { "name": "失敗分類名" },
  "エラー": { "std::invalid_argument": "定義されていない値" }
}
*/
[[nodiscard]] std::string_view to_string(FailureKind kind);

/*
{
  "責務": { "RoleIdentity": "審理に参加した役割の版と checkpoint を記録する" },
  "フィールド": {
    "role": "作業者・説明者・評価者のいずれか",
    "role_id": "役割の識別子（空不可）",
    "version": "版の識別子（空不可）",
    "checkpoint_id": "学習済み checkpoint の識別子（空不可）",
    "historical": "過去世代の snapshot なら true",
    "held_out": "学習に使っていない評価者なら true"
  }
}
*/
struct RoleIdentity {
    Role role = Role::worker;
    std::string role_id;
    std::string version;
    std::string checkpoint_id;
    bool historical = false;
    bool held_out = false;
};

/*
{
  "責務": { "Candidate": "作業者が提出する候補手" },
  "フィールド": {
    "move": "USI 形式などの着手表記（空不可）",
    "confidence": "作業者の確信度。0以上1以下",
    "alternatives": "同じ局面の次点候補（重複と自手は不可）"
  }
}
*/
struct Candidate {
    std::string move;
    double confidence = 0.0;
    std::vector<std::string> alternatives;
};

/*
{
  "責務": { "Claim": "説明者が提出する1件の主張" },
  "フィールド": {
    "claim_id": "説明内で一意な識別子（空不可）",
    "statement": "主張の内容",
    "evidence_ref": "検証に使う証拠（PV・戦術証明などの参照）。空なら検証されず unverifiable となる"
  }
}
*/
struct Claim {
    std::string claim_id;
    std::string statement;
    std::string evidence_ref;
};

/*
{
  "責務": { "Explanation": "説明者の提出物。根拠を構造化して保持する" },
  "フィールド": {
    "representation": "根拠の表現形式",
    "can_explain": "説明を構築できたかどうか。false なら捏造せず差し戻す",
    "claims": "主張の一覧"
  }
}
*/
struct Explanation {
    ExplanationRepresentation representation = ExplanationRepresentation::structured_claims;
    bool can_explain = true;
    std::vector<Claim> claims;
};

/*
{
  "責務": { "Objection": "評価者が提出する1件の反対尋問" },
  "フィールド": {
    "objection_id": "審理内で一意な識別子（空不可）",
    "kind": "反対尋問の種類",
    "target_claim_id": "対象とする主張。盤面反証ならば空でもよい",
    "refutation_line": "盤面反証の手順（USI 列など）。空なら説明への異議のみ"
  }
}
*/
struct Objection {
    std::string objection_id;
    ObjectionKind kind = ObjectionKind::false_premise;
    std::string target_claim_id;
    std::string refutation_line;
};

/*
{
  "責務": { "ObjectionRecord": "異議と、検証器が下した状態を対にして保持する" },
  "フィールド": {
    "objection": "提出された異議",
    "status": "反証線の再生結果。反証線が無い異議は unproven"
  }
}
*/
struct ObjectionRecord {
    Objection objection;
    RefutationStatus status = RefutationStatus::unproven;
};

/*
{
  "責務": { "ClaimCheck": "主張ごとの検証結果" },
  "フィールド": {
    "claim_id": "対象の主張",
    "status": "検証結果"
  }
}
*/
struct ClaimCheck {
    std::string claim_id;
    ClaimStatus status = ClaimStatus::unverifiable;
};

/*
{
  "責務": { "RemandRecord": "差し戻しの発生を記録する" },
  "フィールド": {
    "kind": "EXPLANATION_REMAND か MOVE_REMAND",
    "target": "差し戻し先",
    "attempt": "何番目の候補か（0始まり）",
    "revision": "説明の何回目の提出か（0始まり）"
  }
}
*/
struct RemandRecord {
    Verdict kind = Verdict::explanation_remand;
    RemandTarget target = RemandTarget::explainer;
    std::size_t attempt = 0;
    std::size_t revision = 0;
};

/*
{
  "責務": { "CaseRecord": "1回の審理の全記録。学習・判例・後の結果評価に使う" },
  "フィールド": {
    "position_key": "局面の識別子",
    "tier": "選ばれた審理の深さ",
    "candidates": "作業者の提出した候補（提出順）",
    "explanations": "説明者の提出（提出順）",
    "claim_checks": "主張の検証結果（提出順）",
    "objections": "異議と反証の再生結果（提出順）",
    "remands": "差し戻しの履歴",
    "roles": "参加した役割の identity",
    "verdict": "最終判決",
    "final_move": "最終的に採用された手。ESCALATE では空",
    "fallback_used": "合法 fallback を採用したか",
    "appeal_used": "上訴審理を行ったか",
    "compute_ms": "消費した論理時間（ミリ秒）",
    "deadline_ms": "審理に与えられた予算（ミリ秒）",
    "failure_tags": "後から付与する失敗分類",
    "later_outcome": "対局後の結果。対局が終わるまで空"
  },
  "補足": ["判決は審理中の記録から決まる。later_outcome と failure_tags は後から追記される"]
}
*/
struct CaseRecord {
    std::string position_key;
    CourtTier tier = CourtTier::one_hearing;
    std::vector<Candidate> candidates;
    std::vector<Explanation> explanations;
    std::vector<ClaimCheck> claim_checks;
    std::vector<ObjectionRecord> objections;
    std::vector<RemandRecord> remands;
    std::vector<RoleIdentity> roles;
    Verdict verdict = Verdict::escalate;
    std::string final_move;
    bool fallback_used = false;
    bool appeal_used = false;
    std::uint64_t compute_ms = 0;
    std::uint64_t deadline_ms = 0;
    std::vector<FailureKind> failure_tags;
    std::string later_outcome;
};

/*
{
  "責務": { "CourtSettings": "審理の深さ・切替・上限の設定" },
  "フィールド": {
    "full_trial_min_importance": "Full Trial を選ぶ局面重要度の下限（0から1）",
    "summary_below_ms": "残り時間がこれ未満なら Summary Judgment",
    "full_trial_min_remaining_ms": "Full Trial に必要な残り時間",
    "full_trial_max_attempts": "Full Trial で候補を提出させる上限",
    "full_trial_max_revisions": "Full Trial で説明を再提出させる上限（初回を除く）"
  },
  "補足": ["数値はすべて #333 の初期値。実測後に定義する"]
}
*/
struct CourtSettings {
    double full_trial_min_importance = 0.7;           /* #333 初期値 */
    std::uint64_t summary_below_ms = 500;             /* #333 初期値 */
    std::uint64_t full_trial_min_remaining_ms = 5000; /* #333 初期値 */
    std::size_t full_trial_max_attempts = 4;          /* #333 初期値 */
    std::size_t full_trial_max_revisions = 2;         /* #333 初期値 */
};

/*
{
  "責務": { "CourtCosts": "各役割と検証の論理時間コスト（ミリ秒）" },
  "フィールド": {
    "worker_ms": "作業者1回の提出",
    "explainer_ms": "説明者1回の提出",
    "critic_ms": "評価者1回の反対尋問",
    "verifier_ms": "主張または反証1件の検証"
  },
  "補足": ["論理時間で計上し、実時間の計測は行わない。実時間との対応は #217 の Core adapter で定める"]
}
*/
struct CourtCosts {
    std::uint64_t worker_ms = 10;    /* #333 初期値 */
    std::uint64_t explainer_ms = 10; /* #333 初期値 */
    std::uint64_t critic_ms = 10;    /* #333 初期値 */
    std::uint64_t verifier_ms = 1;   /* #333 初期値 */
};

/*
{
  "責務": { "WorkerRole": "候補手を提出する役割の境界" },
  "処理": ["propose で局面と除外手を受け取り候補を返す"]
}
*/
class WorkerRole {
  public:
    /*
    {
      "責務": { "~WorkerRole": "派生型を基底経由で安全に破棄する" }
    }
    */
    virtual ~WorkerRole() = default;

    /*
    {
      "責務": { "identity": "この役割の版と checkpoint を返す" },
      "戻り値": { "identity": "役割の identity" }
    }
    */
    [[nodiscard]] virtual RoleIdentity identity() const = 0;

    /*
    {
      "責務": { "propose": "局面に対する候補手を1件提出する" },
      "引数": {
        "position_key": "局面の識別子",
        "attempt": "何番目の提出か（0始まり）",
        "rejected": "差し戻し済みで再提出してはならない手"
      },
      "戻り値": { "candidate": "提出された候補" }
    }
    */
    [[nodiscard]] virtual Candidate propose(const std::string& position_key, std::size_t attempt,
                                            const std::vector<std::string>& rejected) const = 0;
};

/*
{
  "責務": { "ExplainerRole": "候補手の根拠を提出する役割の境界" },
  "処理": ["explain は候補と再提出番号を受け取り根拠を返す。説明できなければ can_explain を false にする"]
}
*/
class ExplainerRole {
  public:
    /*
    {
      "責務": { "~ExplainerRole": "派生型を基底経由で安全に破棄する" }
    }
    */
    virtual ~ExplainerRole() = default;

    /*
    {
      "責務": { "identity": "この役割の版と checkpoint を返す" },
      "戻り値": { "identity": "役割の identity" }
    }
    */
    [[nodiscard]] virtual RoleIdentity identity() const = 0;

    /*
    {
      "責務": { "explain": "候補手の根拠を提出する。根拠がなければ捏造せず can_explain を false にする" },
      "引数": {
        "position_key": "局面の識別子",
        "candidate": "説明対象の候補",
        "revision": "何回目の提出か（0始まり）"
      },
      "戻り値": { "explanation": "構造化された根拠" }
    }
    */
    [[nodiscard]] virtual Explanation explain(const std::string& position_key, const Candidate& candidate,
                                              std::size_t revision) const = 0;
};

/*
{
  "責務": { "CriticRole": "説明と候補手へ反対尋問する役割の境界" },
  "処理": ["cross_examine は候補と説明を受け取り異議の一覧を返す。多数決は行わない"]
}
*/
class CriticRole {
  public:
    /*
    {
      "責務": { "~CriticRole": "派生型を基底経由で安全に破棄する" }
    }
    */
    virtual ~CriticRole() = default;

    /*
    {
      "責務": { "identity": "この役割の版と checkpoint を返す" },
      "戻り値": { "identity": "役割の identity" }
    }
    */
    [[nodiscard]] virtual RoleIdentity identity() const = 0;

    /*
    {
      "責務": { "cross_examine": "候補と説明へ反対尋問し、異議を返す" },
      "引数": {
        "position_key": "局面の識別子",
        "candidate": "審理中の候補",
        "explanation": "説明者の提出"
      },
      "戻り値": { "objections": "異議の一覧（提出順）" }
    }
    */
    [[nodiscard]] virtual std::vector<Objection> cross_examine(const std::string& position_key,
                                                               const Candidate& candidate,
                                                               const Explanation& explanation) const = 0;
};

/*
{
  "責務": { "ClaimVerifier": "主張の証拠を検証する境界。盤面の検証は呼び出し側の adapter が行う" }
}
*/
class ClaimVerifier {
  public:
    /*
    {
      "責務": { "~ClaimVerifier": "派生型を基底経由で安全に破棄する" }
    }
    */
    virtual ~ClaimVerifier() = default;

    /*
    {
      "責務": { "verify": "1件の主張を証拠に照らして判定する" },
      "引数": { "position_key": "局面の識別子", "claim": "判定する主張" },
      "戻り値": { "status": "verified・refuted・unverifiable のいずれか" }
    }
    */
    [[nodiscard]] virtual ClaimStatus verify(const std::string& position_key, const Claim& claim) const = 0;
};

/*
{
  "責務": { "RefutationVerifier": "Critic の反証線を盤面で再生する境界。合法性と勝敗は呼び出し側が判定する" }
}
*/
class RefutationVerifier {
  public:
    /*
    {
      "責務": { "~RefutationVerifier": "派生型を基底経由で安全に破棄する" }
    }
    */
    virtual ~RefutationVerifier() = default;

    /*
    {
      "責務": { "replay": "候補手の後に反証線を再生し、候補が成立しないかを判定する" },
      "引数": {
        "position_key": "局面の識別子",
        "candidate": "反証の対象となる候補",
        "objection": "反証線を含む異議"
      },
      "戻り値": { "status": "proven（反証成立）・unproven（不成立）・invalid（反証線が不正）" }
    }
    */
    [[nodiscard]] virtual RefutationStatus replay(const std::string& position_key, const Candidate& candidate,
                                                  const Objection& objection) const = 0;
};

/*
{
  "責務": { "CourtRequest": "1局面の審理に必要な役割・検証器・予算を束ねる" },
  "フィールド": {
    "position_key": "局面の識別子（空不可）",
    "worker": "作業者（必須）",
    "explainer": "説明者（必須）",
    "critic": "評価者（必須）。Summary Judgment では安価な評価者を渡す",
    "appeal_critic": "上訴用の専門評価者（任意）",
    "claim_verifier": "主張の検証器（必須）",
    "refutation_verifier": "反証の再生器（必須）",
    "deadline_ms": "審理の論理時間予算（ミリ秒）",
    "importance": "局面の重要度（0から1）",
    "legal_fallback_move": "予算切れ時に使う合法手（空不可。合法性は呼び出し側が保証する）"
  }
}
*/
struct CourtRequest {
    std::string position_key;
    const WorkerRole* worker = nullptr;
    const ExplainerRole* explainer = nullptr;
    const CriticRole* critic = nullptr;
    const CriticRole* appeal_critic = nullptr;
    const ClaimVerifier* claim_verifier = nullptr;
    const RefutationVerifier* refutation_verifier = nullptr;
    std::uint64_t deadline_ms = 0;
    double importance = 0.0;
    std::string legal_fallback_move;
};

/*
{
  "責務": { "CourtResult": "審理の判決・採用手・全記録を返す" },
  "フィールド": {
    "verdict": "判決",
    "move": "採用手。ESCALATE では空",
    "record": "Case Record 全体"
  }
}
*/
struct CourtResult {
    Verdict verdict = Verdict::escalate;
    std::string move;
    CaseRecord record;
};

/*
{
  "責務": { "select_tier": "残り時間と局面重要度から開始する審理の深さを選ぶ" },
  "処理": [
    "1: 残り時間が summary_below_ms 未満なら Summary Judgment",
    "2: 重要度が下限未満なら One Hearing",
    "3: 残り時間が十分なら Full Trial、足りなければ One Hearing"
  ],
  "引数": { "remaining_ms": "残り時間（ミリ秒）", "importance": "局面重要度（0から1）", "settings": "審理設定" },
  "戻り値": { "tier": "開始する審理の深さ" },
  "エラー": { "std::invalid_argument": "重要度が有限でないか0から1の範囲外" }
}
*/
[[nodiscard]] CourtTier select_tier(std::uint64_t remaining_ms, double importance, const CourtSettings& settings);

/*
{
  "責務": { "classify_quadrant": "正解手かどうかと理由の成立で4象限へ分類する" },
  "処理": ["1: 手の正誤と理由の成立を組み合わせる"],
  "引数": {
    "move_correct": "教師または検索の証拠で手が正しいか",
    "reason_supported": "採用時の説明に矛盾する主張と盤面反証が無かったか"
  },
  "戻り値": { "quadrant": "4象限のいずれか" }
}
*/
[[nodiscard]] Quadrant classify_quadrant(bool move_correct, bool reason_supported);

/*
{
  "責務": { "select_critic": "評価者の候補から、seed で再現可能に1体を選ぶ" },
  "処理": [
    "1: 空の候補群を拒否する",
    "2: seed % 100 で held-out・過去世代・現行の群を選ぶ（該当群が空なら現行群へ戻す）",
    "3: 群内の位置を seed / 100 で選ぶ"
  ],
  "引数": {
    "pool": "評価者の候補",
    "seed": "選択の seed",
    "held_out_percent": "held-out を選ぶ割合（0から100）",
    "historical_percent": "過去世代を選ぶ割合（0から100）。held_out_percent と合計で100以下"
  },
  "戻り値": { "identity": "選ばれた評価者の identity" },
  "エラー": { "std::invalid_argument": "候補が空、または割合が不正" }
}
*/
[[nodiscard]] RoleIdentity select_critic(const std::vector<RoleIdentity>& pool, std::uint64_t seed,
                                         std::uint32_t held_out_percent, std::uint32_t historical_percent);

/*
{
  "責務": { "PrecedentHint": "過去の判例から得た参考情報。判決を直接決めない" },
  "フィールド": {
    "pattern_key": "説明表現と異議種類の組による判例の型",
    "verdict": "過去の判決（参考）",
    "failure_tags": "過去に付いた失敗分類",
    "requires_revalidation": "常に true。現在の局面で再検証が必要"
  }
}
*/
struct PrecedentHint {
    std::string pattern_key;
    Verdict verdict = Verdict::escalate;
    std::vector<FailureKind> failure_tags;
    bool requires_revalidation = true;
};

/*
{
  "責務": { "PrecedentMemory": "Case Record から判例の型を作り、検索できるようにする" },
  "フィールド": { "entries": "保存した判例の型と判決（記録の追加順）" },
  "補足": ["検索結果は PrecedentHint で返し、判決を直接決めない。再検証は審理で行う"]
}
*/
class PrecedentMemory {
  public:
    /*
    {
      "責務": { "add": "Case Record から判例の型を作って保存する" },
      "処理": ["1: 候補・説明・異議から型の文字列を作る", "2: 判決と失敗分類を添えて保存する"],
      "引数": { "record": "保存する Case Record" },
      "戻り値": {},
      "副作用": { "entries": "判例を1件追加する" }
    }
    */
    void add(const CaseRecord& record);

    /*
    {
      "責務": { "find": "同じ型の判例を保存順に返す" },
      "引数": { "pattern_key": "検索する型" },
      "戻り値": { "hints": "参考情報の一覧（requires_revalidation は常に true）" }
    }
    */
    [[nodiscard]] std::vector<PrecedentHint> find(const std::string& pattern_key) const;

    /*
    {
      "責務": { "size": "保存した判例の件数を返す" },
      "戻り値": { "count": "判例の件数" }
    }
    */
    [[nodiscard]] std::size_t size() const;

  private:
    /* 判例の型と判決・失敗分類を保存順に持つ内部表 */
    std::vector<PrecedentHint> entries_;
};

/*
{
  "責務": { "Court": "Worker・Explainer・Critic の審理を1局面分実行し、判決と記録を返す" },
  "処理": ["judge で候補の提出、説明、反対尋問、判決、予算管理を行う"],
  "フィールド": {
    "settings": "審理設定",
    "costs": "論理時間コスト"
  }
}
*/
class Court {
  public:
    /*
    {
      "責務": { "Court": "設定とコストを受け取って審理器を作る" },
      "引数": { "settings": "審理設定", "costs": "論理時間コスト" },
      "エラー": { "std::invalid_argument": "割合・重要度・試行回数が不正" }
    }
    */
    Court(const CourtSettings& settings, const CourtCosts& costs);

    /*
    {
      "責務": { "judge": "1局面の審理を行い、判決と記録を返す" },
      "処理": [
        "1: 入力を検証し、残り時間から審理の深さを選ぶ",
        "2: 候補を提出させ、説明と反対尋問を行う。説明差戻しは再提出、着手差戻しは次候補へ進む",
        "3: 候補が採用されれば ACCEPT を返す",
        "4: 予算切れなら盤面反証の成立していない最善候補、無ければ合法 fallback を返す",
        "5: 予算内で決まらなければ上訴審理を1回行い、なお決まらなければ ESCALATE を返す"
      ],
      "引数": { "request": "審理の入力" },
      "戻り値": { "result": "判決、採用手、Case Record" },
      "副作用": { "なし": "状態を持たず、同じ入力と役割の応答なら同じ結果を返す" },
      "エラー": {
        "std::invalid_argument": "入力の欠落、候補の不正、説明や異議の識別子の重複",
        "std::logic_error": "役割の応答が契約に反する場合（未定義の参照など）"
      }
    }
    */
    [[nodiscard]] CourtResult judge(const CourtRequest& request) const;

  private:
    /* 審理の深さごとの上限 */
    CourtSettings settings_;
    /* 論理時間コスト */
    CourtCosts costs_;
};

} /* namespace kadoka::court */
