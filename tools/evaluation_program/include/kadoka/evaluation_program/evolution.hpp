#pragma once

#include "kadoka/evaluation_program/program.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <random>
#include <string>
#include <vector>

namespace kadoka::evaluation_program {

// { 責務: [FitnessFn: 評価プログラムの適応度を返す関数], 処理: ["同じ式には同じ値を返す（決定的であること）", "大きいほど良い"], 引数: {"program": "評価する式"}, 戻り値: {"fitness": "適応度"}, 補足: ["実戦の League 結果を使う場合は #302 の接続後に渡す"] }
using FitnessFn = std::function<double(const EvaluationProgram& program)>;

// { 責務: [MutationKind: 変異の種類。係数変異と構造変異を別々に記録する], 処理: ["係数は定数値だけを変え、構造は節の形を変える"] }
enum class MutationKind : std::uint8_t {
    Coefficient,
    Structural,
};

// { 責務: [MutationRecord: 1回の変異の記録（provenance）], フィールド: {"kind": "変異の種類", "description": "変異の内容"} }
struct MutationRecord {
    MutationKind kind{MutationKind::Coefficient};
    std::string description{};
};

// { 責務: [EvolutionConfig: 探索の設定。数値は実測後に決める初期値], 処理: ["seed で乱数を固定し、同じ設定なら同じ結果にする"], フィールド: {"seed": "乱数の種", "population_size": "個体数", "generations": "世代数", "hall_of_fame_size": "殿堂入りの保持数", "max_depth": "初期式の深さ", "crossover_rate": "交叉を選ぶ確率", "constant_rounds": "定数調整の回数", "constant_step": "定数調整の初期の刻み幅"}, 補足: ["既定値はすべて仮の値 #319"] }
struct EvolutionConfig {
    std::uint64_t seed{1};            // 仮の値 #319
    std::size_t population_size{8};   // 仮の値 #319
    std::size_t generations{4};       // 仮の値 #319
    std::size_t hall_of_fame_size{4}; // 仮の値 #319
    std::size_t max_depth{4};         // 仮の値 #319
    double crossover_rate{0.3};       // 仮の値 #319
    std::size_t constant_rounds{2};   // 仮の値 #319
    double constant_step{0.5};        // 仮の値 #319
};

// { 責務: [Individual: 探索の個体と系譜], フィールド: {"program": "式", "hash": "正準表記のハッシュ", "fitness": "適応度", "generation": "生まれた世代", "operation": "生成方法（init・structural・coefficient・crossover）", "parent_hash": "親の式のハッシュ（初期個体は空）"} }
struct Individual {
    EvaluationProgram program{};
    std::string hash{};
    double fitness{0.0};
    std::size_t generation{0};
    std::string operation{};
    std::string parent_hash{};
};

// { 責務: [EvolutionResult: 探索の結果], フィールド: {"valid": "結果があるか（空の個体数なら false）", "best": "最良の個体", "hall_of_fame": "歴代の上位個体（ハッシュは重複しない）"} }
struct EvolutionResult {
    bool valid{false};
    Individual best{};
    std::vector<Individual> hall_of_fame{};
};

// { 責務: [random_program: 上限内の乱数の式を作る], 処理: ["深さの上限まで節を乱数で選ぶ", "ノード数が上限を超えたら引き直す", "引き直しが尽きたら定数 0 を返す"], 引数: {"rng": "乱数生成器", "max_depth": "深さの上限"}, 戻り値: {"program": "生成した式"} }
[[nodiscard]] EvaluationProgram random_program(std::mt19937_64& rng, std::size_t max_depth);

// { 責務: [mutate: 親の式から1つの変異を作る], 処理: ["係数変異か構造変異を選ぶ", "選んだ節を変える", "validate_program で検査し、違反なら親を返す"], 引数: {"parent": "親の式", "rng": "乱数生成器", "record": "変異の記録の出力先（省略可）"}, 戻り値: {"child": "変異後の式。拒否時は親と同じ"}, 副作用: {"record": "変異の種類と内容を書く"} }
[[nodiscard]] EvaluationProgram mutate(const EvaluationProgram& parent, std::mt19937_64& rng,
                                       MutationRecord* record = nullptr);

// { 責務: [crossover: 2つの式の部分木を交換して子を作る], 処理: ["親 a の節を1つ選ぶ", "親 b の節を1つ選んで複製し、a の節と置き換える", "validate_program で検査し、違反なら a を返す"], 引数: {"a": "第1の親", "b": "第2の親（部分木の提供元）", "rng": "乱数生成器"}, 戻り値: {"child": "交叉後の式"} }
[[nodiscard]] EvaluationProgram crossover(const EvaluationProgram& a, const EvaluationProgram& b, std::mt19937_64& rng);

// { 責務: [tune_constants: 定数の値を山登りで調整する], 処理: ["定数節ごとに +刻みと -刻みを試す", "適応度が上がった時だけ採用する", "回数分繰り返す（同点・悪化は採用しない）"], 引数: {"program": "調整する式", "fitness": "適応度", "rounds": "調整の回数", "step": "初期の刻み幅"}, 戻り値: {"program": "調整後の式（改善しなければ元と同じ）"}, 副作用: {"なし": "入力を変更しない"}, 補足: ["決定的に動く（乱数を使わない）", "数値は式の明示的な parameter として残す"] }
[[nodiscard]] EvaluationProgram tune_constants(const EvaluationProgram& program, const FitnessFn& fitness,
                                               std::size_t rounds, double step);

// { 責務: [evolve: 式の集団を世代ごとに変異・交叉・選択して最良の式を探す], 処理: ["空の個体数なら結果なしを返す", "重複しない初期集団を作って適応度順に並べる", "各世代で交叉か変異の子を作り、重複を除く", "上位の集団と殿堂入りを残す", "最後に最良の式の定数を調整する"], 引数: {"config": "探索の設定", "fitness": "適応度"}, 戻り値: {"result": "探索の結果"}, 副作用: {"なし": "外部の状態を変更しない。公式 AI の数値は変えない"}, エラー: {"empty": "population_size が 0 の時は valid を false にする"}, 補足: ["同点は正準表記のハッシュの小さい順で決める"] }
[[nodiscard]] EvolutionResult evolve(const EvolutionConfig& config, const FitnessFn& fitness);

} // namespace kadoka::evaluation_program
