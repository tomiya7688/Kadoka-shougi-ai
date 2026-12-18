#pragma once

#include "kadoka/ai_package/preset_manifest.hpp"
#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/episodic/episodic_memory.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::episodic::shogi {

// {
//   責務: [kShogiEmbeddingDim: 将棋局面の埋め込みの次元を定める],
//   処理: [],
//   値: [盤上の色別占有 162 + 持ち駒の色別・種類別 14 + 盤上の色別駒種 28 + 手番 1 = 205],
//   補足: [手作りの埋め込み。学習された埋め込みは #498 の学習器で置き換える]
// }
inline constexpr std::size_t kShogiEmbeddingDim = 205;

// {
//   責務: [encode_position: 将棋局面を、単位長に正規化する前の手作り埋め込みへ変換する],
//   処理: [
//     1: 盤の各マスの先手・後手の占有を並べる,
//     2: 持ち駒の数を色・種類ごとに並べる,
//     3: 盤上の駒種を色ごとに数えて並べる,
//     4: 手番を1か0で加える
//   ],
//   引数: [position: 局面（変更しない）],
//   戻り値: [埋め込み（次元 kShogiEmbeddingDim、未正規化）],
//   副作用: [なし]
// }
std::vector<float> encode_position(const kadoka::shogi::Position& position);

// {
//   責務: [position_key: 局面の完全一致用ハッシュ（FNV-1a、SFEN 文字列）を返す],
//   処理: [1: SFEN を作る] [2: FNV-1a で 64 ビットにする],
//   引数: [position: 局面],
//   戻り値: [局面ハッシュ],
//   副作用: [なし]
// }
std::uint64_t position_key(const kadoka::shogi::Position& position);

// {
//   責務: [action_id: 着手を一意な整数へ変換する（経験の合法手・着手の表現）],
//   処理: [1: 移動元（打ちは専用の値）・移動先・成り・打つ駒を混ぜる],
//   引数: [move: 着手],
//   戻り値: [着手番号（同じ着手なら同じ値、異なる着手なら異なる値）],
//   副作用: [なし]
// }
std::uint32_t action_id(const kadoka::shogi::Move& move);

// {
//   責務: [legal_action_ids: 局面の合法手を、昇順・重複なしの着手番号で返す],
//   処理: [1: 合法手を生成する] [2: 着手番号へ変換して並べ、重複を除く],
//   引数: [position: 局面],
//   戻り値: [着手番号の一覧],
//   副作用: [なし]
// }
std::vector<std::uint32_t> legal_action_ids(const kadoka::shogi::Position& position);

// {
//   責務: [make_memory_entry: 局面と指された手と結果から、経験の下書きを作る（重要度は Writer が決める）],
//   処理: [1: 埋め込み・局面ハッシュ・合法手・着手を求める] [2: 結果を手番側の視点で設定する],
//   引数: [position: 指される前の局面] [played: 指された手] [result: 手番側から見た結果 [-1, 1]] [parent_game_id: 親棋譜の番号] [model_version: 作った AI の版],
//   戻り値: [経験（id は未設定）],
//   副作用: [なし],
//   エラー: [合法手に無い着手は std::invalid_argument]
// }
MemoryEntry make_memory_entry(const kadoka::shogi::Position& position, const kadoka::shogi::Move& played, double result,
                              std::uint64_t parent_game_id, std::uint32_t model_version);

// {
//   責務: [AdvisorConfig: 根の助言に使う検索と融合の設定を保持する],
//   フィールド: [
//     top_k: 検索する経験の件数,
//     nprobe: 近似索引で探す分割数（索引が無ければ全件走査）,
//     current_model_version: 現在の AI の版（古さの判定に使う）,
//     validator: 検証の閾値,
//     fusion: 融合の上限,
//     budget: 検索の予算（締切と経過と索引の有無）,
//     filter: 検索の条件（対局時は隠し情報を含めない）
//   ]
// }
struct AdvisorConfig {
    std::size_t top_k = 8;
    std::size_t nprobe = 4;
    std::uint32_t current_model_version = 1;
    ValidatorConfig validator{};
    FusionConfig fusion{};
    // 既定の締切は 9.14 ms。実測（助言の時間の p99 4.57 ms の2倍）から決めた。50 ms は p99 の約11倍で余裕が大きすぎるため退けた（#314）
    RetrievalBudget budget{9.14, 0.0, true};
    RetrievalFilter filter{};
    // 採用された手に与える根の延長（手数）。0 なら延長しない（検査用）
    int extension_plies = 1;
};

// {
//   責務: [RootAdvice: 1局面に対する助言の結果を保持する],
//   フィールド: [
//     used_memory: 検証を通った経験を根の延長に使ったか,
//     reason: 使わなかった理由（使った時は空）。plan_retrieval の理由または fallback_reason,
//     accepted: 検証を通った経験の数,
//     root_extension: SearchOptions::root_extension へ渡す関数（使わない時は空）,
//     extended_moves: 延長を与えた着手番号の一覧（監査用）
//   ]
// }
struct RootAdvice {
    bool used_memory = false;
    std::string reason;
    std::size_t accepted = 0;
    // 検索で得た経験の件数（検証の前）。候補があるのに採用されなかった場合の切り分けに使う
    std::size_t hits = 0;
    // 採用された経験の番号と着手番号。対局後のエントリごとの有益・有害の記録に使う
    std::vector<std::pair<std::uint64_t, std::uint32_t>> accepted_entries;
    std::function<int(const kadoka::shogi::Move&)> root_extension{};
    std::vector<std::uint32_t> extended_moves;
};

// {
//   責務: [MemoryRootAdvisor: 経験を検索・検証・融合し、探索の根の手に延長を与える助言を作る],
//   処理: [
//     1: 予算から検索の計画を決める（省略なら基本探索へ戻す）,
//     2: 局面の埋め込みで近傍の経験を検索する,
//     3: 各経験を現局面で検証し、採用されたものを融合する,
//     4: 融合で確率が上がった合法手に根の延長を1手与える
//   ],
//   フィールド: [store_: 参照する経験の記憶（呼び出し中に寿命が尽きないこと）, config_: 設定]
// }
class MemoryRootAdvisor {
  public:
    // {
    //   責務: [MemoryRootAdvisor: 記憶と設定を受け取って助言器を作る],
    //   引数: [store: 参照する経験の記憶] [config: 設定],
    //   戻り値: [なし],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    MemoryRootAdvisor(const EpisodicMemoryStore& store, AdvisorConfig config);

    // {
    //   責務: [advise: 局面に対する根の助言を作る],
    //   処理: [1: 計画が検索しないなら理由つきで空の助言を返す] [2: 検索・検証・融合を行う] [3: 延長の関数を作る],
    //   引数: [position: 局面],
    //   戻り値: [助言。使わない時は used_memory が false で root_extension は空],
    //   副作用: [なし],
    //   エラー: [形式違反は std::invalid_argument]
    // }
    [[nodiscard]] RootAdvice advise(const kadoka::shogi::Position& position) const;

  private:
    const EpisodicMemoryStore& store_;
    AdvisorConfig config_;
};

// {
//   責務: [SelfPlayer: 探索で手を選ぶ対局者の設定を保持する],
//   フィールド: [advisor: 根の助言器（空なら記憶を使わない基本探索）, node_limit: 1手あたりのノード上限, max_depth: 探索の深さ]
// }
struct SelfPlayer {
    const MemoryRootAdvisor* advisor = nullptr;
    std::int64_t node_limit = 1000;
    int max_depth = 3;
};

// {
//   責務: [PlayedMove: 対局で指された1手の記録を保持する],
//   フィールド: [before: 指す前の局面, move: 指された手, mover: 指した側, used_memory: その手の判断で記憶を使ったか, nodes: 探索したノード数, accepted: 検証を通った経験の数]
// }
struct PlayedMove {
    kadoka::shogi::Position before;
    kadoka::shogi::Move move;
    kadoka::shogi::Color mover = kadoka::shogi::Color::Black;
    bool used_memory = false;
    std::uint64_t nodes = 0;
    std::size_t accepted = 0;
    std::size_t hits = 0;
    std::vector<std::pair<std::uint64_t, std::uint32_t>> accepted_entries;
};

// {
//   責務: [GameRecord: 1局の結果と、指された手の一覧を保持する],
//   フィールド: [
//     winner: 勝者（引き分けなら空）, plies: 指された手の一覧, reason: 終局理由
//   ]
// }
struct GameRecord {
    std::optional<kadoka::shogi::Color> winner{};
    std::vector<PlayedMove> plies;
    std::string reason;
};

// {
//   責務: [play_game: 開始局面から、2人の対局者で1局を指し切る],
//   処理: [
//     1: 開始局面から、両者の探索で手を交互に選ぶ,
//     2: 詰み・指す手が無い・千日手・手数上限で終局を判定する,
//     3: 指した手を記録する
//   ],
//   引数: [start: 開始局面] [black: 先手の設定] [white: 後手の設定] [max_plies: 手数上限],
//   戻り値: [対局記録],
//   副作用: [なし],
//   エラー: [探索の設定が不正なら std::invalid_argument]
// }
GameRecord play_game(const kadoka::shogi::Position& start, const SelfPlayer& black, const SelfPlayer& white,
                     std::size_t max_plies);

// {
//   責務: [write_memory: 対局の各局面を、重要度の基準で選んで記憶へ書く（Memory Writer）],
//   処理: [
//     1: 各手の経験の下書きを作る,
//     2: 既存の記憶での最も近い経験との類似度から、新奇性・被覆・冗長を求める,
//     3: 重大さを結果から決め、重要度を求める,
//     4: 保存の基準以上の経験だけを追加する
//   ],
//   引数: [store: 書き込み先] [game: 対局記録] [parent_game_id: 親棋譜の番号] [model_version: 作った AI の版] [keep_threshold: 保存する重要度の下限 [0, 1]],
//   戻り値: [保存した件数],
//   副作用: [store を変更する],
//   エラー: [閾値が範囲外なら std::invalid_argument]
// }
std::size_t write_memory(EpisodicMemoryStore& store, const GameRecord& game, std::uint64_t parent_game_id,
                         std::uint32_t model_version, double keep_threshold);

// {
//   責務: [make_shogi_preset_manifest: 本AIの Episodic Memory を Preset manifest（#302 の契約）として表す],
//   処理: [1: 識別子・版・対応ゲーム・必要機能・学習の扱い・既定値を設定する],
//   引数: [],
//   戻り値: [Preset manifest。validate_preset_manifest の問題一覧は空であること],
//   副作用: [なし]
// }
kadoka::shogi::ai_package::PresetManifest make_shogi_preset_manifest();

} // namespace kadoka::episodic::shogi
