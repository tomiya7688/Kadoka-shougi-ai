#pragma once

/*
{
  "責務": "どこか物憂げな少女（#418）の仮説スキーマ・仮説集合・改訂系譜・反証予算配分・仮説負債を提供する",
  "依存": "標準ライブラリのみ。盤面・探索・Engine には依存しない"
}
*/

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::melancholy {

/*
{
  "責務": { "HypothesisType": "仮説（#418）の種類（戦略・戦術・相手意図・因果・比較）を表す" },
  "値": {
    "Strategic": "戦略的な優劣の原因についての仮説（#418）",
    "Tactical": "戦術的な駒・マス・脅威についての仮説（#418）",
    "OpponentIntent": "相手の意図についての仮説（#418）（相手の実着手は意図の真実ではなく証拠の一つ）",
    "Causal": "優勢の原因と条件についての仮説（#418）",
    "Comparative": "競合する計画同士の比較についての仮説（#418）"
  }
}
*/
enum class HypothesisType : std::uint8_t {
    Strategic,
    Tactical,
    OpponentIntent,
    Causal,
    Comparative,
};

/*
{
  "責務": { "HypothesisStatus": "仮説（#418）の状態を表す。確定は使わず、十分支持されても Supported に留める" },
  "値": {
    "Proposed": "生成直後で、まだ検証されていない",
    "Active": "検証中",
    "Supported": "予測が支持されている（確定ではない）",
    "Weakened": "反証的な証拠が蓄積している",
    "Falsified": "予測が外れ、反証された。系譜のため削除せず保持する",
    "Revised": "反証後に条件を狭めた後継仮説（#418）へ置き換えられた",
    "Dormant": "今は関係が薄く、検証を止めている"
  }
}
*/
enum class HypothesisStatus : std::uint8_t {
    Proposed,
    Active,
    Supported,
    Weakened,
    Falsified,
    Revised,
    Dormant,
};

/*
{
  "責務": { "Prediction": "仮説（#418）が真なら観測されるべき事象と、それを検査する手段を表す" },
  "フィールド": {
    "id": "仮説（#418）内で一意な予測の識別子",
    "observation": "仮説（#418）が真なら現れるべき観測。空は不可",
    "test": "検査に使う探索・反実仮想（#418）の説明（自由記述）",
    "tested": "検査が行われたか",
    "failed": "検査が外れて反例になったか。failed は tested を前提とする"
  }
}
*/
struct Prediction {
    std::string id;
    std::string observation;
    std::string test;
    bool tested = false;
    bool failed = false;
};

/*
{
  "責務": { "Hypothesis": "1つの仮説（#418）の記録（主張・範囲・予測・反証条件・状態・系譜）を保持する" },
  "フィールド": {
    "id": "仮説（#418）集合が採番する識別子。add または revise で設定される",
    "type": "仮説（#418）の種類",
    "claim": "主張の文。空は不可",
    "scope": "適用範囲（この局面条件など）。空は不可。別局面への無条件転用を防ぐ",
    "predictions": "予測の列。1つ以上必須（検証不能な雰囲気仮説（#418）を防ぐ）",
    "falsifiers": "反証条件の列。1つ以上必須（反証不能な主張を防ぐ）",
    "status": "仮説（#418）の状態",
    "parent": "改訂元の識別子。改訂でなければ空",
    "revision_generation": "改訂の世代。初期は0",
    "created_at_ply": "生成時の手数",
    "prior": "事前の信念。(0,1) の開区間",
    "confidence": "現在の信念。(0,1) の開区間。厳密な事後確率と呼ばない"
  },
  "補足": ["prior と confidence の既定値は 0.5。二値の中央の中立値で、根拠は無い（仮の値。#418 の実測後に決める）"]
}
*/
struct Hypothesis {
    std::uint32_t id = 0;
    HypothesisType type = HypothesisType::Strategic;
    std::string claim;
    std::string scope;
    std::vector<Prediction> predictions;
    std::vector<std::string> falsifiers;
    HypothesisStatus status = HypothesisStatus::Proposed;
    std::optional<std::uint32_t> parent;
    std::uint32_t revision_generation = 0;
    std::uint32_t created_at_ply = 0;
    double prior = 0.5;
    double confidence = 0.5;
};

/*
{
  "責務": { "ValidationError": "仮説（#418）スキーマの検査で見つかった不備を表す" },
  "値": {
    "None": "不備なし",
    "EmptyClaim": "主張が空",
    "EmptyScope": "適用範囲が空",
    "NoPrediction": "予測が1つも無い",
    "EmptyObservation": "予測の観測文が空",
    "NoFalsifier": "反証条件が1つも無い",
    "ProbabilityOutOfRange": "prior または confidence が (0,1) の開区間に無い"
  }
}
*/
enum class ValidationError : std::uint8_t {
    None,
    EmptyClaim,
    EmptyScope,
    NoPrediction,
    EmptyObservation,
    NoFalsifier,
    ProbabilityOutOfRange,
};

/*
{
  "責務": { "validate": "仮説（#418）が予測・反証条件・主張などの必須項目を満たすかを検査する" },
  "引数": { "h": "検査する仮説（#418）" },
  "処理": [
    "主張と適用範囲が空でないかを見る",
    "予測が1つ以上あり、各予測の観測文が空でないかを見る",
    "反証条件が1つ以上あるかを見る",
    "prior と confidence が (0,1) にあるかを見る"
  ],
  "戻り値": { "error": "最初に見つかった不備。不備が無ければ None" }
}
*/
ValidationError validate(const Hypothesis& h);

/*
{
  "責務": { "is_live": "状態が検証中の扱いで仮説（#418）集合の容量に数えられるかを返す" },
  "引数": { "status": "判定する状態" },
  "戻り値": { "live": "Proposed・Active・Supported・Weakened・Dormant なら true。Falsified と Revised は false" }
}
*/
bool is_live(HypothesisStatus status);

/*
{
  "責務": { "AddResult": "仮説（#418）の追加・改訂の結果を表す" },
  "値": {
    "Added": "追加または改訂で新しい仮説（#418）が入った",
    "Invalid": "スキーマ不備、または不正な状態・親の指定",
    "DuplicateActive": "同じ種類・主張・範囲の生存仮説（#418）が既にある",
    "RefusedFalsified": "反証済みの主張を再提案した（HypothesisAmnesia の防止）",
    "BudgetFull": "生存仮説（#418）が容量に達している"
  }
}
*/
enum class AddResult : std::uint8_t {
    Added,
    Invalid,
    DuplicateActive,
    RefusedFalsified,
    BudgetFull,
};

/*
{
  "責務": { "AddOutcome": "追加・改訂の結果と、結果に対応する仮説（#418）の識別子を保持する" },
  "フィールド": {
    "result": "追加・改訂の結果",
    "id": "Added の時は新しい識別子。DuplicateActive と RefusedFalsified では既存の識別子。それ以外は 0"
  }
}
*/
struct AddOutcome {
    AddResult result = AddResult::Invalid;
    std::uint32_t id = 0;
};

/*
{
  "責務": { "HypothesisSet": "生存仮説（#418）の数を上限 K で抑え、反証済みの記録を系譜として保持する仮説集合" },
  "処理": [
    "追加時にスキーマ・重複・反証済み・容量を検査する",
    "反証された仮説（#418）と改訂元は削除せず保持する（Negative evidence is first-class）"
  ],
  "補足": [
    "容量の既定は16（#418 の v0 例は 8 から 32。その中央寄りの初期値で、実測後に調整する）",
    "重複判定は種類・主張・範囲の完全一致だけで、類似判定（cluster）は行わない"
  ]
}
*/
class HypothesisSet {
  public:
    /*
    {
      "責務": { "HypothesisSet": "容量を指定して空の仮説（#418）集合を作る" },
      "引数": { "capacity": "生存仮説（#418）の上限 K。1以上 kMaxCapacity 以下" },
      "エラー": { "std::invalid_argument": "capacity が 0 または kMaxCapacity を超える" }
    }
    */
    explicit HypothesisSet(std::size_t capacity = 16);

    static constexpr std::size_t kMaxCapacity = 32;

    /*
    {
      "責務": { "add": "仮説（#418）を検査して集合へ追加し、採番した識別子を返す" },
      "処理": [
        "validate で必須項目を検査する。不備があれば Invalid",
        "状態が生存状態でなければ Invalid",
        "同じ種類・主張・範囲の反証済みがあれば RefusedFalsified",
        "同じ種類・主張・範囲の生存仮説（#418）があれば DuplicateActive",
        "生存仮説（#418）数が容量に達していれば BudgetFull",
        "上記を通ったら識別子を採番して追加する"
      ],
      "引数": { "h": "追加する仮説（#418）。id と parent は呼び出し側の値を無視する" },
      "戻り値": { "outcome": "結果と識別子" },
      "副作用": ["集合の内容と採番カウンタを変える"]
    }
    */
    AddOutcome add(Hypothesis h);

    /*
    {
      "責務": { "revise": "反証された、または生存する仮説（#418）の条件を狭めた後継仮説を追加する（H から H' へ）" },
      "処理": [
        "親が存在し、Revised でないことを確かめる",
        "narrowed を validate で検査する",
        "親が生存していれば、親が抜けた後の容量を検査する",
        "親を Revised にし、子を親の世代+1・Active で追加する"
      ],
      "引数": {
        "parent_id": "改訂元の識別子",
        "narrowed": "条件を狭めた後継の内容（type・claim・scope・予測・反証条件など）"
      },
      "戻り値": { "outcome": "Added なら子の識別子。失敗時は理由" },
      "副作用": ["親の状態を Revised に変え、子を追加する"]
    }
    */
    AddOutcome revise(std::uint32_t parent_id, Hypothesis narrowed);

    /*
    {
      "責務": { "mark_prediction_tested": "予測を検査済みにする（結果の成否は問わない）" },
      "引数": { "id": "仮説（#418）の識別子", "prediction_id": "予測の識別子" },
      "戻り値": { "ok": "仮説（#418）と予測が見つかれば true" },
      "副作用": ["予測の tested を true にする"]
    }
    */
    bool mark_prediction_tested(std::uint32_t id, const std::string& prediction_id);

    /*
    {
      "責務": { "mark_falsified": "予測が外れた反例として仮説（#418）を反証済みにする。仮説は削除しない" },
      "処理": ["予測を tested かつ failed にし、仮説（#418）の状態を Falsified にする"],
      "引数": { "id": "仮説（#418）の識別子", "prediction_id": "反例になった予測の識別子" },
      "戻り値": { "ok": "仮説（#418）と予測が見つかり、未反証だった時に true" },
      "副作用": ["予測と仮説（#418）の状態を変える"]
    }
    */
    bool mark_falsified(std::uint32_t id, const std::string& prediction_id);

    /*
    {
      "責務": { "set_status": "生存状態の間で状態を変える。反証・改訂への変更は受け付けない" },
      "引数": { "id": "仮説（#418）の識別子", "status": "新しい状態（Falsified と Revised は不可）" },
      "戻り値": { "ok": "変更できた時に true" },
      "副作用": ["仮説（#418）の状態を変える"]
    }
    */
    bool set_status(std::uint32_t id, HypothesisStatus status);

    /*
    {
      "責務": { "set_confidence": "仮説（#418）の現在の信念を更新する" },
      "引数": { "id": "仮説（#418）の識別子", "confidence": "(0,1) の開区間の新しい信念" },
      "戻り値": { "ok": "仮説（#418）が見つかった時に true" },
      "エラー": { "std::invalid_argument": "confidence が (0,1) の開区間に無い" },
      "副作用": ["仮説（#418）の confidence を変える"]
    }
    */
    bool set_confidence(std::uint32_t id, double confidence);

    /*
    {
      "責務": { "find": "識別子で仮説（#418）を探す" },
      "引数": { "id": "探す仮説（#418）の識別子" },
      "戻り値": { "hypothesis": "見つかった仮説（#418）へのポインタ。無ければ nullptr" }
    }
    */
    const Hypothesis* find(std::uint32_t id) const;

    /*
    {
      "責務": { "entries": "追加された順の全仮説（#418）（反証済み・改訂済みを含む）を読み取り専用で返す" },
      "戻り値": { "entries": "仮説（#418）の列への参照" }
    }
    */
    const std::vector<Hypothesis>& entries() const;

    /*
    {
      "責務": { "live_count": "容量に数えられる生存仮説（#418）の数を返す" },
      "戻り値": { "count": "is_live が true の仮説（#418）の数" }
    }
    */
    std::size_t live_count() const;

    /*
    {
      "責務": { "capacity": "生存仮説（#418）の上限 K を返す" },
      "戻り値": { "capacity": "容量" }
    }
    */
    std::size_t capacity() const;

  private:
    std::size_t capacity_;
    std::uint32_t next_id_ = 1;
    std::vector<Hypothesis> entries_;
};

/*
{
  "責務": { "FalsificationConfig": "反証予算の配分の設定を保持する" },
  "フィールド": {
    "leader_weight": "最有力仮説（#418）の重み。他の生存仮説は1。1以上"
  },
  "補足": ["既定の2は初期値の設定。実測後に調整する（#418 の自動 tuning 対象）"]
}
*/
struct FalsificationConfig {
    double leader_weight = 2.0;
};

/*
{
  "責務": { "FalsificationQuota": "1仮説（#418）に割り当てた反証検査の数を表す" },
  "フィールド": {
    "hypothesis_id": "仮説（#418）の識別子",
    "tests": "割り当てた反証検査の数"
  }
}
*/
struct FalsificationQuota {
    std::uint32_t hypothesis_id = 0;
    std::size_t tests = 0;
};

/*
{
  "責務": { "allocate_falsification_budget": "総検査数を生存仮説（#418）へ配分する。最有力仮説（信念が最大）に重みを多く与え、確証の偏りを抑える" },
  "処理": [
    "生存仮説（#418）の中で信念が最大のものを最有力とする。同点は先に追加された方",
    "重みは最有力だけ leader_weight、他は1",
    "最大剰余法で整数の検査数に割り当てる。同じ剰余は先の仮説（#418）を優先する",
    "生存仮説（#418）が無ければ空を返す"
  ],
  "引数": {
    "set": "仮説（#418）集合",
    "total_tests": "配分する検査数の総数",
    "config": "配分の設定"
  },
  "戻り値": { "quotas": "生存仮説（#418）の順に並んだ割り当て。合計は total_tests に一致する" },
  "エラー": { "std::invalid_argument": "leader_weight が 1 未満" }
}
*/
std::vector<FalsificationQuota> allocate_falsification_budget(const HypothesisSet& set, std::size_t total_tests,
                                                              const FalsificationConfig& config);

/*
{
  "責務": { "hypothesis_debt": "検査されていない予測を持つ生存仮説（#418）の数（HypothesisDebt の件数）を返す" },
  "引数": { "set": "仮説（#418）集合" },
  "戻り値": { "debt": "is_live が true で、未検査の予測が1つ以上ある仮説（#418）の数" },
  "補足": ["関連度による失効（expire）は局面情報を要するため未実装。Issue #418 の未実装部分"]
}
*/
std::size_t hypothesis_debt(const HypothesisSet& set);

} /* namespace kadoka::melancholy */
