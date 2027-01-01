#pragma once

/* {"責務": "ピピ、ガガガ...ポカン（#314）の経験記憶を提供する。過去の局面の経験を記憶に書き、現在局面に近い経験を完全一致と近似一致で検索し、合法性と信頼度で検証した票だけを基準探索（Base）の手に融合する。検索できない時は必ず Base の手へ戻る", "依存": ["kadoka_shogi_core（局面・合法手・USI変換）", "kadoka_shogi_alpha_beta（Base の αβ 探索と評価関数）"]} */

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::episodic_memory {

/* {"責務": "kEncoderVersion: 局面埋め込みの版。埋め込みの計算方法を変えたら上げる。古い版の記憶は検索されず、migrate_embeddings で再計算する", "補足": "v1 は手作りの特徴量（駒字の数・段ごとの駒数・手番）。学習済みエンコーダは未実装（#314 の残り）"} */
inline constexpr int kEncoderVersion = 1;

/* {"責務": "kEmbeddingDim: encode_position_v1 の次元数（駒字の数52・段ごとの駒数9・手番1の合計）", "補足": "手番は先手（b）なら1、後手（w）なら0"} */
inline constexpr std::size_t kEmbeddingDim = 62;

/* {"責務": "Visibility: 記憶の情報が推論時に使える（deploy-time accessible）か、隠し情報を含むかを表す", "値": {"DeployAccessible": "推論時に利用できる情報だけから作った", "HiddenInformation": "推論時に使えない隠し情報を含む（deploy-only の索引へは入れない）"}} */
enum class Visibility {
    DeployAccessible,
    HiddenInformation,
};

/* {"責務": "Budget: メモリの大きさの段階（Tiny / Standard / Strong / Experimental）を表す", "値": {"Tiny": "小さい記憶", "Standard": "標準", "Strong": "大きい記憶", "Experimental": "実験用の最大"}} */
enum class Budget {
    Tiny,
    Standard,
    Strong,
    Experimental,
};

/* {"責務": "Outcome: 検索された記憶を使った結果が役に立ったか害になったかを表す（positive / negative retrieval の記録）", "値": {"Helped": "使った結果が改善した", "Harmed": "使った結果が誤誘導した"}} */
enum class Outcome {
    Helped,
    Harmed,
};

/* {"責務": "MemoryEntry: 1つの経験（局面・履歴・埋め込み・候補・結果・由来・有用性の履歴）を保持する", "フィールド": {"game": "ゲーム名（既定 shogi）", "state_key": "手数を除いた局面のキー（sfen の先頭3欄）", "history_key": "経路（履歴）の文脈。無ければ空", "embedding": "局面埋め込み", "embedding_version": "埋め込みの版", "legal_actions": "保存時の合法手（USI）", "played_action": "実際に指した手（USI）", "candidate_actions": "候補手（USI）", "final_result": "+1 指した側が良い結果、0 不明・引き分け、-1 悪い結果", "source_game": "由来の対局ID（近傍漏洩の防止に使う）", "created_seq": "作成順の連番（古さの判定に使う）", "model_version": "作った時のモデルの版", "visibility": "推論時に利用可能か", "confidence": "由来の信頼度（0以上1以下）", "tags": "戦術・戦略のタグ", "helpful": "役に立った回数", "harmful": "害になった回数"}, "補足": "ゲーム固有でない項目は空または既定値のままにする（nullable の代わり）"} */
struct MemoryEntry {
    std::string game = "shogi";
    std::string state_key;
    std::string history_key;
    std::vector<float> embedding;
    int embedding_version = kEncoderVersion;
    std::vector<std::string> legal_actions;
    std::string played_action;
    std::vector<std::string> candidate_actions;
    int final_result = 0;
    std::string source_game;
    std::int64_t created_seq = 0;
    std::string model_version;
    Visibility visibility = Visibility::DeployAccessible;
    double confidence = 1.0;
    std::vector<std::string> tags;
    int helpful = 0;
    int harmful = 0;
};

/* {"責務": "WriterSignals: 記憶に書くかを決める6つの信号（すべて0以上1以下）を保持する", "フィールド": {"novelty": "既存の記憶との違いの大きさ", "future_usefulness": "将来役立つと見込まれる度合い", "severity": "失敗・成功の重大さ", "uncertainty": "探索結果の不確かさ", "coverage": "既存の記憶がこの局面をどれだけ覆っているか（高いほど書く必要は小さい）", "redundancy": "既存の記憶と重複している度合い"}} */
struct WriterSignals {
    double novelty = 0.0;
    double future_usefulness = 0.0;
    double severity = 0.0;
    double uncertainty = 0.0;
    double coverage = 0.0;
    double redundancy = 0.0;
};

/* {"責務": "WriterConfig: 重要度の重みと書き込みの閾値を保持する（値は #314 の仮の値。リーグ結果を見て人が書き換える。自動では更新しない）", "フィールド": {"write_threshold": "重要度がこれ以上なら書く"}} */
struct WriterConfig {
    double w_novelty = 0.25;       // #314 仮の値
    double w_future = 0.25;        // #314 仮の値
    double w_severity = 0.15;      // #314 仮の値
    double w_uncertainty = 0.15;   // #314 仮の値
    double w_coverage = 0.10;      // #314 仮の値（1 - coverage を使う）
    double w_redundancy = 0.30;    // #314 仮の値（減点）
    double write_threshold = 0.30; // #314 仮の値
};

/* {"責務": "Retrieved: 検索で得た1件の記憶と、その類似度・完全一致の有無を保持する", "フィールド": {"entry": "記憶の写し", "similarity": "類似度（-1以上1以下。完全一致は1）", "exact": "状態キーが完全一致したならtrue", "index": "検索時の格納位置（記憶の追加・削除で変わる）"}} */
struct Retrieved {
    MemoryEntry entry{};
    double similarity = 0.0;
    bool exact = false;
    std::size_t index = 0;
};

/* {"責務": "QueryOptions: 検索の条件（ゲーム・除外する由来・件数・閾値・古さ・版）を保持する", "フィールド": {"game": "検索するゲーム名", "exclude_source_game": "この由来の記憶を除く（自己対局の漏洩防止。空なら除かない）", "history_key": "現在の経路の文脈", "model_version": "現在のモデルの版（違えば古いとして減衰）", "now_seq": "現在の連番（max_age との比較に使う）", "top_k": "返す件数（1以上）", "min_similarity": "近似一致の下限（完全一致には適用しない）", "max_age": "これを超えて古い記憶は減衰する連番の差", "hot_only": "新しい順の hot_window 件だけを検索する（縮退用）", "hot_window": "hot_only の対象件数", "embedding_version": "検索する埋め込みの版"}} */
struct QueryOptions {
    std::string game = "shogi";
    std::string exclude_source_game;
    std::string history_key;
    std::string model_version;
    std::int64_t now_seq = 0;
    std::size_t top_k = 8;          // #314 仮の値
    double min_similarity = 0.90;   // #314 仮の値
    std::int64_t max_age = 1000000; // #314 仮の値
    bool hot_only = false;
    std::size_t hot_window = 64; // #314 仮の値
    int embedding_version = kEncoderVersion;
};

/* {"責務": "ValidatorConfig: 検証で寄与を減衰させる係数と、寄与を0にする下限を保持する（#314 の仮の値。リーグ結果を見て人が書き換える）", "フィールド": {"min_contribution": "絶対値がこれ未満の票は0として捨てる", "history_mismatch_factor": "経路の文脈が違う時の乗数", "stale_factor": "モデルの版が違う・古すぎる時の乗数"}} */
struct ValidatorConfig {
    double min_contribution = 0.20;        // #314 仮の値
    double history_mismatch_factor = 0.70; // #314 仮の値
    double stale_factor = 0.50;            // #314 仮の値
};

/* {"責務": "Vote: 現在局面の1手に対する記憶の票（正は推奨、負は回避）を保持する", "フィールド": {"move_usi": "対象の手（USI）", "contribution": "寄与（-1以上1以下。正は推奨、負は回避）", "support_count": "票を入れた記憶の数"}} */
struct Vote {
    std::string move_usi;
    double contribution = 0.0;
    std::size_t support_count = 0;
};

/* {"責務": "FusionConfig: 記憶の票を基準探索の手へ融合する時の係数（cp）と、基準手からの許容差を保持する（#314 の仮の値。リーグ結果を見て人が書き換える。自動では更新しない）", "フィールド": {"bonus_cp": "寄与1の票が加える点（cp）", "guard_cp": "1手読みの評価が基準手よりこれ以上悪い手は採用しない（汚染された記憶による大きな損失を防ぐ）"}} */
struct FusionConfig {
    int bonus_cp = 150; // #314 仮の値
    int guard_cp = 200; // #314 仮の値
};

/* {"責務": "AdoptionGate: 記憶あり方式を採用する条件（対局数と得点率の差）を保持する（#314 の仮の値）", "フィールド": {"min_games": "判定に必要な最小の対局数", "min_score_margin": "得点率（勝ち＋引き分けの半分）の、基準からの最小の上積み"}} */
struct AdoptionGate {
    std::size_t min_games = 400;    // #314 仮の値
    double min_score_margin = 0.02; // #314 仮の値
};

/* {"責務": "AbSummary: 同一計算量での Base と Base+Retrieval の対局結果（記憶あり側から見た勝ち・負け・引き分け）を保持する", "フィールド": {"base_wins": "Base が勝った数", "retrieval_wins": "Base+Retrieval が勝った数", "draws": "引き分けの数"}} */
struct AbSummary {
    std::size_t base_wins = 0;
    std::size_t retrieval_wins = 0;
    std::size_t draws = 0;
};

/* {"責務": "Degradation: 時間（ノード予算）に応じた検索の縮退段階を表す", "値": {"Full": "通常の検索", "ReducedTopK": "件数を半分にする", "HotOnly": "新しい記憶だけを検索する", "Off": "検索せず Base の手を返す"}} */
enum class Degradation {
    Full,
    ReducedTopK,
    HotOnly,
    Off,
};

/* {"責務": "DecisionReason: 最終的な手をどう決めたかの理由を表す", "値": {"NoLegalMove": "合法手が無い", "IndexUnavailable": "索引が使えない、または検索で例外が出たので Base に戻した", "Deadline": "ノード予算が足りず検索を止めたので Base に戻した", "NoVotes": "検証を通った票が無いので Base の手にした", "BaseKept": "票はあったが Base の手を維持した", "MemoryAdopted": "票により Base と異なる手を採用した"}} */
enum class DecisionReason {
    NoLegalMove,
    IndexUnavailable,
    Deadline,
    NoVotes,
    BaseKept,
    MemoryAdopted,
};

/* {"責務": "DecisionOptions: 1手を決める時の設定（Base の深さ、検索の予算、検証・融合の係数）を保持する", "フィールド": {"base_depth": "Base の αβ 探索の深さ", "base_node_limit": "Base の探索ノード上限", "node_budget": "時間上限の代わりに使う決定的なノード予算（縮退の段階を決める）", "index_available": "索引が使えるならtrue（false なら検索せず Base）", "query": "検索の条件", "validator": "検証の係数", "fusion": "融合の係数"}} */
struct DecisionOptions {
    int base_depth = 3;                    // #314 仮の値
    std::int64_t base_node_limit = 200000; // #314 仮の値
    std::int64_t node_budget = 1000000;    // #314 仮の値
    bool index_available = true;
    QueryOptions query{};
    ValidatorConfig validator{};
    FusionConfig fusion{};
};

/* {"責務": "Decision: 1手の決定結果と、その理由・票・縮退段階の記録を保持する", "フィールド": {"move": "選んだ手（合法手が無ければ空）", "move_usi": "選んだ手のUSI", "base_usi": "Base の手のUSI", "reason": "決めた理由", "degradation": "縮退段階", "retrieved_count": "検索で得た件数", "votes": "検証を通った票"}} */
struct Decision {
    std::optional<shogi::Move> move{};
    std::string move_usi;
    std::string base_usi;
    DecisionReason reason = DecisionReason::NoLegalMove;
    Degradation degradation = Degradation::Full;
    std::size_t retrieved_count = 0;
    std::vector<Vote> votes{};
};

/* {"責務": "ExpertReport: メリースライム（#16）の Memory / Retrieval Expert への返却内容を保持する", "フィールド": {"candidate_moves": "寄与の大きい順の推奨手（USI）", "memory_value": "最大の正の寄与", "retrieval_confidence": "検索された記憶の最大の類似度", "novelty": "1 - 最大の類似度（検索が無ければ1）", "motifs": "検索された記憶のタグ（重複を除く）", "estimated_gain_cp": "最大の正の寄与に bonus_cp を掛けた見込みの得点（cp）"}} */
struct ExpertReport {
    std::vector<std::string> candidate_moves{};
    double memory_value = 0.0;
    double retrieval_confidence = 0.0;
    double novelty = 1.0;
    std::vector<std::string> motifs{};
    double estimated_gain_cp = 0.0;
};

/* {"責務": "capacity_of: メモリの段階ごとの最大件数を返す", "処理": ["1: 段階を件数へ対応づける"], "引数": {"budget": "メモリの段階"}, "戻り値": {"capacity": "最大件数（Tiny 1024 / Standard 65536 / Strong 1048576 / Experimental 4194304。#314 の仮の値で、RAM・VRAM での実測はしていない）"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] std::size_t capacity_of(Budget budget);

/* {"責務": "encode_position_v1: sfen から v1 の局面埋め込み（単位ベクトル）を作る。駒字の数・段ごとの駒数・手番を使う", "処理": ["1: sfen の先頭の sfen 接頭辞を除く", "2: 盤面欄と手番欄を読む", "3: 駒字（大文字は先手、小文字は後手）の数と持ち駒の字数を数える", "4: 段ごとの駒数を数える", "5: 手番を1つの値にする", "6: L2 ノルムで割る"], "引数": {"sfen": "sfen 文字列"}, "戻り値": {"embedding": "kEmbeddingDim 次元の単位ベクトル（駒が無ければ零ベクトル）"}, "副作用": "なし", "エラー": "空、盤面の段が9でない、手番が b / w でないならinvalid_argument"} */
[[nodiscard]] std::vector<float> encode_position_v1(const std::string& sfen);

/* {"責務": "state_key_of: 局面の手数を除いた状態キーを返す（完全一致の判定に使う）", "処理": ["1: to_sfen の出力から先頭の sfen 接頭辞を除く", "2: 3つ目の空白より後（手数）を除く"], "引数": {"position": "局面（変更しない）"}, "戻り値": {"key": "状態キー"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] std::string state_key_of(const shogi::Position& position);

/* {"責務": "make_entry: 局面と結果から記憶の1件を作る（埋め込み・状態キー・合法手を含む）", "処理": ["1: 状態キーと v1 埋め込みを作る", "2: 局面の合法手をUSIにする", "3: 引数の結果と由来を入れる"], "引数": {"position": "保存する局面", "played_usi": "指した手（USI）", "candidate_usi": "候補手（USI）", "final_result": "+1 / 0 / -1", "source_game": "由来の対局ID", "created_seq": "作成順の連番", "model_version": "モデルの版", "confidence": "由来の信頼度"}, "戻り値": {"entry": "作った記憶"}, "副作用": "なし", "エラー": "encode_position_v1 と同じ条件でinvalid_argument"} */
[[nodiscard]] MemoryEntry make_entry(const shogi::Position& position, const std::string& played_usi,
                                     const std::vector<std::string>& candidate_usi, int final_result,
                                     const std::string& source_game, std::int64_t created_seq,
                                     const std::string& model_version, double confidence);

/* {"責務": "importance_score: 6つの信号から重要度（0以上1以下）を求める。重要度 = 重み付き和（novelty・future・severity・uncertainty・1-coverage）- 重み × redundancy", "処理": ["1: 正の信号の重み付き和を求める", "2: redundancy の減点を引く", "3: 0以上1以下に収める"], "引数": {"signals": "信号", "config": "重みと閾値"}, "戻り値": {"score": "重要度"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] double importance_score(const WriterSignals& signals, const WriterConfig& config);

/* {"責務": "should_write: 重要度が閾値以上なら記憶に書くと決める（Memory Writer）", "処理": ["1: importance_score を求める", "2: 閾値以上か比べる"], "引数": {"signals": "信号", "config": "重みと閾値"}, "戻り値": {"write": "書くならtrue"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] bool should_write(const WriterSignals& signals, const WriterConfig& config);

/* {"責務": "validate_votes: 検索結果を現在局面で検証し、手ごとの票にまとめる（Retrieval Validator）", "処理": ["1: 結果が +1 の記憶は推奨、-1 の記憶は回避として扱い、0 は捨てる", "2: 指した手が現在局面の合法手でなければ捨てる", "3: 類似度・経路の一致・由来の有用性・版の古さで寄与を減衰する", "4: 手ごとに寄与を合計し、検索結果の件数で割って一致度を反映する", "5: 絶対値が min_contribution 未満の票は捨てる"], "引数": {"position": "現在の局面", "retrieved": "検索結果", "query": "検索の条件（経路・版・連番の比較に使う）", "config": "検証の係数"}, "戻り値": {"votes": "寄与の絶対値の大きい順の票"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] std::vector<Vote> validate_votes(const shogi::Position& position, const std::vector<Retrieved>& retrieved,
                                               const QueryOptions& query, const ValidatorConfig& config);

/* {"責務": "EpisodicStore: 経験の記憶を保持し、完全一致と近似一致で検索する索引。隠し情報の混入を防ぎ、容量を超えたら有用性の低い記憶を捨てる", "処理": ["1: 追加時に隠し情報を拒否し、容量を超えたら有用性が最も低い記憶を1件捨てる", "2: 検索時は同じゲーム・推論時に利用可能・版が一致・除外対象でない記憶だけを見る", "3: 完全一致を優先し、近似一致は類似度の下限で切る"], "フィールド": {"entries_": "記憶の列（追加順）", "budget_": "メモリの段階", "deploy_only_": "隠し情報を拒否するならtrue"}} */
class EpisodicStore {
  public:
    /* {"責務": "EpisodicStore: 段階と隠し情報の扱いを決めて空の索引を作る", "引数": {"budget": "メモリの段階", "deploy_only": "trueなら隠し情報を含む記憶を拒否する"}, "戻り値": {"store": "作った索引"}, "副作用": "なし", "エラー": "なし"} */
    explicit EpisodicStore(Budget budget = Budget::Standard, bool deploy_only = true);

    /* {"責務": "add: 記憶を1件追加する。容量を超えたら有用性が最も低い記憶を1件捨てる", "処理": ["1: deploy_only で隠し情報なら拒否する", "2: 末尾に追加する", "3: 容量を超えたら有用性（helpful+1）/（helpful+harmful+2）が最小、同点なら古い記憶を捨てる"], "引数": {"entry": "追加する記憶"}, "戻り値": {}, "副作用": "索引の内容が変わる（格納位置も変わる）", "エラー": "隠し情報を deploy-only の索引へ入れるとinvalid_argument"} */
    void add(MemoryEntry entry);

    /* {"責務": "query: 現在局面に関係する記憶を検索する（完全一致と近似一致）", "処理": ["1: top_k が0ならエラー", "2: 条件に合う記憶を選ぶ（hot_only なら新しい hot_window 件だけ）", "3: 状態キーが一致したものは完全一致（類似度1）、他は埋め込みの cosine を求め min_similarity 未満を捨てる", "4: 完全一致・類似度の高い順に top_k 件返す"], "引数": {"position": "現在の局面", "options": "検索の条件"}, "戻り値": {"found": "検索結果"}, "副作用": "なし", "エラー": "top_k が0ならinvalid_argument"} */
    [[nodiscard]] std::vector<Retrieved> query(const shogi::Position& position, const QueryOptions& options) const;

    /* {"責務": "record_outcome: 記憶を使った結果を記録する（positive / negative retrieval の有用性履歴）", "処理": ["1: 格納位置を確かめる", "2: Helped なら helpful を、Harmed なら harmful を1増やす"], "引数": {"index": "格納位置", "outcome": "結果"}, "戻り値": {}, "副作用": "記憶の有用性履歴が変わる", "エラー": "索引が範囲外ならout_of_range"} */
    void record_outcome(std::size_t index, Outcome outcome);

    /* {"責務": "migrate_embeddings: 古い版の埋め込みを現在の版で再計算する（版の移行）", "処理": ["1: 目的の版が既知か確かめる", "2: 版が違う記憶の状態キーから埋め込みを作り直す", "3: 版を上げる"], "引数": {"target_version": "移行先の版（kEncoderVersion のみ）"}, "戻り値": {"migrated": "再計算した件数"}, "副作用": "埋め込みと版が変わる", "エラー": "未知の版はinvalid_argument"} */
    std::size_t migrate_embeddings(int target_version);

    /* {"責務": "negative_examples: 害になった回数が役に立った回数を上回る記憶の格納位置を返す（何を検索してはいけないかの学習対象）", "処理": ["1: harmful > helpful の記憶の位置を集める"], "引数": {}, "戻り値": {"indices": "格納位置の列"}, "副作用": "なし", "エラー": "なし"} */
    [[nodiscard]] std::vector<std::size_t> negative_examples() const;

    /* {"責務": "size: 記憶の件数を返す", "引数": {}, "戻り値": {"size": "件数"}, "副作用": "なし", "エラー": "なし"} */
    [[nodiscard]] std::size_t size() const noexcept;

    /* {"責務": "at: 格納位置の記憶を返す", "引数": {"index": "格納位置"}, "戻り値": {"entry": "記憶（参照）"}, "副作用": "なし", "エラー": "範囲外ならout_of_range"} */
    [[nodiscard]] const MemoryEntry& at(std::size_t index) const;

  private:
    std::vector<MemoryEntry> entries_;
    Budget budget_;
    bool deploy_only_;
};

/* {"責務": "adopt_retrieval: 記憶あり方式を採用してよいかを、対局数と得点率の差で判定する（採用は人が決める。自動では切り替えない）", "処理": ["1: 対局数が min_games 未満なら採用しない", "2: 得点率（勝ち＋引き分けの半分）の差（記憶あり − Base）が min_score_margin 以上なら採用する"], "引数": {"summary": "対局結果", "gate": "採用条件"}, "戻り値": {"adopt": "採用してよいならtrue"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] bool adopt_retrieval(const AbSummary& summary, const AdoptionGate& gate);

/* {"責務": "choose_move: 現在局面の手を決める。Base の αβ 探索を必ず行い、検索が使えて予算があれば記憶の票を1手読みの評価へ融合する", "処理": ["1: 設定を検証する", "2: Base の αβ 探索で最善手を求める（合法手が無ければ終わる）", "3: 索引が使えず、予算が足りなければ Base の手を返す", "4: 検索と検証で票を得る。票が無ければ Base の手", "5: 票のある手と Base の手だけを、1手読みの評価に寄与を加えて比べる。基準手より guard_cp 以上悪い手は採らない", "6: 検索で例外が出たら Base の手に戻す"], "引数": {"position": "現在の局面（変更しない）", "store": "記憶の索引（変更しない）", "options": "決定の設定"}, "戻り値": {"decision": "決定結果と理由"}, "副作用": "なし", "エラー": "base_depth・base_node_limit・node_budgetが不正ならinvalid_argument"} */
[[nodiscard]] Decision choose_move(const shogi::Position& position, const EpisodicStore& store,
                                   const DecisionOptions& options);

/* {"責務": "build_expert_report: 票と検索結果からメリースライムの Memory Expert への返却内容を作る", "処理": ["1: 寄与の大きい順の推奨手を並べる", "2: 最大の正の寄与と、検索の最大の類似度を求める", "3: 新規性（1 - 最大類似度）と見込みの得点を求める", "4: 検索された記憶のタグを重複なしで集める"], "引数": {"votes": "票", "retrieved": "検索結果", "bonus_cp": "寄与1の票が加える点（cp）"}, "戻り値": {"report": "返却内容"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] ExpertReport build_expert_report(const std::vector<Vote>& votes, const std::vector<Retrieved>& retrieved,
                                               int bonus_cp);

} // namespace kadoka::episodic_memory
