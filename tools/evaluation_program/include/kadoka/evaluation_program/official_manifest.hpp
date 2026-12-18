#pragma once

/*
{
  "責務": {},
  "補足": ["#319 公式AI manifest と登録入力。League 本体（#302）と PARTICIPANT_REGISTRY_V1 の受け口は未接続", "公式 AI「不気味な種」の実行記録から、manifest（JSON 形式のテキスト）と競技個体 Registry の入力を作る。AI Pool / League への登録は行わない", "optimizer.hpp（探索の結果）", "match_fitness.hpp（開始局面と対局条件）", "kadoka_shogi_best_manifest（participant_registry の ID と検査）"]
}
*/

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/evaluation_program/match_fitness.hpp"
#include "kadoka/evaluation_program/optimizer.hpp"
#include "kadoka/evaluation_program/reference_fit.hpp"

#include <string>
#include <vector>

namespace kadoka::evaluation_program {

/*
{
  "責務": {"OfficialRun": "公式 AI の1回の実行記録（設定・開始局面・結果・保留検査）"},
  "フィールド": {"config": "探索の設定", "settings": "対局の条件", "train_openings": "学習用の開始局面", "heldout_openings": "保留用の開始局面", "policy": "過適合の閾値（探索の前に決めた値）", "reference_train": "参照式の学習側の得点", "reference_heldout": "参照式の保留側の得点", "result": "探索の結果", "heldout": "保留検査の結果"}
}
*/
struct OfficialRun {
    SearchConfig config;
    MatchSettings settings;
    std::vector<std::string> train_openings;
    std::vector<std::string> heldout_openings;
    AntiOverfitPolicy policy;
    std::vector<int> reference_coefficients; // #319 参照の駒種別の係数（学習局面で決めた値）
    std::vector<std::string> fit_openings; // #319 参照の係数を決める局面（学習・保留のどちらとも重ならない）
    ScoreSummary champion_train;   // #319 計測: champion の学習局面での得点（平均・標準誤差）
    ScoreSummary champion_heldout; // #319 計測: champion の保留局面での得点
    ScoreSummary reference_heldout_summary; // #319 計測: 参照の保留局面での得点
    double reference_train = 0.0;
    double reference_heldout = 0.0;
    SearchResult result;           // 探索1（seed 1）の結果
    SearchResult second_result;    // 探索2（seed 2）の結果。改善の候補を増やすために使う
    std::uint64_t second_seed = 2; // 探索2の乱数の種
    std::vector<std::string> validation_openings; // 候補を選ぶための検証局面（学習・保留・係数と重ならない）
    std::size_t candidate_count = 0;  // 候補の数（hash で重複を除いた後）
    Individual selected;              // 検証局面で選んだ個体（公式の個体）
    double selected_validation = 0.0; // 選んだ個体の検証局面での平均得点
    HeldoutCheck heldout;             // 選んだ個体の保留検査（公式の判定）
    HeldoutCheck first_heldout;       // 探索1の champion の保留検査（記録用）
};

/*
{
  "責務": {"build_manifest_json": "実行記録を manifest（JSON 形式のテキスト）にする"},
  "処理": ["式の正準テキストと hash と版を書く", "探索・対局・閾値・保留検査の結果を書く", "League の状態（未登録と依存番号）と個体の登録入力を書く"],
  "引数": {"run": "実行記録", "library": "特徴量の表"},
  "戻り値": {"json": "JSON 形式の文字列（末尾に改行つき）"},
  "副作用": {},
  "エラー": {},
  "補足": ["個体の登録入力が検査に通らなければ std::invalid_argument"]
}
*/
[[nodiscard]] std::string build_manifest_json(const OfficialRun& run, const FeatureLibrary& library);

/*
{
  "責務": {"build_registry_text": "公式 AI を競技個体 Registry に登録した結果を、保存形式のテキストにする"},
  "処理": ["個体の設定 hash と ID を作る", "validate_participant で検査する", "Registry に登録して保存形式にする"],
  "引数": {"run": "実行記録", "library": "特徴量の表"},
  "戻り値": {"text": "kadoka.participant_registry.v1 のテキスト"},
  "副作用": {},
  "エラー": {},
  "補足": ["検査に通らない個体は std::invalid_argument"]
}
*/
[[nodiscard]] std::string build_registry_text(const OfficialRun& run, const FeatureLibrary& library);

} // namespace kadoka::evaluation_program
