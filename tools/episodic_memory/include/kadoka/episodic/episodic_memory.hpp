#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace kadoka::episodic {

// {
//   責務: [Visibility: 経験を、対局時に参照してよい情報かどうかで分ける],
//   処理: [],
//   値: [DeployAccessible: 対局時に利用可能な情報だけから作られた経験, PrivateOnly: 隠し情報を含むため学習専用の経験],
//   補足: [PrivateOnly は対局時の検索から必ず除外する（隠し情報の漏洩防止）]
// }
enum class Visibility : std::uint8_t {
    DeployAccessible,
    PrivateOnly,
};

// {
//   責務: [MemoryEntry: 1局面・1着手の経験を、検索・検証・融合に必要な文脈つきで保持する],
//   フィールド: [
//     id: 店内で一意な番号（store が付与する）,
//     game: ゲーム名（例 shogi）。ゲーム間で埋め込みを混ぜないための区分,
//     state_key: 局面の完全一致用ハッシュ,
//     parent_game_id: 親棋譜の番号。学習時に近傍漏洩を防ぐ分割キー,
//     embedding: 単位長に正規化済みの局面埋め込み（次元は store の次元と一致する）,
//     legal_actions: 局面の合法手（重複なし・昇順）,
//     played_action: 実際に指された手（legal_actions に含まれる）,
//     result: 結果を手番側から見た値（[-1, 1]）,
//     confidence: 経験そのものの信頼度（[0, 1]）,
//     importance: 保存価値（[0, 1]、Memory Writer が算出）,
//     model_version: 経験を作った AI の版番号,
//     schema_version: 経験の形式版,
//     visibility: 参照可否の区分,
//     uses / helpful / harmful: 検索されて使われた回数と、有益・有害だった回数
//   ]
// }
struct MemoryEntry {
    std::uint64_t id = 0;
    std::string game;
    std::uint64_t state_key = 0;
    std::uint64_t parent_game_id = 0;
    std::vector<float> embedding;
    std::vector<std::uint32_t> legal_actions;
    std::uint32_t played_action = 0;
    double result = 0.0;
    double confidence = 1.0;
    double importance = 0.0;
    std::uint32_t model_version = 0;
    std::uint32_t schema_version = 1;
    Visibility visibility = Visibility::DeployAccessible;
    std::uint32_t uses = 0;
    std::uint32_t helpful = 0;
    std::uint32_t harmful = 0;
};

// {
//   責務: [RetrievalFilter: 検索対象を絞る条件を保持する],
//   フィールド: [
//     game: 一致が必要なゲーム名（空なら全ゲーム）,
//     include_private: PrivateOnly を含めるか（学習時のみ true）,
//     exclude_parent_game_id: この親棋譜由来の経験を除外する（学習時の近傍漏洩防止）,
//     has_exclude: exclude_parent_game_id を使うか（false なら除外しない）,
//     min_similarity: 類似度の下限（コサイン類似度、[-1, 1]）
//   ]
// }
struct RetrievalFilter {
    std::string game;
    bool include_private = false;
    std::uint64_t exclude_parent_game_id = 0;
    bool has_exclude = false;
    double min_similarity = 0.0;
};

// {
//   責務: [SearchHit: 検索で得た1件の経験と類似度を保持する],
//   フィールド: [id: 経験の番号, similarity: コサイン類似度]
// }
struct SearchHit {
    std::uint64_t id = 0;
    double similarity = 0.0;
};

// {
//   責務: [EpisodicMemoryStore: 経験を追加・完全一致検索・近似検索・整理する記憶の本体],
//   処理: [
//     1: 埋め込み次元を固定し、形式違反の経験を拒否する,
//     2: 同一局面・同一着手の経験は重複として重要度の高い方を残す,
//     3: 完全一致は局面ハッシュ、近似は内積の全走査で求める,
//     4: 利用実績から重要度の低い経験を削除し、版移行で埋め込みを作り直す
//   ],
//   フィールド: [dim_: 埋め込み次元, entries_: 経験の一覧, matrix_: 埋め込みの連続配置, ...],
//   副作用: [add・prune・migrate で内部状態を変更する],
//   エラー: [形式違反は std::invalid_argument]
// }
class EpisodicMemoryStore {
  public:
    // {
    //   責務: [EpisodicMemoryStore: 埋め込み次元を固定して空の記憶を作る],
    //   処理: [1: 次元を保存する],
    //   引数: [embedding_dim: 埋め込みの次元（1以上）],
    //   戻り値: [なし],
    //   エラー: [embedding_dim が 0 なら std::invalid_argument]
    // }
    explicit EpisodicMemoryStore(std::size_t embedding_dim);

    // {
    //   責務: [add: 経験を検証して保存し、番号を返す],
    //   処理: [
    //     1: game・埋め込み・合法手・結果・信頼度・重要度を検証する,
    //     2: 埋め込みを単位長へ正規化する,
    //     3: 同じ局面・同じ着手が既にあれば重要度の高い方を残す,
    //     4: 新規なら番号を付けて追加する
    //   ],
    //   引数: [entry: 追加する経験（id は無視される）],
    //   戻り値: [保存された経験の番号（重複時は既存の番号）],
    //   副作用: [内部の一覧と連続配置を更新する],
    //   エラー: [形式違反は std::invalid_argument]
    // }
    std::uint64_t add(MemoryEntry entry);

    // {
    //   責務: [exact_lookup: 同じ局面の経験を完全一致で返す],
    //   処理: [1: 局面ハッシュの索引から番号を集める],
    //   引数: [state_key: 局面ハッシュ],
    //   戻り値: [該当する経験の番号（追加順）。無ければ空],
    //   副作用: [なし]
    // }
    std::vector<std::uint64_t> exact_lookup(std::uint64_t state_key) const;

    // {
    //   責務: [semantic_search: 問い合わせ埋め込みに近い経験を、フィルタを通して上位k件返す],
    //   処理: [
    //     1: 次元と有限性を検証する,
    //     2: 全経験について、フィルタ条件を満たすものだけ内積を求める,
    //     3: 類似度の高い順（同点は番号の小さい順）に上位k件を選ぶ
    //   ],
    //   引数: [query: 単位長でない埋め込みも可（内部で正規化する）] [k: 返す件数の上限] [filter: 検索条件],
    //   戻り値: [類似度の高い順の結果。空indexや該当なしなら空],
    //   副作用: [なし],
    //   エラー: [次元違いや非有限値は std::invalid_argument]
    // }
    std::vector<SearchHit> semantic_search(const std::vector<float>& query, std::size_t k,
                                           const RetrievalFilter& filter) const;

    // {
    //   責務: [find: 番号から経験を参照する],
    //   処理: [1: 番号の索引を引く],
    //   引数: [id: 経験の番号],
    //   戻り値: [経験へのポインタ。無ければ nullptr],
    //   副作用: [なし]
    // }
    const MemoryEntry* find(std::uint64_t id) const;

    // {
    //   責務: [record_outcome: 検索された経験が有益だったか有害だったかを記録する],
    //   処理: [1: uses を加算する] [2: 有益なら helpful、有害なら harmful を加算する],
    //   引数: [id: 経験の番号] [outcome: 0=中立, 1=有益, 2=有害],
    //   戻り値: [なし],
    //   副作用: [経験の利用実績を更新する],
    //   エラー: [未知の番号は std::out_of_range]
    // }
    void record_outcome(std::uint64_t id, int outcome);

    // {
    //   責務: [harmful_rate: 有益・有害が記録された検索のうち、有害だった割合を返す（有害率監視）],
    //   処理: [1: 全経験の helpful と harmful を合計する] [2: 有害の割合を求める],
    //   引数: [],
    //   戻り値: [有害率 [0, 1]。判定済みが無ければ 0],
    //   副作用: [なし]
    // }
    double harmful_rate() const;

    // {
    //   責務: [flagged_entries: 判定の回数が下限以上あり、有害率が閾値を超えた経験の番号を返す（エントリごとの有害監視）],
    //   処理: [
    //     1: 各経験の判定数（有益 + 有害）が min_judged 以上かを確かめる,
    //     2: 有害 / 判定数 が threshold を超えた経験を番号の昇順で集める
    //   ],
    //   引数: [threshold: 有害率の閾値 [0, 1]] [min_judged: 判定数の下限（1以上）],
    //   戻り値: [検出された経験の番号（昇順）],
    //   副作用: [なし],
    //   エラー: [範囲外の閾値・判定数0は std::invalid_argument]
    // }
    [[nodiscard]] std::vector<std::uint64_t> flagged_entries(double threshold, std::uint32_t min_judged) const;

    // {
    //   責務: [prune: 上限を超えた分を、利用実績と重要度の低い順に削除する],
    //   処理: [
    //     1: 有益率（ラプラス平滑化）と重要度の積で利用価値を求める,
    //     2: 価値の低い順（同点は番号の大きい順）に削除する,
    //     3: 索引を作り直す
    //   ],
    //   引数: [max_entries: 残す件数の上限],
    //   戻り値: [削除した件数],
    //   副作用: [経験を削除する]
    // }
    std::size_t prune(std::size_t max_entries);

    // {
    //   責務: [migrate: 埋め込み形式を新しい次元・版へ移行する],
    //   処理: [
    //     1: 各経験を reembed で再埋め込みする,
    //     2: 新しい次元と有限性を検証し、単位長へ正規化する,
    //     3: model_version を新しい値にし、連続配置を作り直す
    //   ],
    //   引数: [new_dim: 新しい埋め込み次元] [new_model_version: 移行後の版番号] [reembed: 経験を受け取り新しい埋め込みを返す関数],
    //   戻り値: [移行した件数],
    //   副作用: [埋め込み・次元・版を変更する],
    //   エラー: [形式違反は std::invalid_argument。失敗時は内部状態を変えない]
    // }
    std::size_t migrate(std::size_t new_dim, std::uint32_t new_model_version,
                        const std::function<std::vector<float>(const MemoryEntry&)>& reembed);

    // {
    //   責務: [build_ann_index: 近似検索用の転置索引（IVF、粗い分割）を、決定的な k-means で作る],
    //   処理: [
    //     1: seed から決定的に中心の初期値を選ぶ,
    //     2: 各経験を内積が最大の中心へ割り当て、中心を平均して単位長へ戻す（iterations 回）,
    //     3: 最後の割り当てを索引として保存する
    //   ],
    //   引数: [num_lists: 分割数（1以上、経験数以下）] [seed: 初期値の乱数種] [iterations: k-means の反復回数],
    //   戻り値: [なし],
    //   副作用: [索引を作り直す。経験を追加・削除・移行すると索引は無効になる],
    //   エラー: [経験が無い、または num_lists が範囲外なら std::invalid_argument]
    // }
    void build_ann_index(std::size_t num_lists, std::uint64_t seed, std::size_t iterations);

    // {
    //   責務: [ann_ready: 近似検索の索引が現在の経験と一致しているかを返す],
    //   処理: [1: 索引が構築済みで、その後に経験が変わっていないかを確認する],
    //   引数: [],
    //   戻り値: [索引が使えるなら true],
    //   副作用: [なし]
    // }
    [[nodiscard]] bool ann_ready() const;

    // {
    //   責務: [semantic_search_ann: 索引で候補の列を絞ってから、内積で正確に上位k件を返す],
    //   処理: [
    //     1: 索引が無ければ全件走査（semantic_search）へ縮退する,
    //     2: 問い合わせに近い中心を nprobe 個選ぶ,
    //     3: その分割の経験だけについて、フィルタを通して内積を求める,
    //     4: 類似度の高い順（同点は番号の小さい順）に上位k件を選ぶ
    //   ],
    //   引数: [query: 問い合わせ埋め込み] [k: 件数の上限] [filter: 検索条件] [nprobe: 探す分割数（1以上。中心数以上なら全件走査と同じ結果）],
    //   戻り値: [検索結果],
    //   副作用: [なし],
    //   エラー: [次元違い・非有限・零ベクトル・nprobe 0 は std::invalid_argument]
    // }
    std::vector<SearchHit> semantic_search_ann(const std::vector<float>& query, std::size_t k,
                                               const RetrievalFilter& filter, std::size_t nprobe) const;

    // {
    //   責務: [merge_redundant: 同じゲーム・同じ着手で埋め込みがほぼ同じ経験を1件にまとめる（圧縮）],
    //   処理: [
    //     1: ゲームと着手が同じ経験の組を集める,
    //     2: 組の中で、コサイン類似度が閾値以上の対を見つける,
    //     3: 重要度の高い方（同点は番号の小さい方）を残し、利用実績を合算し、残りを削除する,
    //     4: 索引を作り直す
    //   ],
    //   引数: [min_cosine: 統合する類似度の下限 [0, 1]],
    //   戻り値: [削除（統合）した件数],
    //   副作用: [経験を削除し、近似索引を無効にする],
    //   エラー: [範囲外の閾値は std::invalid_argument]
    // }
    std::size_t merge_redundant(double min_cosine);

    // {
    //   責務: [entries: 保存中の経験の一覧を読み取り専用で返す（保存形式への書き出しに使う）],
    //   処理: [1: 内部の一覧への参照を返す],
    //   引数: [],
    //   戻り値: [経験の一覧（番号順ではなく追加順）],
    //   副作用: [なし]
    // }
    [[nodiscard]] const std::vector<MemoryEntry>& entries() const;

    // {
    //   責務: [replace_entries: 経験の一覧を丸ごと置き換える（保存形式からの読み込みに使う）],
    //   処理: [
    //     1: 各経験の形式・次元・番号（0 と重複を禁止）を検査し、埋め込みを単位長にする,
    //     2: 番号の続きを最大値の次から設定する,
    //     3: 連続配置と索引を作り直し、近似索引を無効にする
    //   ],
    //   引数: [entries: 置き換える経験の一覧],
    //   戻り値: [なし],
    //   副作用: [内部の経験・索引を置き換える。失敗時は変更しない],
    //   エラー: [形式違反は std::invalid_argument]
    // }
    void replace_entries(std::vector<MemoryEntry> entries);

    // {
    //   責務: [size: 保存中の経験数を返す],
    //   処理: [1: 一覧の長さを返す],
    //   引数: [],
    //   戻り値: [経験数],
    //   副作用: [なし]
    // }
    std::size_t size() const;

    // {
    //   責務: [dim: 埋め込み次元を返す],
    //   処理: [1: 保存された次元を返す],
    //   引数: [],
    //   戻り値: [埋め込み次元],
    //   副作用: [なし]
    // }
    std::size_t dim() const;

  private:
    // {
    //   責務: [rebuild_indexes: 一覧から連続配置と索引を作り直す],
    //   処理: [1: 埋め込みを連続配置へ詰める] [2: 局面と番号の索引を作る],
    //   引数: [],
    //   戻り値: [なし],
    //   副作用: [matrix_・state_index_・id_row_ を置き換える]
    // }
    void rebuild_indexes();

    std::size_t dim_;
    std::uint64_t next_id_ = 1;
    // 近似索引: 中心（単位長、num_lists 行 x dim）と分割ごとの行番号。経験が変わると ann_ready_ は false になる
    std::vector<float> centroids_;
    std::vector<std::vector<std::size_t>> lists_;
    bool ann_ready_ = false;
    std::vector<MemoryEntry> entries_;
    std::vector<float> matrix_;
    std::unordered_map<std::uint64_t, std::vector<std::uint64_t>> state_index_;
    std::unordered_map<std::uint64_t, std::size_t> id_row_;
    std::map<std::tuple<std::string, std::uint64_t, std::uint32_t>, std::uint64_t> duplicate_index_;
};

// {
//   責務: [RetrievalBudget: 1手あたりの検索に使える予算と、現在の消費を保持する],
//   フィールド: [deadline_ms: 検索に許す上限（ミリ秒）, elapsed_ms: 基本処理までに既に使った時間（ミリ秒）, index_available: 索引が使えるか]
// }
struct RetrievalBudget {
    double deadline_ms = 0.0;
    double elapsed_ms = 0.0;
    bool index_available = true;
};

// {
//   責務: [RetrievalPlan: 予算から決めた検索の縮退段階を表す],
//   フィールド: [run: 検索するか, top_k: 検索件数, reason: 縮退理由（full / reduced / no_index / deadline）]
// }
struct RetrievalPlan {
    bool run = false;
    std::size_t top_k = 0;
    std::string reason;
};

// {
//   責務: [plan_retrieval: 残り時間と索引の状態から、検索を全量・縮小・省略のいずれにするか決める],
//   処理: [
//     1: 索引が無ければ省略する,
//     2: 残り時間が無ければ省略する,
//     3: 残りが基準の半分未満なら件数を半分にする,
//     4: それ以外は全量で検索する
//   ],
//   引数: [budget: 予算] [full_top_k: 全量時の件数],
//   戻り値: [検索計画],
//   副作用: [なし]
// }
RetrievalPlan plan_retrieval(const RetrievalBudget& budget, std::size_t full_top_k);

// {
//   責務: [ValidatorConfig: 検証の閾値を保持する],
//   フィールド: [
//     min_similarity: これ未満の類似度は根拠にしない（初期値は提案、#498 で実測して定める）,
//     min_applicability: これ未満の適用可能性は融合から除く（初期値は提案、#498）,
//     staleness_half_life_versions: 版の差がこの値ずつ増えると古さの係数が半分になる（初期値は提案、#498）
//   ]
// }
struct ValidatorConfig {
    double min_similarity = 0.80; // 仮の値（設計本文の提案値。測定で決まっていない。#498 で再測定）
    double min_applicability = 0.50;
    double staleness_half_life_versions = 20.0;
};

// {
//   責務: [ValidationResult: 検証の各要素と最終判定を保持する],
//   フィールド: [
//     similarity_confidence: 類似度から作る根拠 [0, 1],
//     legal_compatible: 経験の着手が現局面の合法手か（1 か 0）,
//     staleness: 版の古さの係数 [0, 1],
//     applicability: 上記と経験の信頼度を掛けた適用可能性 [0, 1],
//     accepted: 融合へ使うか
//   ]
// }
struct ValidationResult {
    double similarity_confidence = 0.0;
    bool legal_compatible = false;
    double staleness = 0.0;
    double applicability = 0.0;
    bool accepted = false;
};

// {
//   責務: [validate_retrieval: 検索された1件が現局面へ適用できるかを検証する],
//   処理: [
//     1: 類似度を閾値との比で根拠へ変換する,
//     2: 着手が現局面の合法手か確認する（合法でなければ適用不可）,
//     3: 版の差から古さの係数を求める,
//     4: 根拠・合法性・古さ・経験の信頼度を掛けて適用可能性を得る,
//     5: 閾値以上なら採用する
//   ],
//   引数: [entry: 検索された経験] [similarity: コサイン類似度] [current_legal: 現局面の合法手] [current_model_version: 現在の AI の版] [config: 閾値],
//   戻り値: [検証結果],
//   副作用: [なし]
// }
ValidationResult validate_retrieval(const MemoryEntry& entry, double similarity,
                                    const std::vector<std::uint32_t>& current_legal,
                                    std::uint32_t current_model_version, const ValidatorConfig& config);

// {
//   責務: [BaseEvaluation: 検索なしの基本評価（Policy と Value）を保持する],
//   フィールド: [
//     legal_actions: 評価した合法手（policy と同じ順序）,
//     policy: 各合法手の確率（合計 1）,
//     value: 手番側から見た評価 [-1, 1]
//   ]
// }
struct BaseEvaluation {
    std::vector<std::uint32_t> legal_actions;
    std::vector<double> policy;
    double value = 0.0;
};

// {
//   責務: [AcceptedMemory: 検証を通った経験の、融合に使う要素を保持する],
//   フィールド: [action: 経験の着手, applicability: 適用可能性 [0, 1], result: 経験の結果 [-1, 1]]
// }
struct AcceptedMemory {
    std::uint32_t action = 0;
    double applicability = 0.0;
    double result = 0.0;
};

// {
//   責務: [FusionConfig: 融合の強さの上限を保持する],
//   フィールド: [max_weight: 検索由来の寄与の上限 [0, 1]（初期値は提案、#498 で実測して定める）]
// }
struct FusionConfig {
    double max_weight = 0.5;
};

// {
//   責務: [FusionOutcome: 融合結果と、基本評価へ戻した理由を保持する],
//   フィールド: [
//     policy: 融合後の policy（legal_actions と同順）,
//     value: 融合後の value,
//     used_memory: 検索由来の寄与を使ったか,
//     fallback_reason: 基本評価へ戻した理由（使った時は空）
//   ]
// }
struct FusionOutcome {
    std::vector<double> policy;
    double value = 0.0;
    bool used_memory = false;
    std::string fallback_reason;
};

// {
//   責務: [fuse_memory: 基本評価と検証済みの経験を融合し、失敗時は基本評価へ即座に戻す],
//   処理: [
//     1: 基本評価の policy が有効か（有限・非負・合計1）を確認する,
//     2: 採用された経験が無ければ基本評価を返す,
//     3: 経験の着手の寄与を正規化して prior を作る,
//     4: 寄与の大きさ W = max_weight * min(1, 寄与の合計) を求める,
//     5: policy = (1-W) * base + W * prior、value = (1-W) * base + W * 経験結果の加重平均 を返す
//   ],
//   引数: [base: 基本評価] [accepted: 検証済みの経験] [config: 融合の上限],
//   戻り値: [融合結果],
//   副作用: [なし],
//   エラー: [base の legal_actions と policy の長さ違い、または経験の着手が合法手に無い場合は std::invalid_argument]
// }
FusionOutcome fuse_memory(const BaseEvaluation& base, const std::vector<AcceptedMemory>& accepted,
                          const FusionConfig& config);

// {
//   責務: [ImportanceInputs: 経験を残す価値を決める要素を保持する],
//   フィールド: [novelty: 新奇性, severity: 失敗・結果の重大さ, uncertainty: 評価の不確実性, coverage: 既存記憶での被覆度（高いほど既知）, redundancy: 既存経験との冗長度]
//   補足: [すべて [0, 1]]
// }
struct ImportanceInputs {
    double novelty = 0.0;
    double severity = 0.0;
    double uncertainty = 0.0;
    double coverage = 0.0;
    double redundancy = 0.0;
};

// {
//   責務: [compute_importance: 保存価値を新奇性・重大さ・不確実性・未被覆・冗長の重み和で求める],
//   処理: [
//     1: 各要素の範囲を検証する,
//     2: 正の要素（新奇性・重大さ・不確実性・未被覆）に重みをかける,
//     3: 冗長度を減点する,
//     4: [0, 1] に収める
//   ],
//   引数: [inputs: 要素],
//   戻り値: [保存価値 [0, 1]。呼び出し側が閾値と比べて保存を決める],
//   副作用: [なし],
//   エラー: [範囲外・非有限は std::invalid_argument]
// }
double compute_importance(const ImportanceInputs& inputs);

} // namespace kadoka::episodic
