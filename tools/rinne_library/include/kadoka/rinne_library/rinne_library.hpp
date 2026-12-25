#pragma once

/* {"責務": "図書委員のリンネの永続Libraryの最小部品（versioned LibraryEntry、top-K候補証拠、品質審査、exact retrieval、revision履歴、snapshot identity、保存と読込）を提供する", "依存": "標準ライブラリのみ", "補足": "#406 の v0 実装順の1・3の一部・4・5・6・7・11の一部を対象とする。探索連携、post-game研究、評価器再学習、active scheduler、near retrieval、Dashboard は未実装（#406）"} */

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

namespace kadoka::rinne_library {

/* {"責務": "kSchemaVersion: LibraryEntry の schema の版。版が違うentryは収蔵も読込も拒否する", "補足": "#406 の versioned LibraryEntry の最初の版"} */
inline constexpr int kSchemaVersion = 1;

/* {"責務": "kDefaultTopK: 1局面に保存する候補手の上限（top-K）", "補足": "初期値5は #406 の暫定値。実測後に見直す"} */
inline constexpr std::size_t kDefaultTopK = 5;

/* {"責務": "kReferenceDepth: SearchStrength が1になる探索深さ", "補足": "初期値20は #406 の暫定値。実測後に見直す"} */
inline constexpr int kReferenceDepth = 20;

/* {"責務": "kValueTolerance: 同じ手の評価差がこの値以下なら矛盾とみなさない（評価値と同じ単位）", "補足": "初期値0.05は #406 の暫定値。実測後に見直す"} */
inline constexpr double kValueTolerance = 0.05;

/* {"責務": "kContradictionRisk: 古い資料と矛盾し、より深い新資料が置き換える時の ContradictionRisk", "補足": "初期値0.5は #406 の暫定値。実測後に見直す"} */
inline constexpr double kContradictionRisk = 0.5;

/* {"責務": "kNoveltyOfContradiction: 既存資料と矛盾する時の Novelty", "補足": "初期値0.5は #406 の暫定値。実測後に見直す"} */
inline constexpr double kNoveltyOfContradiction = 0.5;

/* {"責務": "Shelf: 収蔵棚の区分。kVerifiedは証明済み、kStrongは高品質、kWorkingNotesは未確定の資料を表す（#406）", "補足": "Archive（置換された旧資料）は収蔵棚ではなく KnowledgeRevision で保持する"} */
enum class Shelf {
    kVerified,
    kStrong,
    kWorkingNotes,
};

/* {"責務": "shelf_name: 収蔵棚の表示名を返す", "引数": {"shelf": "棚の区分"}, "戻り値": {"name": "棚の英字名"}, "副作用": "なし", "エラー": "なし"} */
std::string shelf_name(Shelf shelf);

/* {"責務": "CandidateEvidence: 1局面の1候補手について探索が得た証拠を保持する", "フィールド": {"move": "指し手（区切り文字を含まない空でない文字列）", "score": "評価値（有限値）", "rank": "順位（1始まり、保存時に振り直す）", "depth": "探索深さ（0以上）", "nodes": "探索ノード数", "pv": "主要変化の指し手列", "confidence": "信頼度（0以上1以下）", "lower_bound": "評価の下限（分かる時だけ）", "upper_bound": "評価の上限（分かる時だけ）", "terminal": "終局の証拠があるか", "tactical": "戦術的な証拠があるか"}} */
struct CandidateEvidence {
    std::string move;
    double score = 0.0;
    int rank = 0;
    int depth = 0;
    std::uint64_t nodes = 0;
    std::vector<std::string> pv;
    double confidence = 0.0;
    std::optional<double> lower_bound;
    std::optional<double> upper_bound;
    bool terminal = false;
    bool tactical = false;
};

/* {"責務": "LibraryEntry: 1つの局面について、探索済みの知識を版付きで保持する", "フィールド": {"schema_version": "schemaの版（kSchemaVersion と一致する必要がある）", "position_key": "正規化済みの局面キー", "feature_schema": "特徴量schemaの版", "ruleset": "ルールの版", "candidates": "top-K候補証拠（評価値の降順）", "best_move": "先頭候補の手（保存時に候補から導出する）", "value": "先頭候補の評価値（保存時に候補から導出する）", "depth": "探索深さ", "nodes": "探索ノード数", "confidence": "信頼度（0以上1以下）", "quality_score": "品質スコア（収蔵時に審査して設定する）", "evaluator": "評価器の識別子", "search_config_hash": "探索設定のhash", "created_at": "作成時刻（UNIX秒）", "proven": "証明済みか（終局などの確定証拠があるか）"}} */
struct LibraryEntry {
    int schema_version = kSchemaVersion;
    std::string position_key;
    std::string feature_schema;
    std::string ruleset;
    std::vector<CandidateEvidence> candidates;
    std::string best_move;
    double value = 0.0;
    int depth = 0;
    std::uint64_t nodes = 0;
    double confidence = 0.0;
    double quality_score = 0.0;
    std::string evaluator;
    std::string search_config_hash;
    std::uint64_t created_at = 0;
    bool proven = false;
};

/* {"責務": "validate_entry: LibraryEntry が保存できる形（版・必須項目・区切り文字・数値範囲・候補の整合）かを確かめる", "処理": ["1: schema の版を確かめる", "2: 必須の文字列が空でなく区切り文字を含まないかを確かめる", "3: 候補が1つ以上あり順位が1始まりの連番かを確かめる", "4: 数値が有限かつ範囲内かを確かめる", "5: best_move と value が先頭候補と一致するかを確かめる", "6: 候補の手が重複しないかを確かめる"], "引数": {"entry": "検査する entry"}, "戻り値": {}, "副作用": "なし", "エラー": "不正ならinvalid_argument"} */
void validate_entry(const LibraryEntry& entry);

/* {"責務": "serialize_entry: LibraryEntry を1行の保存用文字列へ変換する（改行とタブを含まない）", "引数": {"entry": "変換する entry（validate 済みであること）"}, "戻り値": {"text": "保存用の1行"}, "副作用": "なし", "エラー": "なし"} */
std::string serialize_entry(const LibraryEntry& entry);

/* {"責務": "parse_entry: serialize_entry の出力を LibraryEntry へ戻し、検査する", "引数": {"text": "保存用の1行"}, "戻り値": {"entry": "復元した entry"}, "副作用": "なし", "エラー": "形式や値が不正ならinvalid_argument"} */
LibraryEntry parse_entry(const std::string& text);

/* {"責務": "JudgeFactors: 呼び出し側が与える品質審査の要素（重要度・再利用性・保存費用）", "フィールド": {"decision_importance": "局面の判断への重要度（0以上1以下）", "reuse_potential": "再利用の見込み（0以上1以下）", "storage_cost": "保存費用（0以上1以下）"}, "補足": "既定値は #406 の暫定値（0.5, 0.5, 0.0）"} */
struct JudgeFactors {
    double decision_importance = 0.5;
    double reuse_potential = 0.5;
    double storage_cost = 0.0;
};

/* {"責務": "QualityFactors: QualityScore の各要素。すべて0以上1以下", "フィールド": {"confidence": "信頼度", "search_strength": "探索の強さ（深さから求める）", "novelty": "新しさ", "decision_importance": "判断への重要度", "reuse_potential": "再利用の見込み", "contradiction_risk": "矛盾の危険", "storage_cost": "保存費用"}} */
struct QualityFactors {
    double confidence = 0.0;
    double search_strength = 0.0;
    double novelty = 0.0;
    double decision_importance = 0.0;
    double reuse_potential = 0.0;
    double contradiction_risk = 0.0;
    double storage_cost = 0.0;
};

/* {"責務": "QualityWeights: QualityScore の重み。正の項の和は1、負の項（矛盾・費用）は罰則", "フィールド": {"confidence": "0.30", "search_strength": "0.20", "novelty": "0.15", "decision_importance": "0.15", "reuse_potential": "0.20", "contradiction_risk": "0.20（罰則）", "storage_cost": "0.10（罰則）"}, "補足": "値はすべて #406 の暫定値。実測で見直す"} */
struct QualityWeights {
    double confidence = 0.30;
    double search_strength = 0.20;
    double novelty = 0.15;
    double decision_importance = 0.15;
    double reuse_potential = 0.20;
    double contradiction_risk = 0.20;
    double storage_cost = 0.10;
};

/* {"責務": "QualityPolicy: 品質審査の重みと閾値", "フィールド": {"weights": "重み", "accept_threshold": "収蔵する下限（0.5 は #406 の暫定値）", "strong_threshold": "Shelf Strong の下限（0.8 は #406 の暫定値）"}} */
struct QualityPolicy {
    QualityWeights weights;
    double accept_threshold = 0.5;
    double strong_threshold = 0.8;
};

/* {"責務": "QualityJudge: 品質スコアを計算し、収蔵棚を決める（Librarian / Quality Judge）", "処理": ["1: 要素と重みから QualityScore を求める", "2: 証明済みで閾値以上ならVerifiedにする", "3: 閾値以上ならStrong か WorkingNotes に分ける", "4: 閾値未満なら収蔵しない"], "フィールド": {"policy_": "審査の方針"}, "副作用": "なし"} */
class QualityJudge {
  public:
    /* {"責務": "QualityJudge: 方針を検査して審査器を作る", "引数": {"policy": "重みと閾値"}, "戻り値": {}, "副作用": "なし", "エラー": "重みが負・非有限、閾値が範囲外、または accept_threshold が strong_threshold を超える時 invalid_argument"} */
    explicit QualityJudge(QualityPolicy policy = {});

    /* {"責務": "score: 要素から QualityScore を求める", "処理": ["1: 要素が0以上1以下か確かめる", "2: 正の項の重み付き和から罰則の重み付き和を引く"], "引数": {"factors": "QualityScore の要素"}, "戻り値": {"score": "QualityScore（おおむね -0.3 から 1.0）"}, "副作用": "なし", "エラー": "要素が範囲外ならinvalid_argument"} */
    [[nodiscard]] double score(const QualityFactors& factors) const;

    /* {"責務": "shelf: 品質スコアと証明の有無から収蔵棚を決める", "処理": ["1: 閾値未満なら nullopt を返す", "2: 証明済みならkVerifiedを返す", "3: strong_threshold以上ならkStrongを返す", "4: それ以外はkWorkingNotesを返す"], "引数": {"score": "QualityScore", "proven": "証明済みか"}, "戻り値": {"shelf": "収蔵棚。収蔵しないならnullopt"}, "副作用": "なし", "エラー": "なし"} */
    [[nodiscard]] std::optional<Shelf> shelf(double score, bool proven) const;

    /* {"責務": "policy: 審査の方針を返す", "戻り値": {"policy": "重みと閾値"}, "副作用": "なし", "エラー": "なし"} */
    [[nodiscard]] const QualityPolicy& policy() const;

  private:
    QualityPolicy policy_;
};

/* {"責務": "PutResult: LibraryStore::put の結果", "フィールド": {"accepted": "active な収蔵が増えるか置き換わったか", "shelf": "収蔵した棚（収蔵しない時は nullopt）", "revision_recorded": "revision 履歴へ記録したか", "reason": "理由（accepted, quality_below_threshold, duplicate_kept, replaced_by_higher_quality, replaced_by_deeper, kept_existing_deeper のいずれか）"}} */
struct PutResult {
    bool accepted = false;
    std::optional<Shelf> shelf;
    bool revision_recorded = false;
    std::string reason;
};

/* {"責務": "StoredEntry: 収蔵済みのentryと、その棚", "フィールド": {"entry": "収蔵済みのentry", "shelf": "収蔵棚"}} */
struct StoredEntry {
    LibraryEntry entry;
    Shelf shelf = Shelf::kWorkingNotes;
};

/* {"責務": "KnowledgeRevision: 既存資料と矛盾した資料の記録。上書き削除せず残す", "フィールド": {"old_entry": "以前の資料", "new_entry": "矛盾した新しい資料", "disagreement": "評価値の差の絶対値", "resolution": "replaced_by_deeper（旧資料をArchiveへ移し新資料を収蔵）または kept_existing_deeper（新資料は収蔵せず記録のみ）"}} */
struct KnowledgeRevision {
    LibraryEntry old_entry;
    LibraryEntry new_entry;
    double disagreement = 0.0;
    std::string resolution;
};

/* {"責務": "LibraryDashboard: Rinne Library Dashboard の集計のうち、蔵書の内容だけから求められる値を保持する（#323 の表示は未実装）", "フィールド": {"total_entries": "収蔵中の資料数", "verified": "Verified の件数", "strong": "Strong の件数", "working_notes": "Working Notes の件数", "revision_count": "revision 履歴の件数", "archive_count": "置き換えで Archive へ移った旧資料の件数（resolution が replaced_by_deeper）", "kept_existing_count": "記録のみの矛盾資料の件数（resolution が kept_existing_deeper）", "storage_bytes": "保存用文字列のバイト数", "snapshot_id": "snapshot identity"}, "補足": "ヒット率・LibraryGain・知識の年齢分布・日別の増加は、利用履歴と集計の時間窓が #406 で未定義のため含めない（仕様不足 #406）"} */
struct LibraryDashboard {
    std::size_t total_entries = 0;
    std::size_t verified = 0;
    std::size_t strong = 0;
    std::size_t working_notes = 0;
    std::size_t revision_count = 0;
    std::size_t archive_count = 0;
    std::size_t kept_existing_count = 0;
    std::size_t storage_bytes = 0;
    std::string snapshot_id;
};

/* {"責務": "LibraryStore: 局面キーで版付きに収蔵し、exact retrieval・revision履歴・snapshot identity・保存と読込を提供する（Persistent Library の最小形）", "処理": ["1: 候補をtop-Kに絞り、検査する", "2: 同じ版の局面が無ければ審査して収蔵する", "3: 同じ手かつ評価差が小さければ重複として扱う", "4: 矛盾する時、深い新資料だけ旧資料を置き換え、他は記録のみにする"], "フィールド": {"judge_": "品質審査器", "top_k_": "候補の上限", "active_": "収蔵中の資料（局面・特徴量版・ルール版の組）", "revisions_": "矛盾の履歴（削除しない）"}, "副作用": "put で状態を変える", "補足": "同一局面でも特徴量版・ルール版が違えば別の資料として扱う"} */
class LibraryStore {
  public:
    /* {"責務": "LibraryStore: 方針と候補上限を設定して空の蔵書を作る", "引数": {"policy": "品質審査の方針", "top_k": "候補の上限（1以上）"}, "戻り値": {}, "副作用": "なし", "エラー": "top_kが0の時 invalid_argument"} */
    explicit LibraryStore(QualityPolicy policy = {}, std::size_t top_k = kDefaultTopK);

    /* {"責務": "put: 資料を審査し、条件を満たせば収蔵する", "処理": ["1: 候補を評価値の降順に並べ top-K に絞り、順位と best_move と value を設定する", "2: entry を検査する", "3: 既存資料との関係（新規・重複・矛盾）を調べ、novelty と contradiction_risk を決める", "4: 矛盾し新資料が浅いなら記録のみで返す", "5: QualityScore を求め、閾値未満なら収蔵しない", "6: 新規は収蔵し、重複は品質が高い方を残し、矛盾で深い新資料なら旧資料を revision へ移して置き換える"], "引数": {"entry": "収蔵したい資料", "factors": "重要度・再利用性・保存費用"}, "戻り値": {"result": "収蔵の結果"}, "副作用": "active と revisions を更新する", "エラー": "entry や要素が不正なら invalid_argument"} */
    PutResult put(LibraryEntry entry, const JudgeFactors& factors = {});

    /* {"責務": "find_exact: 局面キーと特徴量版・ルール版が完全に一致する収蔵済み資料を探す", "処理": ["1: 3つの組で収蔵済み資料を探す"], "引数": {"position_key": "局面キー", "feature_schema": "特徴量版", "ruleset": "ルール版"}, "戻り値": {"stored": "見つけた資料と棚。無ければ nullopt"}, "副作用": "なし", "エラー": "なし"} */
    [[nodiscard]] std::optional<StoredEntry>
    find_exact(const std::string& position_key, const std::string& feature_schema, const std::string& ruleset) const;

    /* {"責務": "size: 収蔵中の資料数を返す", "戻り値": {"size": "active な資料の数"}, "副作用": "なし", "エラー": "なし"} */
    [[nodiscard]] std::size_t size() const;

    /* {"責務": "revisions: 矛盾の履歴を返す（追加順）", "戻り値": {"revisions": "revision 履歴"}, "副作用": "なし", "エラー": "なし"} */
    [[nodiscard]] const std::vector<KnowledgeRevision>& revisions() const;

    /* {"責務": "dashboard: 蔵書の内容から Dashboard の集計値を求める（蔵書は変えない）", "処理": ["1: 収蔵中の資料を棚ごとに数える", "2: revision 履歴を resolution ごとに数える", "3: 保存用文字列のバイト数と snapshot identity を求める"], "戻り値": {"board": "集計値"}, "副作用": "なし", "エラー": "なし"} */
    [[nodiscard]] LibraryDashboard dashboard() const;

    /* {"責務": "serialize: 蔵書全体を保存用の文字列へ変換する（ヘッダ、収蔵中の資料、revision 履歴の順）", "処理": ["1: ヘッダ行を書く", "2: 収蔵中の資料を識別子の順に E 行で書く", "3: revision 履歴を追加順に V 行で書く"], "戻り値": {"text": "保存用の全文"}, "副作用": "なし", "エラー": "なし"} */
    [[nodiscard]] std::string serialize() const;

    /* {"責務": "snapshot_id: 蔵書の内容から snapshot identity を求める（同じ内容なら同じ値）", "処理": ["1: serialize の結果から FNV-1a 64bit の hash を求める", "2: 16桁の16進数にする"], "戻り値": {"id": "16桁の16進数"}, "副作用": "なし", "エラー": "なし"} */
    [[nodiscard]] std::string snapshot_id() const;

    /* {"責務": "save: 蔵書を一時ファイルへ書き、名前を変えて保存する", "処理": ["1: path.tmp へ serialize の結果を書く", "2: path へ名前を変える"], "引数": {"path": "保存先"}, "戻り値": {}, "副作用": "ファイルを書く", "エラー": "入出力に失敗すると runtime_error"} */
    void save(const std::string& path) const;

    /* {"責務": "load: 保存された蔵書を読み込み、各資料を検査して蔵書を作る", "処理": ["1: ヘッダを確かめる", "2: E 行を parse_entry で読み、棚を審査し直す", "3: V 行を読み、resolution を確かめる", "4: 同じ識別子の資料が2つあれば失敗させる"], "引数": {"path": "読み込むファイル", "policy": "品質審査の方針", "top_k": "候補の上限"}, "戻り値": {"store": "読み込んだ蔵書"}, "副作用": "なし", "エラー": "ファイルが読めない、形式が不正、または閾値未満の資料があると runtime_error"} */
    static LibraryStore load(const std::string& path, QualityPolicy policy = {}, std::size_t top_k = kDefaultTopK);

  private:
    using Identity = std::tuple<std::string, std::string, std::string>;

    QualityJudge judge_;
    std::size_t top_k_;
    std::map<Identity, StoredEntry> active_;
    std::vector<KnowledgeRevision> revisions_;
};

/* {"責務": "unexplored_moves: 既知の資料の候補に無い合法手を、Library frontier の候補手として返す（「既知局面のすぐ隣」を掘る材料）", "処理": ["1: legal_moves の各手が空でなく制御文字・空白・カンマを含まないかを確かめ、重複が無いかを確かめる", "2: 資料の候補手に含まれない手を、呼び出し側が与えた順のまま集める", "3: limit 件に絞って返す"], "引数": {"entry": "既知の資料", "legal_moves": "その局面の合法手（呼び出し側が与える。順序は保たれる）", "limit": "返す件数の上限（0なら空）"}, "戻り値": {"moves": "未探索の合法手"}, "副作用": "なし", "エラー": "legal_moves に不正な手または重複があると invalid_argument", "補足": "応手（相手の返し手）側の frontier は局面の着手適用が要るため未実装（#406 依存先未達）"} */
std::vector<std::string> unexplored_moves(const LibraryEntry& entry, const std::vector<std::string>& legal_moves,
                                          std::size_t limit);

} // namespace kadoka::rinne_library
