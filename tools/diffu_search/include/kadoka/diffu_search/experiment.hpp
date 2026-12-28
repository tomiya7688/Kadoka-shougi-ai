#pragma once

#include "kadoka/best/champion_gate.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/diffu_search/engine.hpp"

namespace kadoka::diffu_search {

/*
{ "責務": { "AblationRow": "1条件の評価値" },
  "フィールド": { "horizon・steps・correction・future・one_step": "条件", "positions": "評価局面数", "accuracy": "棋譜の手との一致率", "replay_legality": "生成未来の合法prefix長 / H の平均", "state_consistency": "状態tokenの一致率（照合が無い時は1）", "mean_forward_passes": "1局面あたりのモデル呼出し数", "p95_latency_ms": "着手時間の95パーセンタイル" } }
*/
struct AblationRow {
    int horizon{1};
    int steps{1};
    Correction correction{Correction::none};
    FutureInfo future{FutureInfo::normal};
    bool one_step{false};
    std::size_t positions{0};
    double accuracy{0.0};
    double replay_legality{0.0};
    double state_consistency{1.0};
    double mean_forward_passes{0.0};
    double p95_latency_ms{0.0};
};

/*
{ "責務": { "evaluate": "棋譜の各局面で推論し、指標を集計する" }, "処理": ["開始局面から履歴を積みながら推論する"],
  "引数": { "model": "モデル", "config": "推論条件", "records": "評価棋譜（holdout を想定）" },
  "戻り値": { "row": "集計" }, "エラー": { "std::invalid_argument": "合法でない手がある" } }
*/
[[nodiscard]] AblationRow evaluate(const Denoiser& model, const InferenceConfig& config,
                                   const std::vector<GameRecord>& records);

/*
{ "責務": { "run_ablation": "denoise回数・整合性補正・未来情報の全組合せを評価する。horizon はモデルごとに渡して比べる" },
  "処理": ["モデル順、回数順、補正順、未来情報順に evaluate する"],
  "引数": { "models": "horizon などが異なるモデル", "steps": "denoise回数の候補", "base": "本数と種", "records": "評価棋譜" },
  "戻り値": { "rows": "条件ごとの結果" } }
*/
[[nodiscard]] std::vector<AblationRow> run_ablation(const std::vector<Denoiser>& models, const std::vector<int>& steps,
                                                    const InferenceConfig& base,
                                                    const std::vector<GameRecord>& records);

/*
{ "責務": { "play_game": "2つのエンジンを Core の裁定で対局させ、実対局の棋譜を作る" },
  "処理": ["終局か最大手数まで指す", "最大手数は引分とする"],
  "引数": { "black・white": "先手・後手", "id": "対局ID", "sfen": "開始局面", "max_plies": "最大手数", "limits": "1手の制限" },
  "戻り値": { "record": "出典 self_play・実対局の棋譜" }, "エラー": { "std::runtime_error": "エンジンが合法でない手を返した" } }
*/
[[nodiscard]] GameRecord play_game(DiffuSearchEngine& black, DiffuSearchEngine& white, const std::string& id,
                                   const std::string& sfen, int max_plies, const shogi::SearchLimits& limits);

/*
{ "責務": { "self_play": "自己対局の追加学習に使う棋譜を作る" }, "処理": ["対局ごとに種を変えて play_game する"],
  "引数": { "model": "モデル", "config": "推論設定", "games": "対局数", "sfen": "開始局面", "max_plies": "最大手数" },
  "戻り値": { "records": "棋譜" } }
*/
[[nodiscard]] std::vector<GameRecord> self_play(const Denoiser& model, InferenceConfig config, int games,
                                                const std::string& sfen, int max_plies);

/*
{ "責務": { "champion_match": "候補と現 Champion を先後交互に対局させ、昇格ゲートへ掛ける" },
  "処理": ["偶数番目は候補が先手", "両者の集計を作り evaluate_champion_gate を呼ぶ"],
  "引数": { "champion・candidate": "モデル", "config": "推論設定", "games": "対局数", "sfen": "開始局面", "max_plies": "最大手数", "thresholds": "昇格条件" },
  "戻り値": { "evaluation": "ゲートの判定" } }
*/
[[nodiscard]] best::GateEvaluation champion_match(const Denoiser& champion, const Denoiser& candidate,
                                                  InferenceConfig config, int games, const std::string& sfen,
                                                  int max_plies, const best::GateThresholds& thresholds);

/*
{ "責務": { "model_hash": "重みと設定の hash を返す" }, "処理": ["保存形式の文字列を設定 map の hash にする"],
  "引数": { "model": "モデル" }, "戻り値": { "hash": "sha256:..." } }
*/
[[nodiscard]] std::string model_hash(const Denoiser& model);

/*
{ "責務": { "register_participant": "競技個体 Registry へ登録する（公式の名簿・対局編成への接続は行わない）" },
  "処理": ["family daremo_shiranai_sekai、版はモデル hash、推論設定は hash にする"],
  "引数": { "registry": "登録先", "model": "モデル", "config": "推論設定" }, "戻り値": { "id": "個体ID" },
  "エラー": { "std::invalid_argument": "重複登録" } }
*/
best::ParticipantId register_participant(best::ParticipantRegistry& registry, const Denoiser& model,
                                         const InferenceConfig& config);

} // namespace kadoka::diffu_search
