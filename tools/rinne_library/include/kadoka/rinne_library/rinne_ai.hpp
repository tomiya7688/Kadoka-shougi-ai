#pragma once

/* {"責務": "図書委員のリンネを Core（#217）と αβ 探索に接続する部分（局面履歴key、探索証拠の抽出、蔵書を使う着手、対局後の再探索、評価器の再学習、Raw/Library/Full の対局比較）を提供する", "依存": "kadoka_shogi_rinne_library、kadoka_shogi_core、kadoka_shogi_alpha_beta、kadoka_shogi_reference_trainer", "補足": "Engine/Registry への参加者登録、#323 GUI、#16 Merry Slime への接続は未接続（#406 依存）"} */

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/position.hpp"
#include "kadoka/rinne_library/dashboard.hpp"
#include "kadoka/rinne_library/research_scheduler.hpp"
#include "kadoka/rinne_library/rinne_library.hpp"
#include "kadoka/rinne_library/self_confirmation.hpp"
#include "kadoka/training/reference_trainer.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::rinne_library {

/* {"責務": "kValueScale: αβの評価点を蔵書の評価値 tanh(点/kValueScale) へ写す尺度", "補足": "600は #406 の暫定値。実測後に見直す"} */
inline constexpr double kValueScale = 600.0;

/* {"責務": "kFeatureSchema: 蔵書の特徴量版（駒数差20個）", "補足": "特徴を変える時は版を上げる（#406）"} */
inline constexpr const char* kFeatureSchema = "piece_diff_v1";

/* {"責務": "kRuleset: 蔵書のルール版", "補足": "Core の合法手と詰み判定に対応する（#217）"} */
inline constexpr const char* kRuleset = "shogi_core_v1";

/* {"責務": "history_key: 局面と履歴から蔵書の局面キーを作る", "処理": ["1: 手数を除く SFEN の空白を _ にする", "2: 履歴中の同一局面の回数（最大3）を #r で付ける"], "引数": {"position": "現在の局面", "history": "現在の局面より前の局面（古い順）"}, "戻り値": {"key": "局面キー"}, "副作用": "なし", "エラー": "なし"} */
std::string history_key(const shogi::Position& position, const std::vector<shogi::Position>& history = {});

/* {"責務": "position_from_key: 局面キーから局面を復元する（学習の特徴量用）", "処理": ["1: #r 以降を除く", "2: _ を空白に戻して SFEN を読む"], "引数": {"key": "history_key の値"}, "戻り値": {"position": "局面"}, "副作用": "なし", "エラー": "形式が不正なら invalid_argument"} */
shogi::Position position_from_key(const std::string& key);

/* {"責務": "SearchConfig: 探索証拠の抽出の設定", "フィールド": {"depth": "根からの深さ（1以上）", "node_limit": "候補手1つあたりのノード上限", "evaluator_id": "評価器の識別子", "created_at": "資料に付ける作成時刻", "is_cancelled": "取消の判定（空なら取り消さない）"}, "補足": "既定値は #406 の暫定値"} */
struct SearchConfig {
    int depth = 2;
    std::int64_t node_limit = 100000;
    std::string evaluator_id = "material_v1";
    std::uint64_t created_at = 0;
    std::function<bool()> is_cancelled;
};

/* {"責務": "config_hash: 探索設定の識別子を作る", "処理": ["1: 深さとノード上限を並べる"], "引数": {"config": "探索設定"}, "戻り値": {"hash": "識別子"}, "副作用": "なし", "エラー": "なし"} */
std::string config_hash(const SearchConfig& config);

/* {"責務": "Extraction: 1局面の抽出結果", "フィールド": {"entry": "全候補を調べ終えた時だけ資料（候補は全合法手）", "partial_best": "調べた範囲の最善手（USI）", "nodes": "使ったノード数", "stop_reason": "completed, terminal, cancelled のいずれか"}} */
struct Extraction {
    std::optional<LibraryEntry> entry;
    std::string partial_best;
    std::uint64_t nodes = 0;
    std::string stop_reason;
};

/* {"責務": "extract_evidence: SearchKnowledgeExtractor。合法手ごとに αβ 探索し、版付きの資料を作る", "処理": ["1: 合法手が無ければ terminal を返す", "2: order の手を先に、手ごとに子局面を評価する", "3: 詰ませる手は終局の証拠にする", "4: 取消されたら不完全な順位は資料にしない", "5: 浅い最善手との一致から信頼度を決める"], "引数": {"position": "根の局面", "history": "それより前の局面", "evaluator": "評価器", "config": "探索設定", "order": "先に調べる手（USI。蔵書の warm-start）"}, "戻り値": {"extraction": "抽出結果"}, "副作用": "evaluator の内部状態を変えてよい", "エラー": "depth か node_limit が1未満なら invalid_argument"} */
Extraction extract_evidence(const shogi::Position& position, const std::vector<shogi::Position>& history,
                            const alpha_beta::Evaluator& evaluator, const SearchConfig& config,
                            const std::vector<std::string>& order = {});

/* {"責務": "PlayMode: 蔵書の使い方。kRawは評価器だけ、kLibraryは蔵書と深さ1、kFullは蔵書と設定の深さの探索", "補足": "#406 の Raw / Library / Full"} */
enum class PlayMode { kRaw, kLibrary, kFull };

/* {"責務": "Decision: 着手の決定と固有 trace", "フィールド": {"move": "指し手（USI。合法手が無ければ空）", "source": "library, search, none のいずれか", "exact_hit": "完全一致の資料があったか", "nodes": "探索に使ったノード数", "stop_reason": "reused, completed, terminal, cancelled のいずれか"}} */
struct Decision {
    std::string move;
    std::string source;
    bool exact_hit = false;
    std::uint64_t nodes = 0;
    std::string stop_reason;
};

/* {"責務": "decide_with_library: 蔵書を検索し、再検証してから着手を決める", "処理": ["1: Raw は蔵書を使わず深さ1で決める", "2: 完全一致を検索し実績を数える", "3: Library は一致した手が合法なら使う", "4: Full は深さ・評価器・探索設定が足りる資料だけ直接使う", "5: それ以外の資料は候補順にだけ使って探索する", "6: store_online なら Full の探索結果を蔵書へ put する"], "引数": {"mode": "使い方", "position": "局面", "history": "それより前の局面", "evaluator": "評価器", "config": "探索設定", "store": "蔵書", "stats": "検索実績", "store_online": "対局中の結果を収蔵するか"}, "戻り値": {"decision": "決定"}, "副作用": "stats を更新し、store_online なら store を更新する", "エラー": "設定が不正なら invalid_argument"} */
Decision decide_with_library(PlayMode mode, const shogi::Position& position,
                             const std::vector<shogi::Position>& history, const alpha_beta::Evaluator& evaluator,
                             const SearchConfig& config, LibraryStore& store, RetrievalStats& stats,
                             bool store_online = false);

/* {"責務": "PostGameReport: 対局後の再探索の結果", "フィールド": {"examined": "調べた局面数", "researched": "深く再探索した局面数", "accepted": "収蔵・置換した件数", "nodes": "使ったノード数", "stop_reason": "completed か cancelled"}} */
struct PostGameReport {
    std::size_t examined = 0;
    std::size_t researched = 0;
    std::size_t accepted = 0;
    std::uint64_t nodes = 0;
    std::string stop_reason = "completed";
};

/* {"責務": "research_game: 対局後に重要局面を選んで深く再探索し、蔵書へ収蔵する（Post-game）", "処理": ["1: 棋譜を再生し、深さ1で各局面を下調べする", "2: ResearchPriority の上位を選ぶ（敗者の手番・未収蔵・序盤・僅差を優先）", "3: deep の設定で再探索して put する"], "引数": {"start": "開始局面", "moves": "指し手（USI）", "loser": "敗者（引き分けは空）", "evaluator": "評価器", "deep": "再探索の設定", "limit": "再探索する局面数の上限", "store": "蔵書"}, "戻り値": {"report": "結果"}, "副作用": "store を更新する", "エラー": "棋譜に非合法手があれば invalid_argument"} */
PostGameReport research_game(const shogi::Position& start, const std::vector<std::string>& moves,
                             std::optional<shogi::Color> loser, const alpha_beta::Evaluator& evaluator,
                             const SearchConfig& deep, std::size_t limit, LibraryStore& store);

/* {"責務": "library_features: 手番側から見た駒数差20個（盤上13種と持ち駒7種。各9で割る）", "処理": ["1: 盤上の駒を種類ごとに数える", "2: 持ち駒の差を数える"], "引数": {"position": "局面"}, "戻り値": {"features": "20個の値"}, "副作用": "なし", "エラー": "なし"} */
std::vector<double> library_features(const shogi::Position& position);

/* {"責務": "LibraryDataset: LibraryDatasetBuilder の出力", "フィールド": {"train": "学習データ", "validation": "held-out 検証データ", "excluded_entries": "自己確認防止で除いた資料数"}} */
struct LibraryDataset {
    std::vector<training::TrainingExample> train;
    std::vector<training::TrainingExample> validation;
    std::size_t excluded_entries = 0;
};

/* {"責務": "build_library_dataset: 蔵書から学習データを作る。局面の値と候補手後の局面の値（候補順位）を教師にする", "処理": ["1: 自己確認防止の規則で資料を分ける", "2: 資料ごとに根と候補手後の局面を同じ側の組へ入れる"], "引数": {"store": "蔵書", "trainer_evaluator": "学習する評価器の識別子"}, "戻り値": {"dataset": "データ"}, "副作用": "なし", "エラー": "局面キーや手が不正なら invalid_argument"} */
LibraryDataset build_library_dataset(const LibraryStore& store, const std::string& trainer_evaluator);

/* {"責務": "LinearLibraryEvaluator: 蔵書で学習した線形の重みを αβ の評価器にする", "フィールド": {"trainer_": "学習済みの reference trainer"}} */
class LinearLibraryEvaluator final : public alpha_beta::Evaluator {
  public:
    /* {"責務": "LinearLibraryEvaluator: 学習済みの学習器を受け取る", "処理": ["1: 写して保持する"], "引数": {"trainer": "学習器"}, "戻り値": {}, "副作用": "なし", "エラー": "なし"} */
    explicit LinearLibraryEvaluator(training::LinearSgdTrainer trainer);

    /* {"責務": "evaluate: 手番側の視点の評価点を返す", "処理": ["1: 予測値を範囲内に丸める", "2: tanh の逆関数で点に戻す"], "引数": {"position": "局面"}, "戻り値": {"score": "評価点"}, "副作用": "なし", "エラー": "なし"} */
    [[nodiscard]] int evaluate(const shogi::Position& position) const override;

  private:
    training::LinearSgdTrainer trainer_;
};

/* {"責務": "RetrainResult: 評価器の再学習の結果", "フィールド": {"evaluator": "新しい評価器（採用しない時は空）", "evaluator_id": "新しい識別子（蔵書の snapshot_id を含む）", "train_count": "学習件数", "validation_count": "検証件数", "baseline_loss": "現行評価器の検証損失", "trained_loss": "学習後の検証損失", "adopted": "検証で改善し採用したか"}} */
struct RetrainResult {
    std::optional<LinearLibraryEvaluator> evaluator;
    std::string evaluator_id;
    std::size_t train_count = 0;
    std::size_t validation_count = 0;
    double baseline_loss = 0.0;
    double trained_loss = 0.0;
    bool adopted = false;
};

/* {"責務": "retrain_evaluator: 蔵書から評価器を再学習し、held-out で現行より良い時だけ採用する", "処理": ["1: build_library_dataset を呼ぶ", "2: 学習か検証が空なら採用しない", "3: reference trainer で学習する", "4: 同じ検証データで現行評価器と比べる"], "引数": {"store": "蔵書", "current_id": "現行評価器の識別子", "current": "現行評価器", "epochs": "学習の回数"}, "戻り値": {"result": "結果"}, "副作用": "なし", "エラー": "学習の発散は runtime_error"} */
RetrainResult retrain_evaluator(const LibraryStore& store, const std::string& current_id,
                                const alpha_beta::Evaluator& current, int epochs = 50);

/* {"責務": "BenchmarkResult: Raw/Library/Full の対局比較の結果", "フィールド": {"ratings": "Raw を0とする Rating", "gains": "LibraryGain と SearchGain", "library_score": "Library の対 Raw 得点率", "full_score": "Full の対 Library 得点率", "games_per_pair": "組ごとの対局数", "snapshot_id": "測定した蔵書", "stats": "検索実績"}} */
struct BenchmarkResult {
    ModeRatings ratings;
    ModeGains gains;
    double library_score = 0.0;
    double full_score = 0.0;
    std::size_t games_per_pair = 0;
    std::string snapshot_id;
    RetrievalStats stats;
};

/* {"責務": "benchmark_library_gain: 固定した開始局面を先後入れ替えて対局し、Raw/Library/Full の Rating と LibraryGain を測る", "処理": ["1: Library 対 Raw、Full 対 Library を対局する", "2: 上限手数は引き分けにする", "3: 得点率を [0.5/n, 1-0.5/n] に丸めて Elo 差にする"], "引数": {"openings": "開始局面（1つ以上）", "evaluator": "評価器", "config": "探索設定", "store": "蔵書（変更しない）", "max_plies": "1局の上限手数"}, "戻り値": {"result": "結果"}, "副作用": "なし", "エラー": "openings が空なら invalid_argument"} */
BenchmarkResult benchmark_library_gain(const std::vector<shogi::Position>& openings,
                                       const alpha_beta::Evaluator& evaluator, const SearchConfig& config,
                                       const LibraryStore& store, std::size_t max_plies);

} // namespace kadoka::rinne_library
