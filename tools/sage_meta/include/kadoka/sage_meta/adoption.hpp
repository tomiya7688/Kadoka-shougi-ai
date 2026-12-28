#pragma once

#include "kadoka/sage_meta/lifecycle.hpp"

#include <map>
#include <string>
#include <vector>

namespace kadoka::sage_meta {

/* {"責務": {"TechniqueManifest": "受け入れる技術の出典・版・契約・適用範囲・依存・費用・失敗条件を宣言する（#443）"}, "フィールド": {"id": "技術 ID", "version": "版", "source": "出典", "contract": "入出力の契約", "scope": "適用範囲", "failure_conditions": "無効化する条件", "dependencies": "先に昇格が必要な技術 ID", "cost_ms": "1手の追加費用"}} */
struct TechniqueManifest {
    std::string id;
    std::string version;
    std::string source;
    std::string contract;
    std::string scope;
    std::string failure_conditions;
    std::vector<std::string> dependencies;
    double cost_ms = 0.0;
};

/* {"責務": {"AdoptionStage": "技術がいま受けている評価の段階。ready は昇格待ち"}} */
enum class AdoptionStage { shadow, single, interaction, independent, ready, promoted, disabled };

/* {"責務": {"StageEvidence": "1段階の評価結果"}, "フィールド": {"stage": "評価した段階", "evaluation_id": "評価の識別子（段階ごとに別の独立した評価）", "model_version": "評価時のモデル版", "samples": "局面または対局の数", "contribution": "限界寄与の信頼下限（shadow では使わない）"}} */
struct StageEvidence {
    AdoptionStage stage = AdoptionStage::shadow;
    std::string evaluation_id;
    std::string model_version;
    std::uint64_t samples = 0;
    double contribution = 0.0;
};

/* {"責務": {"Technique": "台帳の1件"}, "フィールド": {"manifest": "宣言", "stage": "段階", "history": "通過した評価", "reason": "無効化の理由"}} */
struct Technique {
    TechniqueManifest manifest;
    AdoptionStage stage = AdoptionStage::shadow;
    std::vector<StageEvidence> history;
    std::string reason;
};

/*
{"責務": {"TechniqueLedger": "shadow→単独追加→交互作用→独立対局→atomic 昇格の順を強制し、負の寄与を無効化する（#443）"},
 "フィールド": {"techniques_": "ID→台帳"}}
*/
class TechniqueLedger {
  public:
    /* {"責務": {"add": "技術を shadow 段階で登録する"}, "引数": {"manifest": "宣言"}, "エラー": {"std::invalid_argument": "必須項目の欠落・負の費用・自己依存・ID 重複"}} */
    void add(const TechniqueManifest& manifest);
    /* {"責務": {"find": "台帳を引く"}, "引数": {"id": "技術 ID"}, "戻り値": ["台帳"], "エラー": {"std::out_of_range": "未登録"}} */
    [[nodiscard]] const Technique& find(const std::string& id) const;
    /*
    {"責務": {"pass": "現在の段階の評価結果を記録して次の段階へ進める"},
     "処理": ["shadow は件数だけを確認する", "それ以降は限界寄与の信頼下限が正でなければ無効化する"],
     "引数": {"id": "技術 ID", "evidence": "評価結果"}, "戻り値": ["次の段階へ進めたら true。無効化したら false"],
     "エラー": {"std::invalid_argument": "段階の飛ばし・件数0・評価 ID が空か再利用", "std::out_of_range": "未登録"}}
    */
    bool pass(const std::string& id, const StageEvidence& evidence);
    /*
    {"責務": {"promote": "昇格待ちの技術群を Champion bundle と一括で昇格する"},
     "処理": ["全技術が ready で、依存が昇格済みか同じ一括に含まれることを確認する", "bundle の昇格に成功した時だけ全技術を promoted にする"],
     "引数": {"ids": "技術 ID", "bundle": "候補 bundle", "store": "Champion の保存先", "decision": "昇格ゲートの決定"},
     "戻り値": ["昇格したら true。条件不足なら何も変えず false"], "エラー": {"std::out_of_range": "未登録", "std::runtime_error": "保存の失敗"}}
    */
    bool promote(const std::vector<std::string>& ids, const Bundle& bundle, BundleStore& store,
                 const best::GateDecision& decision);
    /*
    {"責務": {"reevaluate": "モデル更新後の限界寄与で昇格済みの技術を再評価する"},
     "処理": ["寄与が正でない技術を無効化する", "無効化した技術に依存する技術も無効化する"],
     "引数": {"model_version": "再評価したモデル版", "results": "ablate の結果（part は技術 ID）"},
     "戻り値": ["無効化した技術 ID"], "エラー": {"std::invalid_argument": "版が空"}}
    */
    std::vector<std::string> reevaluate(const std::string& model_version, const std::vector<Ablation>& results);

  private:
    std::map<std::string, Technique> techniques_;
};

/* {"責務": {"EvaluationProfile": "比較の時間帯と資源の条件"}, "フィールド": {"name": "短・標準・長時間などの名前", "max_resource": "最大資源版なら true（公平比較の集計から除く）", "limits": "両者に与える制限", "games": "局数", "max_plies": "手数上限"}} */
struct EvaluationProfile {
    std::string name;
    bool max_resource = false;
    shogi::SearchLimits limits{};
    unsigned games = 2;
    unsigned max_plies = 320; // 仮の値（#443）
};

/* {"責務": {"Opponent": "比較相手（最強単一 expert・現 Champion・固定 portfolio など）"}, "フィールド": {"name": "名前", "engine": "借用する engine"}} */
struct Opponent {
    std::string name;
    shogi::Engine* engine = nullptr;
};

/* {"責務": {"ProfileResult": "条件と相手ごとの比較結果"}, "フィールド": {"profile": "条件名", "opponent": "相手名", "max_resource": "最大資源版か", "outcomes": "候補視点の結果", "score_rate": "勝ち1・引分け0.5の得点率", "stats": "安全と費用の計測"}} */
struct ProfileResult {
    std::string profile;
    std::string opponent;
    bool max_resource = false;
    std::vector<best::MatchOutcome> outcomes;
    double score_rate = 0.0;
    ComparisonStats stats;
};

/*
{"責務": {"compare_profiles": "全条件×全相手で先後交換の対局を行う"},
 "引数": {"candidate": "候補", "opponents": "比較相手", "profiles": "条件", "start_sfens": "開始局面（空なら平手）", "clock": "計測の時計"},
 "戻り値": ["条件順・相手順の結果"], "エラー": {"std::invalid_argument": "相手か条件が空・engine が null・局数が0か奇数"}}
*/
[[nodiscard]] std::vector<ProfileResult> compare_profiles(shogi::Engine& candidate,
                                                          const std::vector<Opponent>& opponents,
                                                          const std::vector<EvaluationProfile>& profiles,
                                                          const std::vector<std::string>& start_sfens = {},
                                                          const Clock& clock = {});

/* {"責務": {"worst_matchup": "公平比較の中で得点率が最も低い結果を返す"}, "引数": {"results": "compare_profiles の結果"}, "戻り値": ["公平比較が無ければ nullptr。results の要素を指す"]} */
[[nodiscard]] const ProfileResult* worst_matchup(const std::vector<ProfileResult>& results);

} // namespace kadoka::sage_meta
