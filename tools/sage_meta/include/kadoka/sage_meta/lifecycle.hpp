#pragma once

#include "kadoka/best/champion_gate.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/preset_catalog/preset_catalog.hpp"
#include "kadoka/sage_meta/engine.hpp"
#include "kadoka/training_sample/training_sample.hpp"

#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::sage_meta {

/* {"責務": {"Adoption": "受入候補の判定"}} */
enum class Adoption { adopted, hold, rejected };

/* {"責務": {"RegistryEntry": "公式AI・preset の受入判定と理由"}, "フィールド": {"id": "#番号 または preset:ID", "route": "A(実戦expert)/B(部品)/C(データ)/-", "decision": "判定", "reason": "理由"}} */
struct RegistryEntry {
    std::string id;
    std::string route;
    Adoption decision = Adoption::hold;
    std::string reason;
    std::string title;
};

/*
{"責務": {"parse_adoption_registry": "タブ区切りの registry を読む"},
 "引数": {"text": "id, route, decision, reason, title の行（#で始まりタブを含まない行は注釈）"},
 "戻り値": ["登録順の一覧"], "エラー": {"std::invalid_argument": "列不足・未知の判定・空の理由・ID 重複"}}
*/
[[nodiscard]] std::vector<RegistryEntry> parse_adoption_registry(std::string_view text);

/* {"責務": {"add_preset_candidates": "preset catalog (#302) の preset を未評価の受入候補として加える"}, "引数": {"entries": "追記先", "presets": "catalog"}, "副作用": ["未登録の preset を hold で追加する"]} */
void add_preset_candidates(std::vector<RegistryEntry>& entries, const shogi::preset_catalog::PresetCatalog& presets);

/* {"責務": {"LabelKind": "学習ラベルの種類を混ぜないための区別"}} */
enum class LabelKind { observed_move, teacher_search, game_result, proof };

/* {"責務": {"DataUse": "データの使い方"}} */
enum class DataUse { positive, hard_negative, relabel, sidecar };

/* {"責務": {"DataRecord": "受入判定に使うデータの出所"}, "フィールド": {"source": "出所", "label": "ラベル種", "legal": "合法な着手か", "win_objective": "勝利を目的とする教師か", "weak": "弱い AI か", "game_id・family・teacher_generation": "holdout 隔離の鍵"}} */
struct DataRecord {
    std::string source;
    LabelKind label = LabelKind::observed_move;
    bool legal = true;
    bool win_objective = true;
    bool weak = false;
    std::string game_id;
    std::string family;
    std::uint32_t teacher_generation = 0;
};

/* {"責務": {"data_use": "違法は sidecar、勝利目的でない・弱い AI は hard negative か再ラベル、証明と教師探索は正例にする"}, "引数": {"record": "データ"}, "戻り値": ["使い方"]} */
[[nodiscard]] DataUse data_use(const DataRecord& record);

/* {"責務": {"is_holdout": "系列・対局・教師世代の単位で holdout を決定的に隔離する"}, "引数": {"record": "データ", "percent": "holdout の割合 0〜100"}, "戻り値": ["holdout なら true"]} */
[[nodiscard]] bool is_holdout(const DataRecord& record, unsigned percent);

/*
{"責務": {"distill_sample": "統合結果を教師蒸留用の学習 sample にする（実戦で全 expert を起動しない能力の教師）"},
 "引数": {"position": "局面", "report": "意思決定の記録", "bundle_id": "bundle", "version": "版"},
 "戻り値": ["training_sample v1（result は未確定の 0）"], "エラー": {"std::invalid_argument": "確定手が無い"}}
*/
[[nodiscard]] training_sample::TrainingSample distill_sample(const shogi::Position& position, const Report& report,
                                                             const std::string& bundle_id, const std::string& version);

/*
{"責務": {"Bundle": "対局中に固定する部品の版の組"},
 "フィールド": {"versions": "policy・value・nnue・handcrafted・calibration・router・search・opening の版"}}
*/
struct Bundle {
    std::map<std::string, std::string> versions;
};

/* {"責務": {"bundle_id": "版の組から安定した ID を作る"}, "引数": {"bundle": "bundle"}, "戻り値": ["sha256 ID"], "エラー": {"std::invalid_argument": "8部品の版が揃わない"}} */
[[nodiscard]] std::string bundle_id(const Bundle& bundle);

/*
{"責務": {"BundleStore": "Champion bundle を atomic に昇格・rollback する"},
 "フィールド": {"directory_": "保存先。history ファイル1つを rename で置き換える"}}
*/
class BundleStore {
  public:
    /* {"責務": {"BundleStore": "保存先を受け取る"}, "引数": {"directory": "ディレクトリ"}} */
    explicit BundleStore(std::filesystem::path directory);
    /* {"責務": {"champion": "現 Champion の ID"}, "戻り値": ["無ければ空"]} */
    [[nodiscard]] std::string champion() const;
    /*
    {"責務": {"promote": "昇格ゲートが promote の時だけ Champion を入れ替える"},
     "引数": {"bundle": "候補", "decision": "evaluate_champion_gate の決定（candidate の version が bundle ID）"},
     "戻り値": ["入れ替えたら true"], "エラー": {"std::runtime_error": "保存の失敗"}}
    */
    bool promote(const Bundle& bundle, const best::GateDecision& decision);
    /* {"責務": {"rollback": "直前の Champion に戻す"}, "戻り値": ["戻す先があれば true"]} */
    bool rollback();

  private:
    /* {"責務": {"history": "昇格順の ID を読む"}, "戻り値": ["ID の列"]} */
    [[nodiscard]] std::vector<std::string> history() const;
    /* {"責務": {"write": "一時ファイルに書いて rename する"}, "引数": {"ids": "ID の列"}} */
    void write(const std::vector<std::string>& ids) const;
    std::filesystem::path directory_;
};

/*
{"責務": {"play_comparison": "Core の合法手・終局・千日手で先後を交換して対局し、候補視点の結果を返す"},
 "引数": {"candidate": "候補", "baseline": "比較相手（最強単一 expert など）", "games": "局数", "max_plies": "手数上限（超過は引分け）",
   "limits": "両者共通の制限", "start_sfens": "開始局面（空なら平手）"},
 "戻り値": ["tally_match_results に渡す結果。違法手は指した側の負け"]}
*/
[[nodiscard]] std::vector<best::MatchOutcome> play_comparison(shogi::Engine& candidate, shogi::Engine& baseline,
                                                              unsigned games, unsigned max_plies,
                                                              const shogi::SearchLimits& limits,
                                                              const std::vector<std::string>& start_sfens = {});

/* {"責務": {"league_participant": "Champion bundle をリーグの競技個体にする"}, "引数": {"bundle": "bundle"}, "戻り値": ["ID 付きの Participant"]} */
[[nodiscard]] best::Participant league_participant(const Bundle& bundle);

} // namespace kadoka::sage_meta
