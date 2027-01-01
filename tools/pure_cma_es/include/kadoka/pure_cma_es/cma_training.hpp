#pragma once

// {
//   責務: [CMA-ESで特徴重みを対局スコアから学習し、heldout昇格・baseline比較・リーグ登録と対局ログを提供する（Issue #486）],
//   依存: [kadoka_shogi_pure_cma_es] [kadoka_shogi_pure_cma_es_engine] [kadoka_shogi_runtime（headless対局）]
//   [kadoka_shogi_best_manifest（ParticipantRegistry）] [kadoka_shogi_league_scheduler（対局計画）]
// }

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/league/match_scheduler.hpp"
#include "kadoka/position.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::pure_cma_es {

// 固定相手のリーグ上の model_id（素材評価の固定αβ探索）
inline constexpr const char* kFixedOpponentModelId = "alpha-beta.material";

// 乱数seedの領域（学習・heldoutが同じseedを使わないようにする）
inline constexpr std::uint64_t kTrainingSeedDomain = 0x7472616eULL;
inline constexpr std::uint64_t kHeldoutSeedDomain = 0x68656c64ULL;
inline constexpr std::uint64_t kLeagueSeedDomain = 0x6c656167ULL;

/*
{
  "責務": { "MatchBudget": "対局中の各手に与える同一の予算（深さ・ノード・任意の時間）と最大手数を保持する" },
  "フィールド": {
    "depth": "探索の深さ上限（1以上）",
    "node_limit": "探索のノード上限（1以上）。再現性のため既定は時間を使わない",
    "time_limit_ms": "任意の時間上限（ミリ秒、1以上）。baseline比較で同一時間を揃えるときに使う",
    "max_plies": "1局の最大手数（超えたら未決着として引き分け扱い）"
  },
  "補足": ["初期値は暫定。固定の仮の値は Issue #486 で見直す"]
}
*/
struct MatchBudget {
    unsigned depth = 2;
    std::uint64_t node_limit = 2000;
    std::optional<std::uint64_t> time_limit_ms{};
    std::uint32_t max_plies = 80;
};

/*
{
  "責務": { "PairedMatchStats": "同じ開始局面を先後入れ替えて指した対局の集計（a側の視点）を保持する" },
  "フィールド": {
    "games": "対局数", "wins・draws・losses": "a側の勝・分・負（未決着は分け）",
    "unresolved": "手数上限などで未決着の局数",
    "a_illegal・b_illegal": "a側・b側が出した不正な手の数",
    "total_plies": "指した手数の合計"
  }
}
*/
struct PairedMatchStats {
    unsigned games = 0;
    unsigned wins = 0;
    unsigned draws = 0;
    unsigned losses = 0;
    unsigned unresolved = 0;
    unsigned a_illegal = 0;
    unsigned b_illegal = 0;
    std::uint64_t total_plies = 0;

    /*
    {
      "責務": { "score": "a側の対局スコア（勝1・分0.5・負0の平均）を返す" },
      "戻り値": { "score": "0以上1以下の平均。対局が無ければ0.5" },
      "副作用": { "なし": "" },
      "エラー": { "なし": "" }
    }
    */
    [[nodiscard]] double score() const noexcept;
};

/*
{
  "責務": { "TrainingConfig": "CMA-ESの学習設定（seed・世代数・step size・評価対局数・予算）を保持する" },
  "フィールド": {
    "seed": "学習全体の基準seed（CMA-ESの乱数・評価対局のseedの元）",
    "generations": "この呼び出しで進める世代数",
    "sigma": "初期step size（既定0.1）",
    "pairs_per_candidate": "候補1つあたりの先後ペア数（同じ世代の全候補が同じ開始局面を使う）",
    "opening_plies": "開始局面を作るために無作為に指す手数",
    "budget": "候補・固定相手の双方に与える同一の予算",
    "initial_weights": "初期平均（空なら基準重み）",
    "resume_checkpoint": "空でなければ、このチェックポイントから学習を続ける"
  }
}
*/
struct TrainingConfig {
    std::uint64_t seed = 1;
    unsigned generations = 3;
    double sigma = 0.1;
    unsigned pairs_per_candidate = 2;
    unsigned opening_plies = 4;
    MatchBudget budget{};
    std::vector<double> initial_weights{};
    std::string resume_checkpoint{};
};

/*
{
  "責務": { "GenerationRecord": "1世代の学習経過（収束の観察用）を保持する" },
  "フィールド": {
    "generation": "世代番号（1始まり）", "best_score・mean_score": "候補の対局スコアの最大・平均",
    "sigma": "更新後のstep size", "mean": "更新後の平均", "total_plies": "この世代の評価対局で指した手数の合計",
    "illegal_outputs": "この世代で候補が出した不正な手の数"
  }
}
*/
struct GenerationRecord {
    std::uint64_t generation = 0;
    double best_score = 0.0;
    double mean_score = 0.0;
    double sigma = 0.0;
    std::vector<double> mean{};
    std::uint64_t total_plies = 0;
    unsigned illegal_outputs = 0;
};

/*
{
  "責務": { "TrainingRecord": "学習結果の再現に必要な schema・設定 version・seed・予算・重みの記録を保持する" },
  "フィールド": {
    "feature_schema": "特徴 schema の識別子", "feature_names": "特徴名の並び",
    "engine_config_version": "探索設定の version", "checkpoint_version": "チェックポイントの版",
    "seed・generations・lambda・sigma0": "学習設定", "budget": "評価に使った予算", "weights": "学習後の重み（固定）"
  }
}
*/
struct TrainingRecord {
    std::string feature_schema{};
    std::vector<std::string> feature_names{};
    std::uint32_t engine_config_version = 0;
    std::uint32_t checkpoint_version = 0;
    std::uint64_t seed = 0;
    std::uint64_t generations = 0;
    std::uint64_t lambda = 0;
    double sigma0 = 0.0;
    unsigned pairs_per_candidate = 0;
    unsigned opening_plies = 0;
    MatchBudget budget{};
    std::vector<double> weights{};
};

/*
{
  "責務": { "TrainingResult": "学習の最終重み・経過・チェックポイント・記録を保持する" },
  "フィールド": {
    "weights": "学習後の平均（対局中は固定して使う重み）", "history": "世代ごとの経過",
    "checkpoint": "続きから学習するためのチェックポイント本文", "record": "schema・version・設定の記録",
    "illegal_outputs": "学習中に候補が出した不正な手の総数"
  }
}
*/
struct TrainingResult {
    std::vector<double> weights{};
    std::vector<GenerationRecord> history{};
    std::string checkpoint{};
    TrainingRecord record{};
    unsigned illegal_outputs = 0;
};

/*
{
  "責務": { "PromotionConfig": "heldout 昇格判定の設定を保持する" },
  "フィールド": {
    "seed": "学習の基準seed（heldout用の領域へ写して使い、学習の評価と重ならない）",
    "pairs": "先後ペア数", "opening_plies": "開始局面の無作為手数", "budget": "同一の予算",
    "margin": "昇格に必要なスコアの差（候補 > 基準 + margin）"
  }
}
*/
struct PromotionConfig {
    std::uint64_t seed = 1;
    unsigned pairs = 2;
    unsigned opening_plies = 4;
    MatchBudget budget{};
    double margin = 0.0;
};

/*
{
  "責務": { "PromotionDecision": "heldout 昇格判定の結果を保持する" },
  "フィールド": {
    "promoted": "昇格するか", "candidate_score・baseline_score": "固定相手に対する両者のスコア",
    "illegal_outputs": "候補の不正な手の数", "reason": "promoted / not_better / illegal_output"
  }
}
*/
struct PromotionDecision {
    bool promoted = false;
    double candidate_score = 0.0;
    double baseline_score = 0.0;
    unsigned illegal_outputs = 0;
    std::string reason{};
};

/*
{
  "責務": { "ComparisonConfig": "同一予算の baseline 比較の設定を保持する" },
  "フィールド": {
    "seed": "開始局面のseed", "pairs": "先後ペア数", "opening_plies": "開始局面の無作為手数",
    "budget": "双方に与える同一の予算", "bad_move_threshold_cp": "悪手とみなす評価値の落ち幅（センチポーン）",
    "judge_depth": "悪手判定に使う固定の素材評価αβの深さ（2以上）"
  }
}
*/
struct ComparisonConfig {
    std::uint64_t seed = 1;
    unsigned pairs = 2;
    unsigned opening_plies = 4;
    MatchBudget budget{};
    int bad_move_threshold_cp = 300;
    unsigned judge_depth = 2;
};

/*
{
  "責務": { "SideMetrics": "比較の片側の勝率・悪手率・p95時間・計算量・不正手を保持する" },
  "フィールド": {
    "games・wins・draws・losses": "直接対戦の集計", "win_rate": "勝率（勝1・分0.5・負0の平均）",
    "moves・bad_moves・bad_move_rate": "指した手数・悪手数・悪手率",
    "mean_ms・p95_ms": "1手あたりの探索時間の平均とp95（ミリ秒）", "nodes": "探索ノード数の合計（計算量）",
    "illegal_outputs": "不正な手の数"
  }
}
*/
struct SideMetrics {
    unsigned games = 0;
    unsigned wins = 0;
    unsigned draws = 0;
    unsigned losses = 0;
    double win_rate = 0.0;
    std::uint64_t moves = 0;
    std::uint64_t bad_moves = 0;
    double bad_move_rate = 0.0;
    double mean_ms = 0.0;
    double p95_ms = 0.0;
    std::uint64_t nodes = 0;
    unsigned illegal_outputs = 0;
};

/*
{
  "責務": { "BaselineComparison": "学習後の探索器と基準重みの探索器を同一予算で直接対戦させた比較結果を保持する" },
  "フィールド": { "trained": "学習後側の指標", "baseline": "基準重み側の指標", "config": "比較の設定" }
}
*/
struct BaselineComparison {
    SideMetrics trained{};
    SideMetrics baseline{};
    ComparisonConfig config{};
};

/*
{
  "責務": { "LeagueEntrant": "リーグに登録する個体と、その個体の Engine を対応付ける" },
  "フィールド": { "participant": "競技個体（IDは設定から再現可能）", "engine": "対局に使う Engine（寿命は呼び出し側が保証する）" }
}
*/
struct LeagueEntrant {
    best::Participant participant{};
    shogi::Engine* engine = nullptr;
};

/*
{
  "責務": { "LeagueGameLog": "リーグの1局の対局ログ1行分を保持する" },
  "フィールド": {
    "match_id・black_id・white_id・seed": "対局計画の識別", "result・reason": "結果と終局理由の名前",
    "plies": "指した手数", "black_illegal・white_illegal": "不正な手の数"
  }
}
*/
struct LeagueGameLog {
    std::string match_id{};
    std::string black_id{};
    std::string white_id{};
    std::uint64_t seed = 0;
    std::string result{};
    std::string reason{};
    std::size_t plies = 0;
    unsigned black_illegal = 0;
    unsigned white_illegal = 0;
};

/*
{
  "責務": { "LeagueRun": "リーグの登録内容と対局ログを保持する" },
  "フィールド": { "registry_text": "ParticipantRegistry の保存形式", "games": "対局ログ", "log_text": "対局ログの保存形式" }
}
*/
struct LeagueRun {
    std::string registry_text{};
    std::vector<LeagueGameLog> games{};
    std::string log_text{};
};

/*
{
  "責務": { "derive_seed": "基準seed・領域・番号から別の乱数seedを決定的に作る" },
  "処理": ["SplitMix64 で3つの値を混ぜる"],
  "引数": { "base": "基準seed", "domain": "用途の領域", "index": "世代や対局の番号" },
  "戻り値": { "seed": "導出したseed" },
  "副作用": { "なし": "" },
  "エラー": { "なし": "" }
}
*/
[[nodiscard]] std::uint64_t derive_seed(std::uint64_t base, std::uint64_t domain, std::uint64_t index) noexcept;

/*
{
  "責務": { "make_opening": "seedから開始局面を作る（初期局面から無作為な合法手を指す）" },
  "処理": ["乱数を seed で初期化する", "plies 回、合法手から1つ選んで指す（合法手が無ければ止める）"],
  "引数": { "seed": "乱数seed", "plies": "指す手数" },
  "戻り値": { "position": "開始局面" },
  "副作用": { "なし": "" },
  "エラー": { "なし": "" }
}
*/
[[nodiscard]] shogi::Position make_opening(std::uint64_t seed, unsigned plies);

/*
{
  "責務": { "make_fixed_opponent": "学習の固定相手（素材評価の固定αβ探索）の Engine を作る" },
  "戻り値": { "engine": "名前 alpha_beta_material の Engine" },
  "副作用": { "なし": "" },
  "エラー": { "なし": "" }
}
*/
[[nodiscard]] std::unique_ptr<shogi::Engine> make_fixed_opponent();

/*
{
  "責務": { "play_paired_matches": "同じ開始局面を先後入れ替えて a と b を対戦させ、a側の視点で集計する" },
  "処理": [
    "pair 番号ごとに seed から開始局面を作る",
    "a 先手・b 後手、a 後手・b 先手の2局を headless 対局で指す",
    "結果・不正な手・手数を集計する"
  ],
  "引数": {
    "a": "集計の視点側 Engine", "b": "相手側 Engine", "budget": "双方に与える同一の予算",
    "seed": "開始局面の基準seed", "pairs": "ペア数", "opening_plies": "開始局面の無作為手数",
    "on_game": "各局の終了時に呼ぶ関数（空でよい。局面列の解析に使う）"
  },
  "戻り値": { "stats": "a側の集計" },
  "副作用": { "a・b": "search が呼ばれる" },
  "エラー": { "std::invalid_argument": "予算が0以下" }
}
*/
using GameObserver =
    std::function<void(const shogi::Position& opening, const std::vector<shogi::Move>& moves, bool a_is_black)>;
[[nodiscard]] PairedMatchStats play_paired_matches(shogi::Engine& a, shogi::Engine& b, const MatchBudget& budget,
                                                   std::uint64_t seed, unsigned pairs, unsigned opening_plies,
                                                   const GameObserver& on_game = {});

/*
{
  "責務": { "evaluate_weights": "重みの探索器を固定相手と先後ペアで対戦させ、対局スコアを返す" },
  "処理": ["重みから Engine を作る", "固定相手と play_paired_matches で指す"],
  "引数": { "weights": "特徴重み", "budget": "予算", "seed": "評価ごとのseed", "pairs": "ペア数", "opening_plies": "無作為手数" },
  "戻り値": { "stats": "候補側の集計" },
  "副作用": { "なし": "" },
  "エラー": { "std::invalid_argument": "重みが不正、または予算が0以下" }
}
*/
[[nodiscard]] PairedMatchStats evaluate_weights(const std::vector<double>& weights, const MatchBudget& budget,
                                                std::uint64_t seed, unsigned pairs, unsigned opening_plies);

/*
{
  "責務": { "train": "CMA-ESで対局スコアを最大にする特徴重みを学習する" },
  "処理": [
    "設定（または再開用チェックポイント）から最適化器を作る",
    "世代ごとに候補を標本抽出し、同じ世代の全候補を同じseedの開始局面・固定相手で評価する",
    "対局スコアを評価値として tell し、世代の経過を記録する",
    "最終の平均を固定の重みとし、チェックポイントと記録を作る"
  ],
  "引数": { "config": "学習設定" },
  "戻り値": { "result": "最終重み・経過・チェックポイント・記録" },
  "副作用": { "なし": "" },
  "エラー": { "std::invalid_argument": "設定が不正（重み・sigma・ペア数0・予算0・チェックポイント不正）" }
}
*/
[[nodiscard]] TrainingResult train(const TrainingConfig& config);

/*
{
  "責務": { "decide_promotion": "heldout の対局で候補が基準重みを上回るかで昇格を判定する" },
  "処理": [
    "学習に使っていない領域のseedで開始局面を作る",
    "候補と基準重みを同じ開始局面で固定相手に対戦させる",
    "候補の不正な手があれば昇格しない。無ければ 候補 > 基準 + margin のとき昇格する"
  ],
  "引数": { "candidate": "学習後の重み", "baseline": "基準重み", "config": "heldout 設定" },
  "戻り値": { "decision": "昇格判定" },
  "副作用": { "なし": "" },
  "エラー": { "std::invalid_argument": "重みが不正、または設定が不正" }
}
*/
[[nodiscard]] PromotionDecision decide_promotion(const std::vector<double>& candidate,
                                                 const std::vector<double>& baseline, const PromotionConfig& config);

/*
{
  "責務": { "compare_with_baseline": "学習後の探索器と基準重みの探索器を同一予算で対戦させ、勝率・悪手率・p95時間・計算量を比べる" },
  "処理": [
    "各 Engine を探索時間・ノード数を測る包みで包む",
    "先後ペアで直接対戦させる",
    "各局の局面列から、固定の素材評価αβで悪手を判定する",
    "探索時間のp95と平均、ノード数の合計を求める"
  ],
  "引数": { "trained": "学習後の重み", "baseline": "基準重み", "config": "比較設定" },
  "戻り値": { "comparison": "両者の指標" },
  "副作用": { "なし": "" },
  "エラー": { "std::invalid_argument": "重み・設定が不正" }
}
*/
[[nodiscard]] BaselineComparison compare_with_baseline(const std::vector<double>& trained,
                                                       const std::vector<double>& baseline,
                                                       const ComparisonConfig& config);

/*
{
  "責務": { "compare_with_alpha_beta_equal_time": "学習後の探索器を、同じ時間予算の素材評価αβと直接対戦させ、勝率・悪手率・p95時間・計算量を比べる" },
  "処理": ["時間予算の指定を確かめる", "固定相手（alpha_beta_material）を作る", "compare_with_baseline と同じ手順で対戦・指標化する"],
  "引数": { "trained": "学習後の重み", "config": "比較設定（budget.time_limit_ms 必須。深さ・ノード上限は時間より先に効かない大きさにする）" },
  "戻り値": { "comparison": "trained が学習後側、baseline が素材αβ側の指標" },
  "副作用": { "なし": "" },
  "エラー": { "std::invalid_argument": "重み・設定が不正、または時間予算が無い" }
}
*/
[[nodiscard]] BaselineComparison compare_with_alpha_beta_equal_time(const std::vector<double>& trained,
                                                                    const ComparisonConfig& config);

/*
{
  "責務": { "percentile95":"値の列のp95（最近順位法）を返す" },
  "処理": ["昇順に並べ、順位 ceil(0.95*n) の値を返す"],
  "引数": { "values": "値の列（空でもよい）" },
  "戻り値": { "p95": "p95。空なら0" },
  "副作用": { "なし": "" },
  "エラー": { "なし": "" }
}
*/
[[nodiscard]] double percentile95(std::vector<double> values);

/*
{
  "責務": { "serialize_training_record": "学習記録（schema・version・seed・予算・重み）を保存用テキストにする" },
  "処理": ["ヘッダ行 kadoka.pure_cma_es.record.v1 と key=value の行を固定の順に書く", "実数は17桁で書く"],
  "引数": { "record": "学習記録" },
  "戻り値": { "text": "記録の本文" },
  "副作用": { "なし": "" },
  "エラー": { "なし": "" }
}
*/
[[nodiscard]] std::string serialize_training_record(const TrainingRecord& record);

/*
{
  "責務": { "make_trained_participant": "学習後の探索器を Registry へ登録する競技個体にする" },
  "処理": [
    "重み・schema・設定version・予算から search 設定のhashを作る",
    "family pure_cma_es・種別 experimental・層 full で個体を作り、IDを生成する"
  ],
  "引数": { "record": "学習記録（重みを含む）" },
  "戻り値": { "participant": "登録できる競技個体" },
  "副作用": { "なし": "" },
  "エラー": { "std::invalid_argument": "記録が不正" }
}
*/
[[nodiscard]] best::Participant make_trained_participant(const TrainingRecord& record);

/*
{
  "責務": { "make_reference_participant": "基準重みの探索器（baseline）を競技個体にする" },
  "引数": { "budget": "対局に使う予算" },
  "戻り値": { "participant": "登録できる競技個体（model_id pure_cma_es.reference）" },
  "副作用": { "なし": "" },
  "エラー": { "なし": "" }
}
*/
[[nodiscard]] best::Participant make_reference_participant(const MatchBudget& budget);

/*
{
  "責務": { "make_fixed_opponent_participant": "固定相手（素材評価αβ）を競技個体にする" },
  "引数": { "budget": "対局に使う予算" },
  "戻り値": { "participant": "登録できる競技個体（kind classical）" },
  "副作用": { "なし": "" },
  "エラー": { "なし": "" }
}
*/
[[nodiscard]] best::Participant make_fixed_opponent_participant(const MatchBudget& budget);

/*
{
  "責務": { "run_league": "個体を ParticipantRegistry へ登録し、対局計画どおりに対局して対局ログを作る" },
  "処理": [
    "各個体を登録する（IDの重複・不正は例外）",
    "create_schedule で先後バランス済みの総当たりを作る",
    "各局を match の seed から作った開始局面で headless 対局する",
    "ログを再現可能な順に並べて保存形式にする"
  ],
  "引数": {
    "entrants": "個体と Engine の対応", "options": "対局計画の方式とseed", "budget": "全局共通の予算",
    "opening_plies": "開始局面の無作為手数"
  },
  "戻り値": { "run": "Registry の保存形式・対局ログ" },
  "副作用": { "Engine": "search が呼ばれる" },
  "エラー": { "std::invalid_argument": "個体が2未満・Engine が空・個体が不正" }
}
*/
[[nodiscard]] LeagueRun run_league(const std::vector<LeagueEntrant>& entrants, const league::SchedulerOptions& options,
                                   const MatchBudget& budget, unsigned opening_plies);

} // namespace kadoka::pure_cma_es
