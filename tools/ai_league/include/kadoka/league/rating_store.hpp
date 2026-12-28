#pragma once

#include "kadoka/best/participant_registry.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::league {

// {
//   責務: [GameResult: 先手視点で確定した対局結果を表す]
// }
enum class GameResult { black_win, draw, white_win };

// {
//   責務: [RatingSnapshot: 参加者のGlicko rating、RD（不確実性）、対局数を保持する]
// }
struct RatingSnapshot {
    best::ParticipantId participant;
    double rating = 1500.0;
    double uncertainty = 350.0;
    std::uint64_t games = 0;
};

// v1文書から移行した対局のattempt IDと、条件が記録されていないv1文書のPool ID
inline constexpr std::string_view legacy_attempt_id = "legacy-v1";
inline constexpr std::string_view legacy_rating_pool_id = "legacy-v1-unknown-pool";

// {
//   責務: [RatingPoolConditions: ratingを比較できる対局条件の組を表す]
//   フィールド: [rules_id: 対局規則の識別子] [time_control_config_hash: 持時間方式の設定hash]
//     [resource_config_hash: 計算資源の設定hash] [opening_config_hash: 開始局面集合の設定hash]
// }
struct RatingPoolConditions {
    std::string rules_id;
    std::string time_control_config_hash;
    std::string resource_config_hash;
    std::string opening_config_hash;
};

// {
//   責務: [rating_pool_id: 対局条件からrating PoolのIDを再現可能に計算する]
//   引数: [conditions: Poolを区別する対局条件]
//   戻り値: [sha256:接頭辞付きの小文字hex 64桁]
//   例外: [std::invalid_argument: 空の条件がある、または不正なUTF-8を含む]
// }
[[nodiscard]] std::string rating_pool_id(const RatingPoolConditions& conditions);

// {
//   責務: [GameOutcome: 確定済みの1対局結果を対局ID・attempt ID・Pool IDと共に表す。未決着の対局は入力にしない]
//   フィールド: [match_id: 保存の全期間で一意な対局ID] [attempt_id: 結果を確定した実行の識別子]
//     [pool_id: 対局条件のPool ID] [black: 先手ID] [white: 後手ID] [result: 確定結果]
//   補足: [IDはASCIIの英数字と._:-、1〜128文字。同じmatch_idの再送は内容が同一なら無視し、違えば競合として拒否する]
// }
struct GameOutcome {
    std::string match_id;
    std::string attempt_id;
    std::string pool_id;
    best::ParticipantId black;
    best::ParticipantId white;
    GameResult result = GameResult::draw;
};

// {
//   責務: [CommitStatus: 1件のcommitが新規に適用されたか、同一結果の再送として無視されたかを表す]
// }
enum class CommitStatus { applied, duplicate };

// {
//   責務: [RatingHistoryEntry: 1対局の入力結果と更新後ratingを記録する]
//   フィールド: [match_id: 対局ID] [attempt_id: 確定した実行の識別子] [result_hash: GameOutcome全体の確定結果hash]
// }
struct RatingHistoryEntry {
    std::uint64_t sequence = 0;
    std::string match_id;
    std::string attempt_id;
    std::string result_hash;
    best::ParticipantId black;
    best::ParticipantId white;
    GameResult result = GameResult::draw;
    double black_rating_after = 1500.0;
    double black_uncertainty_after = 350.0;
    double white_rating_after = 1500.0;
    double white_uncertainty_after = 350.0;
};

// {
//   責務: [RatingStore: 1つのPoolの個体ratingと対局IDごとの更新履歴を保持する]
// }
class RatingStore {
  public:
    // {
    //   責務: [RatingStore: Registry内の全参加者を初期ratingで登録する]
    //   引数: [registry: rating対象のParticipantRegistry] [pool_id: このStoreが扱うPool ID]
    //   例外: [std::invalid_argument: IDが不正]
    // }
    RatingStore(const best::ParticipantRegistry& registry, std::string pool_id);

    // {
    //   責務: [RatingStore: ID一覧から初期ratingを構成する]
    //   引数: [participants: rating対象の一意なParticipantId一覧] [pool_id: このStoreが扱うPool ID]
    //   例外: [std::invalid_argument: IDが不正または重複]
    // }
    RatingStore(const std::vector<best::ParticipantId>& participants, std::string pool_id);

    // {
    //   責務: [pool_id: このStoreが扱うPool IDを参照する]
    //   戻り値: [Pool ID]
    // }
    [[nodiscard]] const std::string& pool_id() const noexcept;

    // {
    //   責務: [find: ParticipantIdから最新rating snapshotを検索する]
    //   引数: [participant: 検索する個体ID]
    //   戻り値: [登録済みsnapshot、または未登録ならnullptr]
    // }
    [[nodiscard]] const RatingSnapshot* find(const best::ParticipantId& participant) const noexcept;

    // {
    //   責務: [participants: 登録済みratingを安定ID順で参照する]
    //   戻り値: [ParticipantIdをkeyにしたrating map]
    // }
    [[nodiscard]] const std::map<std::string, RatingSnapshot>& participants() const noexcept;

    // {
    //   責務: [history: 対局IDのcommit順に追加されたrating更新履歴を参照する]
    //   戻り値: [追記専用のrating履歴一覧]
    // }
    [[nodiscard]] const std::vector<RatingHistoryEntry>& history() const noexcept;

    // {
    //   責務: [record_result: 1局を対局IDで冪等にcommitし、新規なら両者のGlicko rating/RDを更新する]
    //   引数: [outcome: 対局ID・attempt ID・Pool ID・先後手・確定結果]
    //   戻り値: [applied: 新規に反映した / duplicate: 同一結果が既にcommit済みで無視した]
    //   例外: [std::invalid_argument: 不正な入力、Poolの不一致、または同じ対局IDで内容が異なる競合]
    //   副作用: [applied の時だけ履歴と対局IDの索引を追加する。例外時は状態を変えない]
    // }
    CommitStatus record_result(const GameOutcome& outcome);

    // {
    //   責務: [record_results: 並列に完了した結果の集合を対局ID順に決定的な順序で一括commitする]
    //   引数: [outcomes: 到着順が不定な確定結果の一覧]
    //   戻り値: [新規に反映された対局数（重複は除く）]
    //   例外: [std::invalid_argument: 1件でも不正または競合があれば全体を拒否する]
    //   処理: [1: 対局IDで安定ソートする 2: 複製を作って順に適用する 3: 全件成功時だけ差し替える]
    // }
    std::size_t record_results(std::vector<GameOutcome> outcomes);

  private:
    std::string pool_id_;
    std::map<std::string, RatingSnapshot> participants_;
    std::vector<RatingHistoryEntry> history_;
    // 対局ID → 確定結果hash。同一対局IDの二重適用と競合を検出するための索引
    std::map<std::string, std::string> committed_results_;
};

// {
//   責務: [game_result_hash: 対局ID・attempt ID・Pool ID・先後手・結果から確定結果のSHA-256 hashを計算する]
//   引数: [outcome: hashの対象となる確定結果]
//   戻り値: [sha256:接頭辞付きの小文字hex 64桁]
//   例外: [std::invalid_argument: 各種IDが不正な場合]
// }
[[nodiscard]] std::string game_result_hash(const GameOutcome& outcome);

// {
//   責務: [serialize_rating_store: snapshotと再生可能な対局履歴をversion付き形式へ変換する]
//   引数: [store: 保存するRatingStore]
//   戻り値: [UTF-8のkadoka.rating_store.v2文書]
// }
[[nodiscard]] std::string serialize_rating_store(const RatingStore& store);

// {
//   責務: [deserialize_rating_store: participant一覧と結果履歴からratingを再計算して復元する]
//   引数: [serialized: 読み込むrating文書（v2、またはv1からの移行読み込み）]
//     [legacy_pool_id: 条件を持たないv1文書に割り当てるPool ID。v2では使わない]
//   戻り値: [復元したRatingStore]
//   例外: [std::runtime_error: 保存形式または保存内容が不正（重複する対局IDを含む）]
//   補足: [v1には対局IDとattempt IDが無いため、移行用IDを付けて読み込む（#546）]
// }
[[nodiscard]] RatingStore deserialize_rating_store(std::string_view serialized,
                                                   std::string_view legacy_pool_id = legacy_rating_pool_id);

} // namespace kadoka::league
