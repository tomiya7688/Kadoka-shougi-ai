#pragma once

/* {"責務": "obake_maru: 公式AI「まる」の不完全な局所推論エンジン（v1）を提供する。観測局面から自前の移動知識で候補を作り、局所的な特徴で採点し、有限の思考予算の中で候補を選ぶ", "依存": ["kadoka_shogi_core（Position・Move・Engine 基底の型のみ。Core の合法手生成器は呼ばない）"], "補足": "違法手の提案は仕様上の正常な経路であり、合法性の判定は呼び出し側（Runtime）が行う。presentation（発話）は decision に影響させない"} */

#include "kadoka/engine.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::obake_maru {

using shogi::Color;
using shogi::Move;
using shogi::Position;
using shogi::SearchLimits;
using shogi::SearchResult;
using shogi::Square;

// 方針の版。同じ版・設定・局面・seed・履歴なら同じ提案列を再現する。
inline constexpr std::string_view kAlgorithmVersion = "obake_maru.v1";

/* {"責務": "MaruWeights: 局所採点の係数を保持する。値は人が設定する。学習による自動更新はしない。調整の入口（候補生成・採否）は持たない", "フィールド": {"capture": "取る手への加点", "promotion": "成る手への加点", "forward": "前進への加点", "attack": "敵駒に隣接する手への加点", "self_loss": "取られそうな手への加点（負の値）", "king_pressure": "敵玉の近くへの加点", "abundance_step": "見えている数1枚あたりの加点（3枚以上の駒種）", "scarcity": "1枚しか見えない駒種への加点"}, "補足": "駒種の価値は含まない。係数は人が設定する"} */
struct MaruWeights {
    int capture = 400;
    int promotion = 60;
    int forward = 10;
    int attack = 30;
    int self_loss = -40;
    int king_pressure = 60;
    int abundance_step = 2;
    int scarcity = 4;
};

/* {"責務": "MaruConfig: まるの版付き設定と seed を保持する。数値は人が設定する（学習による自動更新はしない）","フィールド": {"seed": "揺らぎと果物の思考の発火を決める乱数seed（同じ値なら再現する）", "thought_budget": "1手の思考予算。候補1件の採点は1、果物の思考は各 cost を消費する", "distraction_enabled": "果物の思考を有効にするか（benchmark 用に無効化できる）", "distraction_percent": "果物の思考が発火する確率（百分率）", "noise_amplitude": "maru_intuition の揺らぎの最大絶対値", "weights": "局所採点の係数"}, "補足": "初期値は仮の値（#203）で、人が設定する。範囲外の値は MaruEngine の構築で拒否する"} */
struct MaruConfig {
    std::uint64_t seed = 0;
    int thought_budget = 100;
    bool distraction_enabled = true;
    int distraction_percent = 20;
    int noise_amplitude = 30;
    MaruWeights weights{};
};

/* {"責務": "ThoughtKind: 果物の思考（脱線）の種類を表す", "値": {"Apple": "りんご", "Pear": "なし", "Compare": "どっちがおいしいか比べる"}} */
enum class ThoughtKind : std::uint8_t {
    Apple,
    Pear,
    Compare,
};

/* {"責務": "ThoughtRecord: 1回の果物の思考と、実際に消費した予算を記録する", "フィールド": {"kind": "思考の種類", "consumed": "実際に消費した予算（予算不足なら cost より少ない）"}} */
struct ThoughtRecord {
    ThoughtKind kind = ThoughtKind::Apple;
    int consumed = 0;
};

/* {"責務": "FeatureKind: 局所評価の特徴の種類を表す。理由コードとしても使う", "値": {"CaptureBonus": "何か取れた出来事への加点（駒種の価値は使わない）", "PromotionBonus": "成りへの加点", "ForwardBonus": "前進への小さな加点", "AttackBonus": "敵の駒に隣接する手への加点", "SelfLossPenalty": "取られそうな場所への減点", "KingPressureBonus": "敵玉の近くへの加点", "AbundanceBias": "盤上に多く見える駒種への加点", "ScarcityBias": "1枚しか見えない駒種への小さな加点（希少性は駒価値ではない）", "MaruIntuition": "seed 由来の揺らぎ"}} */
enum class FeatureKind : std::uint8_t {
    CaptureBonus,
    PromotionBonus,
    ForwardBonus,
    AttackBonus,
    SelfLossPenalty,
    KingPressureBonus,
    AbundanceBias,
    ScarcityBias,
    MaruIntuition,
};

/* {"責務": "FeatureContribution: 1候補の1特徴の寄与を記録する", "フィールド": {"kind": "特徴の種類", "value": "寄与値（符号付き）"}} */
struct FeatureContribution {
    FeatureKind kind = FeatureKind::MaruIntuition;
    int value = 0;
};

/* {"責務": "SubmissionStatus: 選んだ手を Core へ提出した結果を表す", "値": {"NotSubmitted": "未提出または結果の報告なし", "Accepted": "受理された", "Illegal": "違法手として拒否された"}} */
enum class SubmissionStatus : std::uint8_t {
    NotSubmitted,
    Accepted,
    Illegal,
};

/* {"責務": "CandidateTrace: 1候補の生成・再試行除外・採点・選択の記録を保持する", "フィールド": {"move": "候補手（違法の可能性がある）", "features": "特徴の寄与の一覧", "total": "特徴寄与の合計（未採点なら0）", "evaluated": "予算内で採点できたか", "excluded_by_retry": "同じ決定サイクルで拒否済みのため除外したか", "selected": "選ばれた候補か", "reason": "最大寄与の特徴（理由コード。未採点や寄与なしなら空）", "submission": "選択候補を提出した結果"}} */
struct CandidateTrace {
    Move move{};
    std::vector<FeatureContribution> features{};
    int total = 0;
    bool evaluated = false;
    bool excluded_by_retry = false;
    bool selected = false;
    std::optional<FeatureKind> reason{};
    SubmissionStatus submission = SubmissionStatus::NotSubmitted;
};

/* {"責務": "DecisionStatus: 決定が完了したかを表す", "値": {"Complete": "全候補を採点して選んだ", "Partial": "予算切れ、または果物の思考により途中で止めて選んだ", "NoCandidate": "候補が無い"}} */
enum class DecisionStatus : std::uint8_t {
    Complete,
    Partial,
    NoCandidate,
};

/* {"責務": "MaruTrace: 1手の決定の全記録（候補・果物の思考・予算・選択理由）を保持する。説明・debug・dataset 用で Core の状態には影響しない", "フィールド": {"budget_initial": "開始時の予算", "budget_remaining": "終了時の予算", "thoughts": "果物の思考の記録", "candidates": "生成順の候補の記録", "selected_move": "選んだ手（候補が無ければ空）", "dominant": "選択候補の最大寄与の特徴（寄与が無い・フォールバックなら空）", "fallback": "採点できず先頭候補を選んだか", "retry_cycle_restarted": "全候補が拒否済みのため除外をリセットしたか", "status": "決定の完了状態", "time_limit_hit": "time_limit により途中で止めたか（この時だけ決定は時刻に依存する）"}} */
struct MaruTrace {
    int budget_initial = 0;
    int budget_remaining = 0;
    std::vector<ThoughtRecord> thoughts{};
    std::vector<CandidateTrace> candidates{};
    std::optional<Move> selected_move{};
    std::optional<FeatureKind> dominant{};
    bool fallback = false;
    bool retry_cycle_restarted = false;
    DecisionStatus status = DecisionStatus::NoCandidate;
    bool time_limit_hit = false;
};

/* {"責務": "config_hash: 設定の内容から安定したハッシュ文字列（16進数）を作る。provenance の config_hash に使う", "処理": ["1: 全フィールドを固定順に連結する", "2: FNV-1a の64ビット値を16進数にする"], "引数": {"config": "設定"}, "戻り値": {"hash": "16進数の文字列"}, "副作用": "なし", "エラー": "なし"} */
std::string config_hash(const MaruConfig& config);

/* {"責務": "CharacterEvent: 表示用のまるの出来事を表す。decision とは分離して使う", "値": {"Win": "勝ち", "Loss": "負け", "OwnPieceTaken": "自分の駒を取られた（駒種は問わない）"}} */
enum class CharacterEvent : std::uint8_t {
    Win,
    Loss,
    OwnPieceTaken,
};

/* {"責務": "MaruRetryState: 同じ局面（同じ手番）で拒否された候補を記録し、同じ決定サイクル内で再提案しないようにする", "フィールド": {"key_": "記録中の局面の SFEN", "rejected_": "拒否された候補の一覧"}, "補足": "局面が変わると記録は破棄される"} */
class MaruRetryState {
  public:
    /* {"責務": "record_rejection: 拒否された候補を記録する", "処理": ["1: 局面が記録中と違えば記録を空にする", "2: 候補を追加する"], "引数": {"position": "拒否された局面", "move": "拒否された候補"}, "戻り値": {}, "副作用": "内部の記録を変更する", "エラー": "なし"} */
    void record_rejection(const Position& position, const Move& move);

    /* {"責務": "is_rejected: 候補が同じ決定サイクル内で拒否済みかを判定する", "処理": ["1: 局面が記録中と一致するか確かめる", "2: 候補の一覧を比べる"], "引数": {"position": "判定する局面", "move": "判定する候補"}, "戻り値": {"rejected": "拒否済みならtrue"}, "副作用": "なし", "エラー": "なし"} */
    [[nodiscard]] bool is_rejected(const Position& position, const Move& move) const;

    /* {"責務": "clear: 記録を破棄する", "処理": ["1: 局面と拒否候補の一覧を空にする"], "引数": {}, "戻り値": {}, "副作用": "内部の記録を破棄する", "エラー": "なし"} */
    void clear();

    /* {"責務": "rejected_count: 記録中の拒否候補の数を返す", "処理": ["1: 一覧の大きさを返す"], "引数": {}, "戻り値": {"count": "拒否候補の数"}, "副作用": "なし", "エラー": "なし"} */
    [[nodiscard]] std::size_t rejected_count() const noexcept;

  private:
    std::string key_{};
    std::vector<Move> rejected_{};
};

/* {"責務": "generate_candidates: まるが自分の移動知識だけで候補を作る（合法手生成器は使わない）", "処理": ["1: 盤上の自駒を盤の順（段→筋）に見る", "2: 駒種ごとの歩き方・滑り方で移動先を作り、自駒の上は除く", "3: 成れる駒は成り・不成りの両方を作る", "4: 持ち駒は空きマスすべてへ打つ候補を作る（二歩等は考えない）"], "引数": {"position": "観測局面"}, "戻り値": {"moves": "生成順の候補。違法手を含み得る"}, "副作用": "なし", "エラー": "なし"} */
std::vector<Move> generate_candidates(const Position& position);

/* {"責務": "MaruEngine: まるの決定を Engine の形で提供する。候補生成・局所採点・果物の思考・再試行除外を行う", "フィールド": {"config_": "設定", "retry_": "同じ決定サイクル内の拒否候補", "last_trace_": "直前の決定の記録", "last_key_": "直前の search の局面（SFEN）"}, "補足": "時間制限は v1 では使わない。node_limit は思考予算の上限として使う"} */
class MaruEngine final : public shogi::Engine {
  public:
    /* {"責務": "MaruEngine: 設定を検査して作る", "引数": {"config": "まるの設定"}, "戻り値": {"engine": "作ったエンジン"}, "副作用": "なし", "エラー": "thought_budget・distraction_percent・noise_amplitude が範囲外なら std::invalid_argument"} */
    explicit MaruEngine(MaruConfig config = {});

    /* {"責務": "name: 版付きの名前を返す", "処理": ["1: kAlgorithmVersion を返す"], "引数": {}, "戻り値": {"name": "版付きの名前"}, "副作用": "なし", "エラー": "なし"} */
    [[nodiscard]] std::string name() const override;

    using shogi::Engine::search;

    /* {"責務": "search: 局面から1手を決め、SearchResult にする。候補が無ければ投了を返す", "処理": ["1: decide で決定の記録を作る", "2: 選んだ手を best_move にする", "3: 候補が無ければ action を Resign にする"], "引数": {"position": "観測局面", "limits": "探索の制限（node_limit は予算の上限）"}, "戻り値": {"result": "探索結果"}, "副作用": "直前の記録を更新する", "エラー": "なし"} */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    /* {"責務": "decide: 局面から1手を決め、その全記録を返す", "処理": ["1: 候補を生成する", "2: 拒否済みの候補に印を付け、全て拒否済みなら除外をリセットする", "3: seed で果物の思考の発火を決め、予算を消費する", "4: 残りの予算で候補を生成順に採点する", "5: 最大の合計を選ぶ（同点は先の候補）。採点できなければ先頭の未除外候補"], "引数": {"position": "観測局面", "limits": "探索の制限"}, "戻り値": {"trace": "決定の全記録"}, "副作用": "retry_ を除外リセットする場合がある", "エラー": "なし"} */
    [[nodiscard]] MaruTrace decide(const Position& position, const SearchLimits& limits);

    /* {"責務": "report_rejection: Runtime が拒否した候補を記録し、次の再試行で避けられるようにする", "処理": ["1: retry_ に候補を記録する", "2: 直前の search と同じ局面なら、記録の該当候補を Illegal にする"], "引数": {"position": "拒否された局面", "move": "拒否された候補"}, "戻り値": {}, "副作用": "retry_ と last_trace_ を変更する", "エラー": "なし"} */
    void report_rejection(const Position& position, const Move& move);

    /* {"責務": "report_acceptance: Runtime が受理した候補を直前の記録へ残す", "処理": ["1: 直前の search と同じ局面なら、該当候補を Accepted にする"], "引数": {"position": "提出した局面", "move": "受理された候補"}, "戻り値": {}, "副作用": "last_trace_ を変更する", "エラー": "なし（局面が違えば何もしない）"} */
    void report_acceptance(const Position& position, const Move& move);

    /* {"責務": "last_trace: 直前の決定の記録を返す", "処理": ["1: last_trace_ を返す"], "引数": {}, "戻り値": {"trace": "直前の決定の記録"}, "副作用": "なし", "エラー": "なし"} */
    [[nodiscard]] const MaruTrace& last_trace() const noexcept;

  private:
    /* {"責務": "mark_submission: 直前の記録の候補に提出結果を付ける", "処理": ["1: 局面が直前の search と同じか確かめる", "2: 同じ指し手の候補の submission を更新する"], "引数": {"position": "提出した局面", "move": "提出した候補", "status": "提出結果"}, "戻り値": {}, "副作用": "last_trace_ を変更する", "エラー": "なし"} */
    void mark_submission(const Position& position, const Move& move, SubmissionStatus status);

    std::string last_key_{};
    MaruConfig config_{};
    MaruRetryState retry_{};
    MaruTrace last_trace_{};
};

/* {"責務": "own_piece_taken_event: 相手の指し手で自駒が取られたかを判定し、表示用の出来事を返す", "処理": ["1: 指し手の移動先に maru_color の駒があるか確かめる（打つ手は取らない）", "2: あればOwnPieceTaken を返す"], "引数": {"before": "相手が指す前の局面", "opponent_move": "相手の指し手", "maru_color": "まるの手番の色"}, "戻り値": {"event": "取られた時だけ OwnPieceTaken"}, "副作用": "なし", "エラー": "なし"} */
std::optional<CharacterEvent> own_piece_taken_event(const Position& before, const Move& opponent_move,
                                                    Color maru_color);

/* {"責務": "character_line: 出来事に対応する発話文を返す。presentation 側だけで使い、decision には影響させない", "処理": ["1: 無効なら空を返す", "2: 出来事ごとの文言を返す"], "引数": {"event": "出来事", "presentation_enabled": "発話を出すか"}, "戻り値": {"line": "発話文。無効なら空"}, "副作用": "なし", "エラー": "なし"} */
std::optional<std::string_view> character_line(CharacterEvent event, bool presentation_enabled);

/* {"責務": "reason_line: 理由コードに対応する発話文を返す。presentation 側だけで使い、文言変更が着手を変えない", "処理": ["1: 無効なら空を返す", "2: 理由ごとの文言を返す（理由が無ければ「これなのだ！」）"], "引数": {"reason": "最大寄与の特徴（無ければ空）", "presentation_enabled": "発話を出すか"}, "戻り値": {"line": "発話文。無効なら空"}, "副作用": "なし", "エラー": "なし"} */
std::optional<std::string_view> reason_line(std::optional<FeatureKind> reason, bool presentation_enabled);

/* {"責務": "thought_name: 果物の思考の安定した名前（reason code）を返す", "処理": ["1: 種類ごとの固定名を返す"], "引数": {"kind": "果物の思考の種類"}, "戻り値": {"name": "fruit.apple・fruit.pear・fruit.compare"}, "副作用": "なし", "エラー": "なし"} */
std::string_view thought_name(ThoughtKind kind);

/* {"責務": "MaruPhrases: 理由コードから発話文への対応表。presentation 側が差し替えても decision には影響しない", "フィールド": {"apple": "りんごの思考", "pear": "なしの思考", "compare": "果物を比べる思考", "capture": "取る理由", "promotion": "成る理由", "attack": "攻める理由（揺らぎが最大の時も使う）", "self_loss": "危ない理由", "king_pressure": "敵玉に迫る理由", "abundance": "たくさんある感覚", "scarcity": "少ない感覚", "other": "その他・理由なし"}, "補足": "表示専用。MaruEngine はこの型を受け取らない"} */
struct MaruPhrases {
    std::string apple = "りんごなのだ！";
    std::string pear = "なしもあるのだ！";
    std::string compare = "どっちがおいしいのだ……？";
    std::string capture = "とれるのだ！";
    std::string promotion = "つよくなるのだ！";
    std::string attack = "なんかこれ強そうなのだ！";
    std::string self_loss = "あぶないのだ……";
    std::string king_pressure = "おいつめたのだ！";
    std::string abundance = "歩はたくさんいるのだ！";
    std::string scarcity = "これあんまりいないのだ？";
    std::string other = "これなのだ！";
};

/* {"責務": "present_decision: 決定の記録を読み、果物の思考と選んだ理由を発話文の列にする（presentation hook）", "処理": ["1: 無効なら空を返す", "2: 消費があった果物の思考を順に文言にする", "3: 手を選んでいれば理由の文言を末尾に加える"], "引数": {"trace": "決定の記録（読み取りのみ）", "phrases": "文言の対応表", "presentation_enabled": "発話を出すか"}, "戻り値": {"lines": "発話文の列"}, "副作用": "なし", "エラー": "なし"} */
std::vector<std::string> present_decision(const MaruTrace& trace, const MaruPhrases& phrases,
                                          bool presentation_enabled);

/* {"責務": "game_end_event: 終局の勝者から、まるの勝敗の出来事を返す", "処理": ["1: 勝者がいなければ（引き分け・未終局）空を返す", "2: 勝者がまるの色なら Win、違えば Loss"], "引数": {"winner": "勝者の色（GameOutcome.winner）", "maru_color": "まるの色"}, "戻り値": {"event": "Win・Loss・空"}, "副作用": "なし", "エラー": "なし"} */
std::optional<CharacterEvent> game_end_event(std::optional<Color> winner, Color maru_color);

/* {"責務": "CharacterHook: まるの出来事を受け取る表示側の接続口（#87 の GUI が実装する）", "引数": {"event": "出来事"}, "戻り値": {}} */
using CharacterHook = std::function<void(CharacterEvent)>;

/* {"責務": "replay_character_events: 受理された手の列と勝者から、まるの出来事を順に hook へ渡す", "処理": ["1: 相手の手ごとに自駒の損失を判定する", "2: 局面を1手ずつ進める", "3: 最後に勝敗の出来事を渡す"], "引数": {"initial": "開始局面", "accepted_moves": "受理された手の列", "winner": "勝者の色（無ければ空）", "maru_color": "まるの色", "hook": "出来事の受け口（空なら何もしない）"}, "戻り値": {}, "副作用": "hook を呼ぶ", "エラー": "局面に適用できない手は Position::after_move の例外"} */
void replay_character_events(const Position& initial, const std::vector<Move>& accepted_moves,
                             std::optional<Color> winner, Color maru_color, const CharacterHook& hook);

/* {"責務": "feature_name: 特徴の安定した名前（reason code）を返す", "処理": ["1: 特徴ごとの固定名を返す"], "引数": {"kind": "特徴の種類"}, "戻り値": {"name": "安定した名前"}, "副作用": "なし", "エラー": "なし"} */
std::string_view feature_name(FeatureKind kind);

} // namespace kadoka::obake_maru
