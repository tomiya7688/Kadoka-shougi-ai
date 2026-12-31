#pragma once

/* {
  "責務": "Worker・Explainer・Critic の3役割による着手の立証と反証（Issue #332）の契約、討論制御、反例記憶、Critic選択、#323向けの記録を提供する",
  "依存": "標準ライブラリのみ。局面と指し手は呼び出し側が決めた文字列キー（USI文字列など）で表す"
} */

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::wec {

/* {
  "責務": "Role: 3役割（作業者・説明者・評価者）を区別する",
  "値": { "Worker": "候補手を選ぶ", "Explainer": "手を擁護する根拠を作る", "Critic": "説明と手を反証する" }
} */
enum class Role { Worker, Explainer, Critic };

/* {
  "責務": "RepresentationKind: 説明の表現形式を区別する。自然言語は補助であり真偽判定には使わない",
  "値": "NaturalLanguage 以下の9種（Issue #332の候補表）"
} */
enum class RepresentationKind {
    NaturalLanguage,
    StructuredClaims,
    TacticalPredicates,
    PrincipalVariation,
    CausalGraph,
    FeatureAttribution,
    LatentRationale,
    ProofCertificate,
    Hybrid
};

/* {
  "責務": "ClaimKind: 説明claimの種類を区別し、検証に使う道具の並びを決める",
  "値": "Tactical / Strategic / RuleCheck / Counterfactual / ValueDelta / Other"
} */
enum class ClaimKind { Tactical, Strategic, RuleCheck, Counterfactual, ValueDelta, Other };

/* {
  "責務": "VerificationTool: claimを検証する非言語の道具を区別する。None は言語だけの根拠を表し、検証として数えない",
  "値": "None / CoreRuleCheck / TacticalSolver / SearchPv / ValueDelta / Counterfactual / ActualRollout / TeacherEngine / LaterGameOutcome"
} */
enum class VerificationTool {
    None,
    CoreRuleCheck,
    TacticalSolver,
    SearchPv,
    ValueDelta,
    Counterfactual,
    ActualRollout,
    TeacherEngine,
    LaterGameOutcome
};

/* {
  "責務": "ClaimStatus: claimの検証結果を区別する。言語説明だけのclaimは Unverified のまま残す",
  "値": "Unverified: 非言語の道具で確かめられていない / Verified: 道具が支持した / Refuted: 道具が否定した"
} */
enum class ClaimStatus { Unverified, Verified, Refuted };

/* {
  "責務": "CriticVerdict: Criticの判定を区別する。説明の欠陥と手の欠陥を混同しない",
  "値": "Accept: 反証が見つからない / ExplanationFlaw: 説明が弱い・誤り / MoveFlaw: 手そのものが危険"
} */
enum class CriticVerdict { Accept, ExplanationFlaw, MoveFlaw };

/* {
  "責務": "RejectTarget: 突き返し先を区別する。Explanation Reject は Explainer へ、Move Reject と説明不能は Worker へ戻す",
  "値": "None: 突き返さない / ToExplainer: 説明を作り直させる / ToWorker: 別の手を選ばせる"
} */
enum class RejectTarget { None, ToExplainer, ToWorker };

/* {
  "責務": "FailureKind: Issue #332 の失敗分類を記録する",
  "値": "15種（WORKER_UNJUSTIFIABLE から LATENT_RATIONALE_COLLAPSE まで）"
} */
enum class FailureKind {
    WorkerUnjustifiable,
    ExplainerHallucination,
    ExplanationNotFaithful,
    CriticFalsePositive,
    CriticMissedRefutation,
    CriticStyleOverfit,
    EasyToExplainBias,
    AdversarialCollusion,
    Coadaptation,
    DebateLoop,
    ComputeExplosion,
    DeadlineReject,
    CorrectMoveWrongReason,
    WrongMovePersuasiveReason,
    LatentRationaleCollapse
};

/* {
  "責務": "DebateMode: 討論の深さを区別する。Full は最大ラウンドまで、OneRound は1ラウンド、DistilledFastPath は蒸留した反例表で先に除外してから1ラウンド行う",
  "値": "Full / OneRound / DistilledFastPath"
} */
enum class DebateMode { Full, OneRound, DistilledFastPath };

/* {
  "責務": "DecisionKind: 最終的な着手の決まり方を区別する",
  "値": "Accepted: Criticが通した / FallbackBestSoFar: 期限切れで最善の合法手 / FallbackFirstLegal: 提案が尽きて先頭の合法手 / NoLegalMove: 合法手が無い"
} */
enum class DecisionKind { Accepted, FallbackBestSoFar, FallbackFirstLegal, NoLegalMove };

/* {
  "責務": "to_string: 列挙値の表示名（英語の識別子）を返す。記録（JSON・ログ）に使う",
  "引数": { "value": "変換する列挙値（各種）" },
  "戻り値": "表示名。未知の値は unknown を返す",
  "副作用": "なし",
  "エラー": "なし"
} */
std::string_view to_string(ClaimStatus value);
std::string_view to_string(VerificationTool value);
std::string_view to_string(RejectTarget value);
std::string_view to_string(FailureKind value);
std::string_view to_string(DebateMode value);
std::string_view to_string(DecisionKind value);

/* {
  "責務": "Claim: 説明を検証可能な主張へ分解した1件",
  "フィールド": { "id": "説明内で一意な識別子", "text": "主張の文（表示用。真偽判定には使わない）", "kind": "主張の種類", "load_bearing": "着手の採用に必須かどうか", "predicate": "道具が機械的に確かめる述語（空なら道具は判定できない）" }
} */
struct Claim {
    std::string id;
    std::string text;
    ClaimKind kind = ClaimKind::Other;
    bool load_bearing = true;
    std::string predicate = {};
};

/* {
  "責務": "ClaimCheck: 1つの検証道具によるclaimの確認結果",
  "フィールド": { "claim_id": "対象のclaim", "tool": "使った道具（None は無効）", "status": "結果", "evidence": "道具が返した根拠の要約" }
} */
struct ClaimCheck {
    std::string claim_id;
    VerificationTool tool = VerificationTool::None;
    ClaimStatus status = ClaimStatus::Unverified;
    std::string evidence;
};

/* {
  "責務": "Proposal: Workerが出した候補手と評価",
  "フィールド": { "move": "指し手（USI文字列など）", "value": "評価値（大きいほど良い）", "confidence": "0以上1以下の信頼度", "alternatives": "比較した他の候補手" }
} */
struct Proposal {
    std::string move;
    double value = 0.0;
    double confidence = 0.0;
    std::vector<std::string> alternatives;
};

/* {
  "責務": "Explanation: Explainerが作る、手を擁護する根拠の契約（表現形式に依らない共通形）",
  "フィールド": {
    "representation": "表現形式",
    "claims": "検証可能な主張の列",
    "supporting_evidence": "PVや探索結果などの根拠の参照",
    "assumptions": "前提",
    "predicted_replies": "予測される相手の応手",
    "failure_conditions": "この説明が崩れる条件",
    "confidence": "0以上1以下の信頼度（自己申告。単独では採用根拠にしない）",
    "unsupported_flags": "根拠が無い・不明な点の申告",
    "cannot_justify": "根拠を作れなかった時 true（Worker へ突き返す）",
    "text": "任意の自然言語説明（真偽判定には使わない）"
  }
} */
struct Explanation {
    RepresentationKind representation = RepresentationKind::NaturalLanguage;
    std::vector<Claim> claims;
    std::vector<std::string> supporting_evidence;
    std::vector<std::string> assumptions;
    std::vector<std::string> predicted_replies;
    std::vector<std::string> failure_conditions;
    double confidence = 0.0;
    std::vector<std::string> unsupported_flags;
    bool cannot_justify = false;
    std::string text;
};

/* {
  "責務": "CriticReport: Criticの反証結果",
  "フィールド": {
    "verdict": "判定",
    "refutation_line": "反証の筋（反例・反駁の手順）。Accept の時は空",
    "failing_claim_ids": "問題のあるclaimの識別子",
    "counterexample": "最小の反例（無ければ空）"
  }
} */
struct CriticReport {
    CriticVerdict verdict = CriticVerdict::Accept;
    std::string refutation_line;
    std::vector<std::string> failing_claim_ids;
    std::string counterexample;
};

/* {
  "責務": "WorkerPolicy: 候補手を選ぶ役割の差し替え点（Workerの実装はこの契約に従う）",
  "処理": "局面と合法手と除外手から1つの提案を返す。提案が無ければ nullopt"
} */
class WorkerPolicy {
  public:
    /* {
      "責務": "~WorkerPolicy: 派生クラスを基底ポインタ経由で安全に破棄する",
      "副作用": "なし"
    } */
    virtual ~WorkerPolicy() = default;

    /* {
      "責務": "propose: 除外されていない合法手から候補手を1つ提案する",
      "引数": { "position_key": "局面の識別子", "legal_moves": "合法手の一覧", "excluded": "すでに突き返された手" },
      "戻り値": "提案。無ければ nullopt"
    } */
    [[nodiscard]] virtual std::optional<Proposal> propose(const std::string& position_key,
                                                          const std::vector<std::string>& legal_moves,
                                                          const std::set<std::string>& excluded) = 0;
};

/* {
  "責務": "ExplainerPolicy: 手を擁護する根拠を作る役割の差し替え点",
  "処理": "提案と、これまでのCriticの反証から説明を作る。作れなければ cannot_justify を立てる"
} */
class ExplainerPolicy {
  public:
    /* {
      "責務": "~ExplainerPolicy: 派生クラスを基底ポインタ経由で安全に破棄する",
      "副作用": "なし"
    } */
    virtual ~ExplainerPolicy() = default;

    /* {
      "責務": "explain: 提案を擁護する説明を作る（修正時は過去の反証を受け取る）",
      "引数": { "proposal": "対象の提案", "prior": "これまでのCriticの反証（新しい順ではなく発生順）" },
      "戻り値": "説明"
    } */
    [[nodiscard]] virtual Explanation explain(const Proposal& proposal, const std::vector<CriticReport>& prior) = 0;
};

/* {
  "責務": "CriticPolicy: 説明と手を反証する役割の差し替え点。検証結果を受けて判定する",
  "処理": "手・説明・claimの検証結果から反証を作る"
} */
class CriticPolicy {
  public:
    /* {
      "責務": "~CriticPolicy: 派生クラスを基底ポインタ経由で安全に破棄する",
      "副作用": "なし"
    } */
    virtual ~CriticPolicy() = default;

    /* {
      "責務": "attack: 説明と手を反証し、判定を返す",
      "引数": { "proposal": "対象の提案", "explanation": "対象の説明", "checks": "claimの検証結果" },
      "戻り値": "反証結果"
    } */
    [[nodiscard]] virtual CriticReport attack(const Proposal& proposal, const Explanation& explanation,
                                              const std::vector<ClaimCheck>& checks) = 0;
};

/* {
  "責務": "ClaimVerifier: 非言語の検証道具で1つのclaimを確かめる差し替え点",
  "処理": "局面・手・claimと道具を受けて確認結果を返す"
} */
class ClaimVerifier {
  public:
    /* {
      "責務": "~ClaimVerifier: 派生クラスを基底ポインタ経由で安全に破棄する",
      "副作用": "なし"
    } */
    virtual ~ClaimVerifier() = default;

    /* {
      "責務": "verify: 指定の道具でclaimを確かめる",
      "引数": { "position_key": "局面", "move": "手", "claim": "対象のclaim", "tool": "使う道具（None は呼ばれない）" },
      "戻り値": "確認結果"
    } */
    [[nodiscard]] virtual ClaimCheck verify(const std::string& position_key, const std::string& move,
                                            const Claim& claim, VerificationTool tool) = 0;
};

/* {
  "責務": "tools_for: claimの種類に対して順に使う検証道具の並びを返す。言語だけの道具は含めない",
  "引数": { "kind": "claimの種類" },
  "戻り値": "道具の並び（空にならない）",
  "副作用": "なし",
  "エラー": "なし"
} */
std::vector<VerificationTool> tools_for(ClaimKind kind);

/* {
  "責務": "aggregate_claim_status: 道具ごとの結果から1つのclaimの状態を決める。None の結果は無視する",
  "処理": "1 Refuted があれば Refuted、無く Verified があれば Verified、それ以外は Unverified",
  "引数": { "checks": "同一claimの確認結果の列" },
  "戻り値": "claimの状態",
  "副作用": "なし",
  "エラー": "なし"
} */
ClaimStatus aggregate_claim_status(const std::vector<ClaimCheck>& checks);

/* {
  "責務": "validate_explanation: Explanation の表現形式に依らない共通形の不整合を検出する（言語の真偽は判定しない）",
  "処理": "信頼度が有限で0以上1以下か、claim の識別子が空でなく一意か、根拠を作れた（cannot_justify が偽）説明に claim が1つ以上あるかを確かめる",
  "引数": { "explanation": "検査する説明" },
  "戻り値": "問題の説明文の列。空なら共通形として整合している",
  "副作用": "なし",
  "エラー": "なし（不整合は戻り値で返す）"
} */
std::vector<std::string> validate_explanation(const Explanation& explanation);

/* {
  "責務": "FailureRecord: 反例記憶の1件。提案・説明・反証・結果を残し、同じ失敗の再利用に使う",
  "フィールド": {
    "pattern_key": "局面パターンの識別子",
    "move": "失敗した手",
    "kind": "失敗の分類",
    "refutation_line": "反証の筋",
    "counterexample": "最小の反例",
    "final_result": "最終的な結果（例: rejected_to_worker）"
  }
} */
struct FailureRecord {
    std::string pattern_key;
    std::string move;
    FailureKind kind = FailureKind::CriticMissedRefutation;
    std::string refutation_line;
    std::string counterexample;
    std::string final_result;
};

/* {
  "責務": "CounterexampleMemory: 反例を（局面パターン, 手）ごとに保存し、同じ失敗を再利用する",
  "処理": "同じ（パターン, 手）の記録は件数を増やし、最初の反証を残す",
  "フィールド": { "records_": "（パターン, 手）をキーにした記録と件数" }
} */
class CounterexampleMemory {
  public:
    /* {
      "責務": "add: 失敗記録を1件保存する",
      "引数": { "record": "保存する記録" },
      "副作用": "同じキーの件数を1増やす",
      "エラー": "pattern_key または move が空なら std::invalid_argument"
    } */
    void add(const FailureRecord& record);

    /* {
      "責務": "refuted_moves: 局面パターンで過去に手が反証された手の一覧を返す",
      "引数": { "pattern_key": "局面パターン", "min_count": "この件数以上の記録だけを返す" },
      "戻り値": "手の集合",
      "副作用": "なし"
    } */
    [[nodiscard]] std::set<std::string> refuted_moves(const std::string& pattern_key, std::size_t min_count) const;

    /* {
      "責務": "count: 指定の（パターン, 手）の記録件数を返す",
      "引数": { "pattern_key": "局面パターン", "move": "手" },
      "戻り値": "件数（無ければ 0）",
      "副作用": "なし"
    } */
    [[nodiscard]] std::size_t count(const std::string& pattern_key, const std::string& move) const;

    /* {
      "責務": "size: 保存されている（パターン, 手）の種類数を返す",
      "戻り値": "種類数",
      "副作用": "なし"
    } */
    [[nodiscard]] std::size_t size() const;

    /* {
      "責務": "to_jsonl: 保存中の反例記憶を JSON Lines（1件1行、キー順は決定的）にする",
      "処理": "（パターン, 手）の順に1件ずつ、キーは pattern_key・move・kind・refutation_line・counterexample・final_result・count の7つ",
      "戻り値": "各行が1件の JSON オブジェクトで、各行の末尾は改行。記憶が空なら空文字列",
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] std::string to_jsonl() const;

    /* {
      "責務": "from_jsonl: to_jsonl の形式を厳格に読み、反例記憶を復元する",
      "処理": "空行は読み飛ばす。各行は上の7つのキーが過不足なく1回ずつ現れる JSON オブジェクトでなければならない。同じ（パターン, 手）が2回現れたら拒否する",
      "引数": { "text": "JSON Lines の文字列" },
      "戻り値": "復元した反例記憶",
      "副作用": "なし",
      "エラー": "std::invalid_argument: 形式が不正、キーの過不足、分類名が未知、件数が1未満、局面パターンか手が空、同じ（パターン, 手）の重複がある場合"
    } */
    [[nodiscard]] static CounterexampleMemory from_jsonl(std::string_view text);

  private:
    struct Entry {
        FailureRecord first;
        std::size_t count = 0;
    };
    std::map<std::pair<std::string, std::string>, Entry> records_;
};

/* {
  "責務": "DebateConfig: 討論の上限（ラウンド・Worker試行・計算予算）と深さを定める",
  "フィールド": {
    "mode": "討論の深さ",
    "max_rounds": "Explanation Reject を繰り返せる上限（1以上）",
    "max_worker_attempts": "Workerへ提案を求める上限（1以上）",
    "budget_units": "計算予算（期限の代わりに使う決定的な単位）",
    "cost_per_call": "役割1回の呼び出しに使う単位",
    "fast_path_min_count": "DistilledFastPath で反例表に載せる最小件数（1以上）"
  }
} */
struct DebateConfig {
    DebateMode mode = DebateMode::Full;
    std::size_t max_rounds = 3;
    std::size_t max_worker_attempts = 8;
    std::uint64_t budget_units = 1000;
    std::uint64_t cost_per_call = 1;
    std::size_t fast_path_min_count = 2;
};

/* {
  "責務": "DebateTrace: #323 の表示に使う討論の記録（採用・突き返しの漏斗と計算量）",
  "フィールド": {
    "position_key": "局面", "mode": "討論の深さ", "proposals": "提案数", "worker_rejects": "Workerへ戻した数",
    "explanation_rejects": "説明の突き返し数", "move_rejects": "手の突き返し数", "critic_refutations": "反証が見つかった数",
    "corrections": "突き返し後に採用へ至った数", "rounds": "Criticの審理回数", "compute_units": "使った計算単位",
    "reused_refutations": "反例記憶から事前に除外した手の数", "first_pass_accepted": "最初の提案が突き返されず採用されたか",
    "checkpoint_ids": "Worker/Explainer/Critic の checkpoint 識別子", "failures": "記録された失敗分類"
  }
} */
struct DebateTrace {
    std::string position_key;
    DebateMode mode = DebateMode::Full;
    std::size_t proposals = 0;
    std::size_t worker_rejects = 0;
    std::size_t explanation_rejects = 0;
    std::size_t move_rejects = 0;
    std::size_t critic_refutations = 0;
    std::size_t corrections = 0;
    std::size_t rounds = 0;
    std::uint64_t compute_units = 0;
    std::size_t reused_refutations = 0;
    bool first_pass_accepted = false;
    std::vector<std::string> checkpoint_ids;
    std::vector<FailureKind> failures;
};

/* {
  "責務": "DebateResult: 討論の最終結果（着手と決まり方と記録）",
  "フィールド": { "decision": "決まり方", "move": "着手（合法手が無ければ nullopt）", "trace": "討論の記録" }
} */
struct DebateResult {
    DecisionKind decision = DecisionKind::NoLegalMove;
    std::optional<std::string> move;
    DebateTrace trace;
};

/* {
  "責務": "RoundRecord: 討論1回分の失敗データ（提案・説明・検証・反証）。学習と蒸留の入力になる",
  "フィールド": {
    "position_key": "局面", "proposal": "提案", "explanation": "この回の説明", "checks": "claimの検証結果",
    "report": "必須claimの強制を反映した最終の反証。explanation.cannot_justify が真の回は審理が無く既定値"
  }
} */
struct RoundRecord {
    std::string position_key;
    Proposal proposal;
    Explanation explanation;
    std::vector<ClaimCheck> checks;
    CriticReport report;
};

/* {
  "責務": "DebateController: Propose→Justify→Attack→Revise の討論を、上限と予算の中で進めて1手を決める",
  "処理": "Worker提案ごとに説明と反証を行い、採用・突き返し・期限fallbackのどれかで必ず終える",
  "フィールド": { "config_": "討論の上限", "worker_": "Worker", "explainer_": "Explainer", "critic_": "Critic", "verifier_": "検証道具", "memory_": "反例記憶（任意）" }
} */
class DebateController {
  public:
    /* {
      "責務": "DebateController: 役割と設定を受け取り、討論の制御器を作る",
      "引数": { "config": "討論の上限", "worker": "Worker", "explainer": "Explainer", "critic": "Critic", "verifier": "検証道具", "memory": "反例記憶（nullptr 可）" },
      "戻り値": "制御器",
      "エラー": "std::invalid_argument: 役割・検証道具が空、または上限が0の場合"
    } */
    DebateController(DebateConfig config, std::unique_ptr<WorkerPolicy> worker,
                     std::unique_ptr<ExplainerPolicy> explainer, std::unique_ptr<CriticPolicy> critic,
                     std::unique_ptr<ClaimVerifier> verifier, CounterexampleMemory* memory);

    /* {
      "責務": "decide: 局面の合法手から討論を行い、1手を決める",
      "処理": "1 再利用: 反例記憶の既知の反証手を除外する（DistilledFastPath は件数が閾値以上のもの）。2 提案ごとに説明・検証・反証を行う。3 採用、突き返し、期限切れ（best-so-far）、提案尽きの順で終える",
      "引数": { "position_key": "局面", "legal_moves": "合法手の一覧", "checkpoint_ids": "役割の checkpoint 識別子" },
      "戻り値": "討論の結果",
      "副作用": "反例記憶に失敗を追加する",
      "エラー": "std::invalid_argument: position_key が空の場合"
    } */
    [[nodiscard]] DebateResult decide(const std::string& position_key, const std::vector<std::string>& legal_moves,
                                      const std::vector<std::string>& checkpoint_ids);

    /* {
      "責務": "set_round_observer: 討論の各回を受け取る関数を登録する",
      "引数": { "observer": "各回の記録を受け取る関数（空なら通知しない）" },
      "戻り値": "なし",
      "副作用": "以後の decide が observer を呼ぶ",
      "エラー": "なし"
    } */
    void set_round_observer(std::function<void(const RoundRecord&)> observer);

  private:
    DebateConfig config_;
    std::unique_ptr<WorkerPolicy> worker_;
    std::unique_ptr<ExplainerPolicy> explainer_;
    std::unique_ptr<CriticPolicy> critic_;
    std::unique_ptr<ClaimVerifier> verifier_;
    CounterexampleMemory* memory_;
    std::function<void(const RoundRecord&)> observer_;
};

/* {
  "責務": "CriticSnapshot: 過去世代・held-out のCriticを登録する1件",
  "フィールド": { "id": "識別子", "generation": "世代番号", "held_out": "評価専用（学習の反例に使わない）か", "critic": "Criticの実体" }
} */
struct CriticSnapshot {
    std::string id;
    std::uint64_t generation = 0;
    bool held_out = false;
    std::shared_ptr<CriticPolicy> critic;
};

/* {
  "責務": "CriticPool: 過去世代（historical）と held-out のCriticを分けて選ぶ。同じ世代の自己同意を独立の証拠にしない",
  "処理": "討論用は held-out 以外かつ現世代より前の世代から決定的に選び、昇格評価用は held-out から選ぶ",
  "フィールド": { "snapshots_": "登録済みのCritic" }
} */
class CriticPool {
  public:
    /* {
      "責務": "add: Criticの snapshot を登録する",
      "引数": { "snapshot": "登録する snapshot（critic は非空）" },
      "副作用": "一覧に追加する",
      "エラー": "std::invalid_argument: id が空、critic が空、同じ id が既にある場合"
    } */
    void add(CriticSnapshot snapshot);

    /* {
      "責務": "pick_for_debate: 現世代より前の非 held-out の snapshot を seed で決定的に1つ選ぶ",
      "引数": { "current_generation": "現世代", "seed": "選択の seed" },
      "戻り値": "選んだ snapshot の identifier。候補が無ければ nullopt",
      "副作用": "なし"
    } */
    [[nodiscard]] std::optional<std::string> pick_for_debate(std::uint64_t current_generation,
                                                             std::uint64_t seed) const;

    /* {
      "責務": "pick_for_promotion: held-out の snapshot を seed で決定的に1つ選ぶ（昇格評価用）",
      "引数": { "seed": "選択の seed" },
      "戻り値": "選んだ snapshot の identifier。候補が無ければ nullopt",
      "副作用": "なし"
    } */
    [[nodiscard]] std::optional<std::string> pick_for_promotion(std::uint64_t seed) const;

    /* {
      "責務": "get: 識別子から snapshot の Critic を取り出す",
      "引数": { "id": "識別子" },
      "戻り値": "Critic の共有ポインタ。無ければ nullptr",
      "副作用": "なし"
    } */
    [[nodiscard]] std::shared_ptr<CriticPolicy> get(const std::string& id) const;

  private:
    std::vector<CriticSnapshot> snapshots_;
};

/* {
  "責務": "make_pure_reference_config: Pure/Reference（単一Critic・1回の討論）の既定設定を返す",
  "戻り値": "pure_worker_explainer_critic_v1 の設定（DebateMode::OneRound、ラウンド1）",
  "副作用": "なし",
  "エラー": "なし"
} */
DebateConfig make_pure_reference_config();

/* {
  "責務": "kPureReferenceName: Pure/Reference の識別子（登録と記録に使う）",
  "値": "pure_worker_explainer_critic_v1"
} */
inline constexpr std::string_view kPureReferenceName = "pure_worker_explainer_critic_v1";

/* {
  "責務": "trace_to_json: 討論の記録を #323 表示用の JSON 文字列にする",
  "引数": { "trace": "討論の記録" },
  "戻り値": "JSON 文字列（文字列の値は必要な文字を escape する）",
  "副作用": "なし",
  "エラー": "なし"
} */
std::string trace_to_json(const DebateTrace& trace);

} // namespace kadoka::wec
