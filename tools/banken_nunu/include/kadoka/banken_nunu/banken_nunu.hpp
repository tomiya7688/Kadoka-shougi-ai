#pragma once

// {
//   責務: [番犬ヌーヌーの縄張り（OpeningTerritory）、状態遷移（ROUTE / IN / NEAR / OUT）、熟知度、手の出所の決定、anchor-start 学習の補助、逸脱の分類、来歴（provenance）と比較の検査を、ゲームに依存しない型で提供する],
//   依存: [標準ライブラリのみ（将棋の型に依存しない。局面と手は文字列の識別子で扱う）],
//   設計: [doc/ai/banken_nunu/BANKEN_NUNU_V1.md]
// }

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::banken_nunu {

// {
//   責務: [CanonicalRoute: 縄張りの基準となる手順（初動の並び）を1つ保持する],
//   フィールド: [route_id: 手順の識別子（空不可）] [moves: 手の識別子の並び（先頭から順）]
// }
struct CanonicalRoute {
    std::string route_id;
    std::vector<std::string> moves;
};

// {
//   責務: [Anchor: 学習の起点となる代表局面を1つ保持する],
//   フィールド: [anchor_id: anchor の識別子（空不可）] [position_key: 局面の識別子（空不可）] [route_id: 到達に使う手順の識別子] [ply: 到達手数（0以上）]
// }
struct Anchor {
    std::string anchor_id;
    std::string position_key;
    std::string route_id;
    int ply = 0;
};

// {
//   責務: [OpeningTerritory: 専門学習の対象となる局面領域の定義を保持する],
//   フィールド: [territory_id: 縄張りの識別子（空不可）] [ruleset: 規則の識別子] [canonical_routes: 基準手順の一覧] [anchor_positions: anchor の一覧] [max_opening_ply: 縄張りとして扱う最大手数（0以上）]
// }
struct OpeningTerritory {
    std::string territory_id;
    std::string ruleset;
    std::vector<CanonicalRoute> canonical_routes;
    std::vector<Anchor> anchor_positions;
    int max_opening_ply = 0;
};

// {
//   責務: [validate_territory: 縄張りの定義が学習と推論に使える形かを検査する],
//   処理: [1: 識別子の空を拒否する] [2: anchor の route_id が存在することを確かめる] [3: 手数の範囲を確かめる] [4: 違反があれば invalid_argument を送出する]
//   引数: [territory: 検査する縄張りの定義]
//   戻り値: [なし]
//   エラー: [std::invalid_argument（検査に失敗したとき）]
// }
void validate_territory(const OpeningTerritory& territory);

// {
//   責務: [MatchKind: 現局面が縄張りのどれに一致するかを区別する],
//   処理: [1: exact_route は手順が基準手順の接頭辞と一致する] [2: exact_position は手順どおりに anchor へ到達した] [3: transposition は手順は違うが anchor と同じ局面に合流した] [4: near は anchor に近い] [5: none は一致しない]
// }
enum class MatchKind { exact_route, exact_position, transposition, near, none };

// {
//   責務: [TerritoryState: 対局中の縄張り上の位置を示す4状態を表す],
//   処理: [1: route は基準手順の上にいる] [2: in_territory は anchor 到達後の専門分布の内側] [3: near_territory は逸脱したが十分近い] [4: out_of_territory は専門性を信用しない領域]
// }
enum class TerritoryState { route, in_territory, near_territory, out_of_territory };

// {
//   責務: [Familiarity: 熟知度の3段階を表す],
//   処理: [1: high は専門モデルを継続する] [2: medium は専門モデルを使い fallback 候補を記録する] [3: low は fallback を使う]
// }
enum class Familiarity { high, medium, low };

// {
//   責務: [MoveSource: 手を決めた出所を示す],
//   処理: [1: route_book は基準手順の供給源] [2: specialist は専門モデル] [3: fallback は fallback 戦略]
// }
enum class MoveSource { route_book, specialist, fallback };

// {
//   責務: [PositionView: 1手分の局面の観測（推論時の入力）を保持する],
//   フィールド: [position_key: 局面の識別子] [moves: 対局開始からの手の識別子の並び] [ply: 手数（0以上）] [distance_to_anchor: 最も近い anchor までの距離（不明は -1）] [visits: 学習データでの出現回数（0以上）]
// }
struct PositionView {
    std::string position_key;
    std::vector<std::string> moves;
    int ply = 0;
    int distance_to_anchor = -1;
    int visits = 0;
};

// {
//   責務: [TerritoryConfig: 状態判定と熟知度の閾値を保持する。値は設定として持ち、既定値は実測前の初期値である],
//   フィールド: [near_distance: near と判定する anchor までの最大距離] [hold_plies: 状態を切り替えるのに必要な連続手数] [high_threshold: high の下限] [medium_threshold: medium の下限] [min_visits: coverage が満たされる出現回数]
// }
struct TerritoryConfig {
    int near_distance = 2;
    int hold_plies = 2;
    double high_threshold = 0.6;
    double medium_threshold = 0.3;
    int min_visits = 3;
};

// {
//   責務: [FamiliarityScorer: 局面の熟知度を0以上1以下の値で返す交換可能な I/F],
//   処理: [1: 局面の観測から決定的に熟知度を計算する]
// }
class FamiliarityScorer {
  public:
    // {
    //   責務: [~FamiliarityScorer: 派生クラスを基底ポインタ経由で安全に破棄する],
    //   副作用: [なし]
    // }
    virtual ~FamiliarityScorer() = default;

    // {
    //   責務: [score: 局面の熟知度を返す],
    //   処理: [1: 同じ観測には同じ値を返す（決定的）]
    //   引数: [view: 局面の観測]
    //   戻り値: [0以上1以下の熟知度]
    // }
    virtual double score(const PositionView& view) const = 0;
};

// {
//   責務: [DistanceCoverageScorer: 距離と出現回数から熟知度を決める既定の決定的な FamiliarityScorer],
//   処理: [1: 距離が不明なら0を返す] [2: 1 / (1 + 距離) に coverage（出現回数 / min_visits、上限1）を掛ける]
//   フィールド: [min_visits: coverage が1になる出現回数]
// }
class DistanceCoverageScorer final : public FamiliarityScorer {
  public:
    // {
    //   責務: [DistanceCoverageScorer: 出現回数の基準を受け取って作る],
    //   処理: [1: min_visits を保持する]
    //   引数: [min_visits: coverage が1になる出現回数（1以上）]
    //   エラー: [std::invalid_argument（1未満のとき）]
    // }
    explicit DistanceCoverageScorer(int min_visits);

    // {
    //   責務: [score: 距離と coverage から熟知度を返す],
    //   引数: [view: 局面の観測]
    //   戻り値: [0以上1以下の熟知度]
    // }
    double score(const PositionView& view) const override;

  private:
    int min_visits_;
};

// {
//   責務: [RouteBook: 基準手順の上で手を返す供給源の I/F（OpeningProvider の供給源を包む）],
//   処理: [1: 局面に対応する基準手順の手を返す。無ければ空を返す]
// }
class RouteBook {
  public:
    // {
    //   責務: [~RouteBook: 派生クラスを基底ポインタ経由で安全に破棄する],
    //   副作用: [なし]
    // }
    virtual ~RouteBook() = default;

    // {
    //   責務: [choose: 局面の基準手順の手を返す],
    //   引数: [view: 局面の観測]
    //   戻り値: [手の識別子。無ければ nullopt]
    // }
    virtual std::optional<std::string> choose(const PositionView& view) const = 0;
};

// {
//   責務: [SpecialistModel: 縄張りのデータで学習した専門モデルの交換可能な I/F],
//   処理: [1: 局面から手を返す。学習の形式（NN・木・軽量モデル等）は問わない]
// }
class SpecialistModel {
  public:
    // {
    //   責務: [~SpecialistModel: 派生クラスを基底ポインタ経由で安全に破棄する],
    //   副作用: [なし]
    // }
    virtual ~SpecialistModel() = default;

    // {
    //   責務: [choose: 局面に対する専門モデルの手を返す],
    //   引数: [view: 局面の観測]
    //   戻り値: [手の識別子。手が無ければ nullopt]
    // }
    virtual std::optional<std::string> choose(const PositionView& view) const = 0;
};

// {
//   責務: [FallbackStrategy: 縄張りの専門性を使えない局面で手を返す交換可能な I/F（既定は通常の探索）],
//   処理: [1: 局面から手を返す。特定の AI に固定しない]
// }
class FallbackStrategy {
  public:
    // {
    //   責務: [~FallbackStrategy: 派生クラスを基底ポインタ経由で安全に破棄する],
    //   副作用: [なし]
    // }
    virtual ~FallbackStrategy() = default;

    // {
    //   責務: [choose: 局面の fallback の手を返す],
    //   引数: [view: 局面の観測]
    //   戻り値: [手の識別子。手が無ければ nullopt]
    // }
    virtual std::optional<std::string> choose(const PositionView& view) const = 0;
};

// {
//   責務: [classify_match: 局面を縄張りの一致種別へ分類する],
//   処理: [1: anchor と同じ局面で手順が基準手順に沿えば exact_position] [2: anchor と同じ局面だが手順が違えば transposition] [3: 手順が基準手順の接頭辞なら exact_route] [4: 距離が near_distance 以下なら near] [5: それ以外は none]
//   引数: [territory: 縄張りの定義] [view: 局面の観測] [config: 閾値]
//   戻り値: [一致種別]
// }
MatchKind classify_match(const OpeningTerritory& territory, const PositionView& view, const TerritoryConfig& config);

// {
//   責務: [band_of: 熟知度の値を high / medium / low の段階へ変換する],
//   処理: [1: high_threshold 以上なら high] [2: medium_threshold 以上なら medium] [3: それ以外は low]
//   引数: [score: 熟知度] [config: 閾値]
//   戻り値: [熟知度の段階]
// }
Familiarity band_of(double score, const TerritoryConfig& config);

// {
//   責務: [TrackerStep: 1手分の状態判定の結果を保持する],
//   フィールド: [state: 判定後の状態] [match: 一致種別] [familiarity: 熟知度の段階] [score: 熟知度の値]
// }
struct TrackerStep {
    TerritoryState state = TerritoryState::route;
    MatchKind match = MatchKind::none;
    Familiarity familiarity = Familiarity::low;
    double score = 0.0;
};

// {
//   責務: [TerritoryDecision: 1手の決定の結果を保持する。fallback 候補は NEAR で比較のために記録する],
//   フィールド: [move: 選んだ手（無ければ nullopt）] [source: 手の出所] [state: 判定後の状態] [familiarity: 熟知度の段階] [fallback_candidate: NEAR で記録した fallback の手] [fallback_used: fallback の手を採用したか]
// }
struct TerritoryDecision {
    std::optional<std::string> move;
    MoveSource source = MoveSource::fallback;
    TerritoryState state = TerritoryState::route;
    Familiarity familiarity = Familiarity::low;
    std::optional<std::string> fallback_candidate;
    bool fallback_used = false;
};

// {
//   責務: [TerritoryTracker: 対局中の縄張り上の状態を遷移させ、手の出所を決める],
//   処理: [1: ROUTE は基準手順から外れるまで続く] [2: anchor 到達で IN へ進む] [3: 逸脱後は熟知度の段階で状態を決め、切り替えは hold_plies 回の連続で確定する] [4: ROUTE へは戻らない]
//   フィールド: [territory: 縄張り] [config: 閾値] [scorer: 熟知度の算出] [state: 現在の状態] [pending_state: 切り替え候補] [pending_count: 切り替え候補の連続手数]
// }
class TerritoryTracker {
  public:
    // {
    //   責務: [TerritoryTracker: 縄張りと設定と熟知度の算出を受け取って、ROUTE の状態で作る],
    //   処理: [1: 縄張りを検査する] [2: 熟知度の算出を保持する]
    //   引数: [territory: 縄張り] [config: 閾値] [scorer: 熟知度の算出（null 不可）]
    //   エラー: [std::invalid_argument（縄張りが不正、閾値が不正、scorer が null のとき）]
    // }
    TerritoryTracker(OpeningTerritory territory, TerritoryConfig config,
                     std::shared_ptr<const FamiliarityScorer> scorer);

    // {
    //   責務: [step: 1手分の観測で状態を更新する],
    //   処理: [1: 一致種別と熟知度を求める] [2: 状態遷移の規則を適用する]
    //   引数: [view: 局面の観測]
    //   戻り値: [判定の結果]
    //   副作用: [内部の状態を更新する]
    // }
    TrackerStep step(const PositionView& view);

    // {
    //   責務: [decide: 1手分の状態更新と手の決定を行う],
    //   処理: [1: step で状態を更新する] [2: ROUTE は基準手順、IN は専門モデル、NEAR は専門モデルと fallback 候補の記録、OUT は fallback の順に手を決める] [3: 手が得られなければ次の供給源へ戻す]
    //   引数: [view: 局面の観測] [route_book: 基準手順の供給源（null 可）] [specialist: 専門モデル（null 可）] [fallback: fallback（null 可）]
    //   戻り値: [決定の結果]
    //   副作用: [内部の状態を更新する]
    // }
    TerritoryDecision decide(const PositionView& view, const RouteBook* route_book, const SpecialistModel* specialist,
                             const FallbackStrategy* fallback);

    // {
    //   責務: [state: 現在の状態を返す],
    //   戻り値: [現在の状態]
    // }
    TerritoryState state() const;

  private:
    OpeningTerritory territory_;
    TerritoryConfig config_;
    std::shared_ptr<const FamiliarityScorer> scorer_;
    TerritoryState state_ = TerritoryState::route;
    std::optional<TerritoryState> pending_state_;
    int pending_count_ = 0;
};

// {
//   責務: [ScoredMove: anchor-start 学習で候補手の得点を保持する],
//   フィールド: [move: 手の識別子] [score: 得点（大きいほど良い）]
// }
struct ScoredMove {
    std::string move;
    double score = 0.0;
};

// {
//   責務: [AnchorStartConfig: anchor-start 学習の揺らぎと開始局面の割合を保持する。既定値は実測前の初期値である],
//   フィールド: [seed: 学習の基底 seed] [top_k: 揺らぎで選ぶ上位手数（1以上）] [branch_depth: 揺らぎを入れる anchor からの手数] [full_game_percent: 初期局面からの通し対局の割合（0以上100以下）]
// }
struct AnchorStartConfig {
    std::uint64_t seed = 0;
    int top_k = 3;
    int branch_depth = 8;
    int full_game_percent = 20;
};

// {
//   責務: [StartKind: 学習の1局を anchor から始めるか初期局面から始めるかを示す],
//   処理: [1: anchor は縄張りの anchor から始める] [2: full_game は初期局面から始める]
// }
enum class StartKind { anchor, full_game };

// {
//   責務: [choose_start: 学習の1局目の開始種別を決める（決定的）],
//   処理: [1: episode_index を seed と混ぜた値を 100 で割った余りが full_game_percent 未満なら full_game] [2: それ以外は anchor]
//   引数: [config: 設定] [episode_index: 局の番号]
//   戻り値: [開始種別]
// }
StartKind choose_start(const AnchorStartConfig& config, std::uint64_t episode_index);

// {
//   責務: [choose_anchor_index: anchor の番号を巡回で選ぶ（同じ anchor の偏りを防ぐ）],
//   処理: [1: episode_index を anchor_count で割った余りを返す]
//   引数: [anchor_count: anchor の数（1以上）] [episode_index: 局の番号]
//   戻り値: [anchor の番号]
//   エラー: [std::invalid_argument（anchor_count が 0 のとき）]
// }
std::size_t choose_anchor_index(std::size_t anchor_count, std::uint64_t episode_index);

// {
//   責務: [sample_training_move: 学習時の手を、得点の上位 top_k から seed で選ぶ（評価時は上位1手）],
//   処理: [1: 得点の高い順（同点は手の識別子順）に並べる] [2: ply_from_anchor が branch_depth 未満のときだけ上位 top_k から seed で選ぶ] [3: それ以外は上位1手を返す]
//   引数: [candidates: 候補手と得点] [config: 設定] [episode_seed: 局ごとの seed] [ply_from_anchor: anchor からの手数] [deterministic: true なら評価時の決定的な手を返す]
//   戻り値: [選んだ手。候補が空なら nullopt]
//   エラー: [std::invalid_argument（top_k が 1 未満のとき）]
// }
std::optional<std::string> sample_training_move(const std::vector<ScoredMove>& candidates,
                                                const AnchorStartConfig& config, std::uint64_t episode_seed,
                                                int ply_from_anchor, bool deterministic);

// {
//   責務: [DeviationBucket: 相手の逸脱に対する局面の種類を示す],
//   処理: [1: canonical は基準手順上の手] [2: counter は逸脱に対して有効に応じた手] [3: weird はそれ以外]
// }
enum class DeviationBucket { canonical, counter, weird };

// {
//   責務: [classify_deviation: 逸脱の局面を bucket へ分類する],
//   処理: [1: 基準手順上の手なら canonical] [2: 応手の評価の改善が counter_threshold 以上なら counter] [3: それ以外は weird]
//   引数: [on_canonical_route: 基準手順上の手か] [responder_gain: 応手側の評価の改善（手番側から見た値）] [counter_threshold: counter の下限]
//   戻り値: [bucket]
// }
DeviationBucket classify_deviation(bool on_canonical_route, double responder_gain, double counter_threshold);

// {
//   責務: [DataSource: 学習データの出所を示す],
//   処理: [1: self は自分の対局] [2: league はリーグ全体の対局] [3: external は外部の棋譜]
// }
enum class DataSource { self, league, external };

// {
//   責務: [Provenance: 学習データ1件の来歴を保持する],
//   フィールド: [territory_id] [anchor_id（空可）] [route_id（空可）] [generation: 世代（0以上）] [opponent: 相手の識別子] [game_id: 対局の識別子] [branch_family: 分岐の系統] [source: 出所] [deviation_ply: 逸脱の手数（-1 は逸脱なし）] [territory_state_at_start: 開始時の状態] [familiarity: 熟知度] [seed: 学習の seed] [config_hash: 生成設定の hash]
// }
struct Provenance {
    std::string territory_id;
    std::string anchor_id;
    std::string route_id;
    int generation = 0;
    std::string opponent;
    std::string game_id;
    std::string branch_family;
    DataSource source = DataSource::self;
    int deviation_ply = -1;
    TerritoryState territory_state_at_start = TerritoryState::route;
    Familiarity familiarity = Familiarity::low;
    std::uint64_t seed = 0;
    std::string config_hash;
};

// {
//   責務: [validate_provenance: 来歴に必要な項目が揃っているかを検査する],
//   処理: [1: territory_id・game_id・opponent・config_hash の空を拒否する] [2: generation と deviation_ply の範囲を確かめる]
//   引数: [provenance: 検査する来歴]
//   戻り値: [違反の説明の一覧（空なら問題なし）]
// }
std::vector<std::string> validate_provenance(const Provenance& provenance);

// {
//   責務: [DataSplit: 学習・検証・評価の区分を示す],
//   処理: [1: train は学習、valid は検証、test は評価に使う]
// }
enum class DataSplit { train, valid, test };

// {
//   責務: [split_of: 来歴の分割単位（game・branch family・opponent・generation）から区分を決める（決定的）],
//   処理: [1: 4つの値を連結して FNV-1a の hash を作る] [2: 100 で割った余りが train_percent 未満なら train] [3: valid_percent を足した値未満なら valid] [4: それ以外は test]
//   引数: [provenance: 来歴] [train_percent: 学習の割合（0以上100以下）] [valid_percent: 検証の割合（0以上100以下で、train_percent と合わせて100以下）]
//   戻り値: [区分]
//   エラー: [std::invalid_argument（割合が範囲外のとき）]
// }
DataSplit split_of(const Provenance& provenance, int train_percent, int valid_percent);

// {
//   責務: [find_leaked_positions: 学習の局面と評価の局面で重なるものを返す（評価局面の学習流入の検査）],
//   処理: [1: 学習の局面の集合を作る] [2: 評価の局面のうち集合に含まれるものを順に集める]
//   引数: [train_positions: 学習に使う局面の識別子] [eval_positions: 評価に使う局面の識別子]
//   戻り値: [重なった局面の識別子（順序は eval_positions の順、重複なし）]
// }
std::vector<std::string> find_leaked_positions(const std::vector<std::string>& train_positions,
                                               const std::vector<std::string>& eval_positions);

// {
//   責務: [LearningSettings: 番犬ヌーヌーの学習の頻度（何局ごとか）と学習データの出所の割合を保持する。既定値は実測前の初期値である（#202 の学習設定。依頼の D-57 に対応）],
//   フィールド: [every_n_games: 何局終了ごとに学習するか（1以上）] [self_percent: 自分の対局の割合] [league_percent: リーグ全体の対局の割合] [external_percent: 外部棋譜の割合]（割合の合計は100）
// }
struct LearningSettings {
    int every_n_games = 100;
    int self_percent = 0;
    int league_percent = 100;
    int external_percent = 0;
};

// {
//   責務: [validate_learning_settings: 学習設定が範囲内かを検査する],
//   処理: [1: every_n_games が1以上かを確かめる] [2: 各割合が0以上100以下で合計が100かを確かめる]
//   引数: [settings: 学習設定]
//   戻り値: [違反の説明の一覧（空なら問題なし）]
// }
std::vector<std::string> validate_learning_settings(const LearningSettings& settings);

// {
//   責務: [is_training_turn: 終局数から、この時点で学習するかを決める],
//   処理: [1: 終局数が1以上で every_n_games の倍数なら true] [2: それ以外は false]
//   引数: [settings: 学習設定] [finished_games: 終局した対局数]
//   戻り値: [学習するなら true]
//   エラー: [std::invalid_argument（設定が不正なとき）]
// }
bool is_training_turn(const LearningSettings& settings, int finished_games);

// {
//   責務: [source_for_sample: 学習に使う1件の出所を、割合に従って決定的に選ぶ],
//   処理: [1: seed と sample_index を混ぜた値を100で割った余りを求める] [2: self_percent 未満なら self] [3: その次の league_percent 未満なら league] [4: それ以外は external]
//   引数: [settings: 学習設定] [seed: 学習の seed] [sample_index: 件の番号]
//   戻り値: [出所]
//   エラー: [std::invalid_argument（設定が不正なとき）]
// }
DataSource source_for_sample(const LearningSettings& settings, std::uint64_t seed, std::uint64_t sample_index);

// {
//   責務: [BaselineKind: 比較対象の種類を示す],
//   処理: [1: full_general は全局面を通常学習した baseline] [2: opening_only は OpeningProvider のみの baseline] [3: banken_nunu は番犬ヌーヌー] [4: other_territory は縄張りの異なる番犬ヌーヌー]
// }
enum class BaselineKind { full_general, opening_only, banken_nunu, other_territory };

// {
//   責務: [ComparisonRun: 比較に使う1回の実行条件を保持する],
//   フィールド: [kind: 比較対象の種類] [territory_id: 縄張りの識別子] [evaluation_seeds: 評価に使う seed の集合] [opponent_set_hash: 相手の集合の hash]
// }
struct ComparisonRun {
    BaselineKind kind = BaselineKind::full_general;
    std::string territory_id;
    std::vector<std::uint64_t> evaluation_seeds;
    std::string opponent_set_hash;
};

// {
//   責務: [comparison_errors: 比較の条件が揃っているかを検査する],
//   処理: [1: 4種類すべてが含まれるかを確かめる] [2: 評価 seed と相手の集合が全実行で同じかを確かめる] [3: other_territory の縄張りが banken_nunu と違うかを確かめる]
//   引数: [runs: 比較する実行条件]
//   戻り値: [違反の説明の一覧（空なら比較可能）]
// }
std::vector<std::string> comparison_errors(const std::vector<ComparisonRun>& runs);

// {
//   責務: [ZoneEloDelta: 状態ごとの専門モデルの Elo 差を保持する],
//   フィールド: [core: IN_TERRITORY の Elo 差] [fringe: NEAR_TERRITORY の Elo 差]
// }
struct ZoneEloDelta {
    double core = 0.0;
    double fringe = 0.0;
};

// {
//   責務: [specialist_supremacy_passes: 専門モデルが通常の探索より良いかを判定する],
//   処理: [1: fringe の Elo 差が 0 より大きいことを確かめる] [2: core の Elo 差が core_margin より大きいことを確かめる] [3: OUT_OF_TERRITORY は専門モデルを使わないため判定しない]
//   引数: [delta: 状態別の Elo 差] [core_margin: core の下限（既定は 0。実測後に上げる）]
//   戻り値: [合格なら true]
// }
bool specialist_supremacy_passes(const ZoneEloDelta& delta, double core_margin);

// {
//   責務: [EpisodeRecord: 1局の結果と、通った状態の一覧を保持する],
//   フィールド: [visited: 通った状態の一覧] [route_completed: 基準手順を anchor まで完走したか] [win: 1 勝、0.5 引き分け、0 負け] [fallback_decisions: fallback を採用した手数] [total_decisions: 決定した手数]
// }
struct EpisodeRecord {
    std::vector<TerritoryState> visited;
    bool route_completed = false;
    double win = 0.0;
    int fallback_decisions = 0;
    int total_decisions = 0;
};

// {
//   責務: [MetricsAccumulator: 評価の指標（状態別勝率、fallback 使用率、完走率）を集計する],
//   処理: [1: 局ごとの記録を受け取る] [2: 状態ごとに通った局の勝率を出す] [3: fallback 使用率と完走率を出す]
//   フィールド: [episodes: 受け取った局の記録]
// }
class MetricsAccumulator {
  public:
    // {
    //   責務: [add: 1局の記録を追加する],
    //   引数: [episode: 局の記録]
    //   副作用: [内部の一覧に追加する]
    //   エラー: [std::invalid_argument（win が 0 から 1 の範囲外、または fallback_decisions が total_decisions を超えるとき）]
    // }
    void add(const EpisodeRecord& episode);

    // {
    //   責務: [state_win_rate: 指定した状態を通った局の平均勝率を返す],
    //   引数: [state: 状態]
    //   戻り値: [平均勝率。該当局が無ければ nullopt]
    // }
    std::optional<double> state_win_rate(TerritoryState state) const;

    // {
    //   責務: [fallback_usage_rate: 全決定に対する fallback 採用の割合を返す],
    //   戻り値: [0以上1以下の割合。決定が無ければ nullopt]
    // }
    std::optional<double> fallback_usage_rate() const;

    // {
    //   責務: [route_completion_rate: 基準手順の完走率を返す],
    //   戻り値: [0以上1以下の割合。局が無ければ nullopt]
    // }
    std::optional<double> route_completion_rate() const;

  private:
    std::vector<EpisodeRecord> episodes_;
};

} // namespace kadoka::banken_nunu
