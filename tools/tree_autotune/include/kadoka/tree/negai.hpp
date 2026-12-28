#pragma once
#include "kadoka/best/champion_gate.hpp"
#include "kadoka/model_registry/model_registry.hpp"
#include "kadoka/training/training_recipe.hpp"
#include "kadoka/tree/base_model.hpp"
#include "kadoka/tuning/auto_tuning.hpp"

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace kadoka::shogi::tree {

/* {"責務": {"kNegaiModelId": "願いの大樹の推奨 model_id"}} */
inline constexpr const char* kNegaiModelId = "kadoka.shogi.negai_no_taiju";

/*
{
  "責務": {"weights_from_recipe": "Recipe の出所重みを view の重みにする"},
  "引数": {"recipe": "Recipe"},
  "戻り値": ["重み。Recipe に無い imported_model は0"]
}
*/
[[nodiscard]] SourceWeights weights_from_recipe(const training::OfficialTrainingRecipe& recipe);

/*
{
  "責務": {"records_for_recipe": "共有 Dataset Pool の対局から Recipe が指定するデータセットだけを選ぶ"},
  "引数": {"pool": "対局", "recipe": "そのモデルの Recipe"},
  "戻り値": ["選んだ対局"]
}
*/
[[nodiscard]] std::vector<GameRecord> records_for_recipe(const std::vector<GameRecord>& pool,
                                                         const training::OfficialTrainingRecipe& recipe);

/* {"責務": {"PlayStats": "着手側の消費資源を数える"}} */
struct PlayStats {
    std::uint64_t moves{0};
    std::uint64_t nodes{0};
    std::size_t peak_nodes{0};
    double wall_ms{0.0};
};

/* {"責務": {"MoveChooser": "着手列と seed から手を選ぶ対局者。空文字は投了。他方式のAIもこの口で接続する"}} */
using MoveChooser = std::function<std::string(const Line&, std::uint64_t, PlayStats&)>;

/*
{
  "責務": {"tree_player": "蓄積木と探索設定から対局者を作る"},
  "引数": {"game": "規則", "model": "木・履歴・設定（複製して保持する）", "hooks": "接続口"},
  "戻り値": ["対局者。game は対局者より長く生存させる"]
}
*/
[[nodiscard]] MoveChooser tree_player(const TreeGame& game, const TreeTrainingBaseModel& model,
                                      const SearchHooks& hooks = {});

/* {"責務": {"Opponent": "評価相手。family は指標名に使う英数字と_"}} */
struct Opponent {
    std::string family{};
    MoveChooser chooser{};
};

/*
{
  "責務": {"EvaluationSuite": "固定の評価条件"},
  "フィールド": {"dataset_id": "評価用データセットID（学習には使えない）", "openings": "固定開始手順（各2局、先後反転）",
                 "unknown_openings": "木にない局面の開始手順", "others": "過去Champion・異方式の相手", "seed": "seed",
                 "max_plies": "引分にする手数", "min_games": "必要対局数", "min_rating_margin": "Elo差の信頼下限の最低値",
                 "max_family_regression": "相手別得点率の許容低下", "max_resource_ratio": "節数・メモリの許容増加率"}
}
*/
struct EvaluationSuite {
    std::string dataset_id{"negai_eval_v1"};
    std::vector<Line> openings{Line{}};
    std::vector<Line> unknown_openings{};
    std::vector<Opponent> others{};
    std::uint64_t seed{1};
    std::uint32_t max_plies{256};
    std::uint64_t min_games{40};        // 仮の値 #197
    double min_rating_margin{0.0};      // 仮の値 #197
    double max_family_regression{0.05}; // 仮の値 #197
    double max_resource_ratio{1.2};     // 仮の値 #197
};

/* {"責務": {"MatchTally": "候補視点の勝敗数"}} */
struct MatchTally {
    std::uint64_t wins{0};
    std::uint64_t losses{0};
    std::uint64_t draws{0};
};

/*
{
  "責務": {"play_match": "各開始手順を先後入れ替えて1局ずつ指す"},
  "引数": {"game": "規則", "first": "集計対象", "second": "相手", "openings": "開始手順", "seed": "seed",
           "max_plies": "引分手数", "stats": "first の資源"},
  "戻り値": ["first 視点の勝敗数"],
  "エラー": ["非合法手は std::invalid_argument"]
}
*/
[[nodiscard]] MatchTally play_match(const TreeGame& game, const MoveChooser& first, const MoveChooser& second,
                                    const std::vector<Line>& openings, std::uint64_t seed, std::uint32_t max_plies,
                                    PlayStats& stats);

/*
{
  "責務": {"elo_lower_bound": "得点率の95%信頼下限を Elo 差にする"},
  "引数": {"tally": "勝敗数"},
  "戻り値": ["Elo差の下限。対局0は負の大きな値"]
}
*/
[[nodiscard]] double elo_lower_bound(const MatchTally& tally);

/* {"責務": {"Evaluation": "昇格判定の根拠一式"}} */
struct Evaluation {
    std::string dataset_id{};
    MatchTally versus_champion{};
    best::GateDecision decision{};
};

/*
{
  "責務": {"evaluate_candidate": "固定評価セットで候補と現Championを比べ、昇格ゲートへ通す"},
  "処理": ["現Championとの先後ペア", "相手別と未知局面の得点率を同条件で比べる", "Elo信頼下限・節数・メモリを判定する",
           "評価データが学習データに混ざっていれば拒否する"],
  "引数": {"game": "規則", "champion": "現Champion", "candidate": "候補", "suite": "評価条件",
           "recipe": "学習Recipe", "hooks": "接続口"},
  "戻り値": ["判定"],
  "エラー": ["分離違反・不正な条件は std::invalid_argument"]
}
*/
[[nodiscard]] Evaluation evaluate_candidate(const TreeGame& game, const TreeTrainingBaseModel& champion,
                                            const TreeTrainingBaseModel& candidate, const EvaluationSuite& suite,
                                            const training::OfficialTrainingRecipe& recipe,
                                            const SearchHooks& hooks = {});

/* {"責務": {"Trial": "1試行の候補値と目的値"}} */
struct Trial {
    tuning::CandidateConfig candidate{};
    double objective{0.0};
};

/* {"責務": {"TuningState": "optimizer・seed・探索空間・試行履歴（tuning_state.json）"}} */
struct TuningState {
    std::string optimizer{};
    std::uint64_t seed{0};
    std::uint64_t generation{0};
    tuning::ParameterSpace space{};
    std::vector<Trial> trials{};
};

/*
{
  "責務": {"apply_candidate": "候補値を探索設定へ反映する"},
  "引数": {"base": "元の設定", "candidate": "候補値。名前は exploration・simulations・expansion_threshold・value_mix・resign_threshold・sample_plies・weight_<出所>"},
  "戻り値": ["新しい設定"],
  "エラー": ["未知の名前・範囲外は std::invalid_argument"]
}
*/
[[nodiscard]] SearchConfig apply_candidate(const SearchConfig& base, const tuning::CandidateConfig& candidate);

/*
{
  "責務": {"autotune": "探索設定チューニングフェーズを行う。木の内容は変えない"},
  "処理": ["optimizer で候補を作る", "各候補を元の設定と先後ペアで対局させ得点率を目的値にする", "同点は先の候補"],
  "引数": {"game": "規則", "base": "元モデル", "optimizer": "戦略", "optimizer_name": "戦略名", "state": "space・seed・generation を指定し、履歴を受け取る",
           "count": "試行数", "openings": "調整用の開始手順（評価用と分ける）", "hooks": "接続口"},
  "戻り値": ["最良設定の候補モデル。試行がなければ元モデル"]
}
*/
[[nodiscard]] TreeTrainingBaseModel autotune(const TreeGame& game, const TreeTrainingBaseModel& base,
                                             const tuning::TuningStrategy& optimizer, const std::string& optimizer_name,
                                             TuningState& state, std::size_t count, const std::vector<Line>& openings,
                                             const SearchHooks& hooks = {});

/* {"責務": {"NegaiPackage": "願いの大樹の配布物一式"}} */
struct NegaiPackage {
    std::string model_version{"1"};
    TreeTrainingBaseModel model{};
    TuningState tuning{};
    training::OfficialTrainingRecipe recipe{};
    std::string evaluation_json{};
};

/* {"責務": {"evaluation_to_json": "判定を evaluation.json にする"}, "引数": {"evaluation": "判定"}, "戻り値": ["JSON"]} */
[[nodiscard]] std::string evaluation_to_json(const Evaluation& evaluation);

/*
{
  "責務": {"write_package": "候補パッケージを書く"},
  "処理": ["一時ディレクトリへ全ファイルと各hash入り metadata.json を書いて改名する"],
  "引数": {"directory": "存在しない出力先", "package": "内容"},
  "エラー": ["既存の出力先・不正な内容は例外"]
}
*/
void write_package(const std::filesystem::path& directory, const NegaiPackage& package);

/* {"責務": {"load_package": "hashを照合して読み込む"}, "引数": {"directory": "場所"}, "戻り値": ["内容"], "エラー": ["欠落・改変は例外"]} */
[[nodiscard]] NegaiPackage load_package(const std::filesystem::path& directory);

/*
{
  "責務": {"promote_package": "判定が promote の候補だけを Champion の場所へ移す"},
  "引数": {"candidate": "候補", "champion": "Championの場所", "decision": "判定"},
  "戻り値": ["昇格したらtrue。旧Championは <champion>.prev-<番号> に残す"],
  "エラー": ["候補の破損は例外。移動に失敗したら旧Championを戻す"]
}
*/
bool promote_package(const std::filesystem::path& candidate, const std::filesystem::path& champion,
                     const best::GateDecision& decision);

/*
{
  "責務": {"register_package": "パッケージを Model Registry へ登録する"},
  "引数": {"registry": "登録先", "directory": "パッケージ", "license": "ライセンス", "source_kind": "bundled 等"},
  "戻り値": ["登録した manifest"],
  "エラー": ["破損・登録済みは例外"]
}
*/
model_registry::ModelManifest register_package(model_registry::LocalModelRegistry& registry,
                                               const std::filesystem::path& directory, const std::string& license,
                                               const std::string& source_kind = "bundled");

} /* namespace kadoka::shogi::tree */
