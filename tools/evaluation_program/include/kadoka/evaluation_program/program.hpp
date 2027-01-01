#pragma once

#include "kadoka/position.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::evaluation_program {

// { 責務: [kDslVersion: 評価プログラムの文法の版を示す], 処理: [シリアル化の先頭に付け、読込時に版を照合する] }
inline constexpr std::string_view kDslVersion = "dsl_v1";

// { 責務: [kFeatureLibraryVersion: Feature Library の版を示す], 処理: [公式 manifest と参加者 identity に記録する] }
inline constexpr std::string_view kFeatureLibraryVersion = "feature_library_v1";

// { 責務: [kMaxDepth: 式木の最大深さ], 処理: [評価の再帰とパースの上限に使う] }
inline constexpr std::size_t kMaxDepth = 12; // 仮の値 #319

// { 責務: [kMaxNodes: 式木の最大ノード数（複雑度の上限）], 処理: [変異・交叉・読込で超過を拒否する] }
inline constexpr std::size_t kMaxNodes = 48; // 仮の値 #319

// { 責務: [kDefaultOperationBudget: 1回の評価で許すノード評価回数], 処理: [超過時は評価を打ち切り score を 0 にする] }
inline constexpr std::uint32_t kDefaultOperationBudget = 256; // 仮の値 #319

// { 責務: [kScoreLimit: 最終スコアの絶対値の上限], 処理: [評価値を有限範囲へ飽和させる] }
inline constexpr double kScoreLimit = 1.0e6;

// { 責務: [kDivisionEpsilon: 除算の分母がこの絶対値未満なら 0 を返す], 処理: [division-by-zero を保護する] }
inline constexpr double kDivisionEpsilon = 1.0e-9;

// { 責務: [FeatureId: Feature Library v1 の観測の添字], 処理: [盤面から計算できる観測だけを並べる], 補足: ["飛車=1000点"のような価値判断は含めない"] }
enum class FeatureId : std::size_t {
    // 自分側の盤上の駒数（玉を除く）
    OwnBoardPieces = 0,
    // 相手側の盤上の駒数（玉を除く）
    OpponentBoardPieces,
    // 自分側の持ち駒の総数
    OwnHandPieces,
    // 相手側の持ち駒の総数
    OpponentHandPieces,
    // 手番側の合法手数
    OwnLegalMoves,
    // 自玉の周囲8マスで、空または相手駒のマスの数
    OwnKingFreeSquares,
    // 相手玉の周囲8マスで、空または自分駒のマスの数
    OpponentKingFreeSquares,
    // 手数
    Ply,
    Count,
};

// { 責務: [kFeatureCount: Feature Library v1 の観測数], 処理: [特徴ベクトルの大きさと式の参照範囲に使う] }
inline constexpr std::size_t kFeatureCount = static_cast<std::size_t>(FeatureId::Count);

// { 責務: [FeatureVector: 1局面の観測値の並び], 処理: [添字は FeatureId に一致する], 補足: ["Feature Library v1 の出力"] }
using FeatureVector = std::array<double, kFeatureCount>;

// { 責務: [compute_features: 局面から Feature Library v1 の観測を計算する], 処理: ["手番側を自分側として数える", "玉の周囲と合法手は盤面から直接数える"], 引数: {"position": "評価する局面"}, 戻り値: {"features": "観測値の並び"}, 補足: ["副作用はない", "同じ局面には同じ値を返す"] }
[[nodiscard]] FeatureVector compute_features(const shogi::Position& position);

// { 責務: [NodeKind: 式木の節の種類], 処理: [定数・観測・四則・比較・分岐を表す], 補足: ["引数の個数は arity で決まる"] }
enum class NodeKind : std::uint8_t {
    Constant,
    Feature,
    Add,
    Sub,
    Mul,
    Div,
    Min,
    Max,
    Abs,
    Clamp,
    Less,
    Greater,
    If,
};

// { 責務: [arity_of: 節の種類ごとの子の個数を返す], 処理: [定数・観測は0、単項は1、二項比較と四則は2、clamp と if は3を返す], 引数: {"kind": "節の種類"}, 戻り値: {"arity": "子の個数"} }
[[nodiscard]] std::size_t arity_of(NodeKind kind) noexcept;

// { 責務: [Node: 式木の1節], 処理: [定数値・観測の添字・子の順に評価に使う], フィールド: {"kind": "節の種類", "constant": "Constant の値", "feature": "Feature の添字", "children": "子節の並び"}, 補足: ["If は条件、then、else の順", "Clamp は値、下限、上限の順"] }
struct Node {
    NodeKind kind{NodeKind::Constant};
    double constant{0.0};
    std::size_t feature{0};
    std::vector<Node> children{};
};

// { 責務: [EvaluationProgram: 評価関数を表す式木の根], 処理: [評価・シリアル化・ハッシュの単位になる], フィールド: {"root": "式木の根節"} }
struct EvaluationProgram {
    Node root{};
};

// { 責務: [count_nodes: 式木のノード数を数える], 処理: [再帰的に子を数える], 引数: {"node": "数える節"}, 戻り値: {"count": "節の総数"} }
[[nodiscard]] std::size_t count_nodes(const Node& node) noexcept;

// { 責務: [validate_program: 式木が文法・複雑度・参照範囲を満たすか検査する], 処理: ["arity と有限の定数を確認する", "深さとノード数の上限を確認する", "観測の添字の範囲を確認する"], 引数: {"program": "検査する式", "error": "拒否理由の出力先（省略可）"}, 戻り値: {"valid": "満たすならtrue"}, エラー: {"invalid": "文法・上限・範囲の違反"} }
[[nodiscard]] bool validate_program(const EvaluationProgram& program, std::string* error = nullptr);

// { 責務: [EvalStatus: 評価の終了状態], 処理: ["Ok 以外は score を 0 にして返す"] }
enum class EvalStatus : std::uint8_t {
    Ok,
    BudgetExceeded,
    DepthExceeded,
};

// { 責務: [TraceEntry: 1節の評価記録], フィールド: {"expression": "節の正準表記", "value": "節の評価値"} }
struct TraceEntry {
    std::string expression;
    double value{0.0};
};

// { 責務: [EvalResult: 評価結果と内訳], フィールド: {"score": "最終スコア（手番側の視点）", "status": "終了状態", "operations": "使った評価回数", "sanitized": "NaN/Inf を 0 に置換した回数", "trace": "節ごとの記録（要求時のみ）"} }
struct EvalResult {
    double score{0.0};
    EvalStatus status{EvalStatus::Ok};
    std::uint32_t operations{0};
    std::uint32_t sanitized{0};
    std::vector<TraceEntry> trace{};
};

// { 責務: [evaluate: 式木を観測値で評価する], 処理: ["節を再帰的に評価する", "除算の分母が0に近ければ0を返す", "NaN/Inf は0に置換する", "予算超過は score を0にして終了する", "最後に kScoreLimit で飽和させる"], 引数: {"program": "評価する式", "features": "観測値", "operation_budget": "評価回数の上限", "record_trace": "節ごとの記録を残すか"}, 戻り値: {"result": "評価結果"}, 副作用: {"なし": "入力を変更しない"}, 補足: ["同じ式と観測値には常に同じ結果を返す"] }
[[nodiscard]] EvalResult evaluate(const EvaluationProgram& program, const FeatureVector& features,
                                  std::uint32_t operation_budget = kDefaultOperationBudget, bool record_trace = false);

// { 責務: [serialize_program: 式木を正準表記の文字列にする], 処理: ["版名を先頭に付ける", "数値は %.17g で書き、往復で同じ値に戻す"], 引数: {"program": "シリアル化する式"}, 戻り値: {"text": "正準表記"} }
[[nodiscard]] std::string serialize_program(const EvaluationProgram& program);

// { 責務: [parse_program: 正準表記から式木を読む], 処理: ["版名を照合する", "括弧で再帰的に節を組み立てる", "validate_program で検査する"], 引数: {"text": "正準表記", "error": "失敗理由の出力先（省略可）"}, 戻り値: {"program": "読めた式。失敗時は空"}, エラー: {"parse_error": "括弧・名前・数値・版の不一致"} }
[[nodiscard]] std::optional<EvaluationProgram> parse_program(std::string_view text, std::string* error = nullptr);

// { 責務: [fnv1a64: 文字列の FNV-1a 64bit ハッシュを返す], 処理: ["1バイトずつ XOR と乗算で混ぜる"], 引数: {"text": "ハッシュする文字列"}, 戻り値: {"hash": "64bit の値"}, 補足: ["改ざん検出用であり暗号学的な保証ではない"] }
[[nodiscard]] std::uint64_t fnv1a64(std::string_view text) noexcept;

// { 責務: [program_hash: 式の正準表記から16桁の16進ハッシュを作る], 処理: ["serialize_program の結果を fnv1a64 でハッシュする", "小文字16桁で返す"], 引数: {"program": "対象の式"}, 戻り値: {"hash": "16桁の16進文字列"} }
[[nodiscard]] std::string program_hash(const EvaluationProgram& program);

} // namespace kadoka::evaluation_program
