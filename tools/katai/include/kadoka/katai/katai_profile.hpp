#pragma once

// {
//   責務: [かたいやつの防御性能 Profile（固定の benchmark 局面、指標、Champion/Candidate gate、regression report）を提供する。単一指標の最大化ではなく、重大悪手が増えない候補だけを昇格させる（#201）],
//   依存: [kadoka_shogi_katai（選択）] [kadoka_shogi_alpha_beta（評価関数）]
// }

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/katai/katai_selector.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::katai {

// {
//   責務: [BenchmarkCase: 固定 benchmark の1局面（名前・種類・SFEN）を保持する],
//   フィールド: [name: 局面の名前] [category: 種類（王手が続く・受けの一手・駒得だが玉が危険・戦術的反駁・全候補が悪い・勝勢だが踏み込みに危険 など）] [sfen: 局面の SFEN]
// }
struct BenchmarkCase {
    std::string name;
    std::string category;
    std::string sfen;
};

// {
//   責務: [ProfileMetrics: benchmark 全体の防御指標を保持する],
//   フィールド: [cases: 局面数] [measured: 手を返した局面数（合法手が無い局面は除く）]
//              [major_blunder_rate: 選んだ手が危険手だった割合（0以上1以下）]
//              [catastrophic_rate: 選んだ手が根の評価から2倍の unsafe_loss 以上悪化した割合（0以上1以下）]
//              [forced_win_rate: 選んだ手が強制勝ちだった割合（0以上1以下）]
// }
struct ProfileMetrics {
    std::uint64_t cases = 0;
    std::uint64_t measured = 0;
    double major_blunder_rate = 0.0;
    double catastrophic_rate = 0.0;
    double forced_win_rate = 0.0;
};

// {
//   責務: [GateVerdict: Champion/Candidate gate の判定を表す],
//   値: [promote: 昇格] [keep_champion: 現在の Champion を維持] [needs_more_cases: 局面数が足りず判定できない]
// }
enum class GateVerdict { promote, keep_champion, needs_more_cases };

// {
//   責務: [GateResult: gate の判定と、その理由の一覧を保持する],
//   フィールド: [verdict: 判定] [reasons: 理由（人間向け、判定に使った順）]
// }
struct GateResult {
    GateVerdict verdict = GateVerdict::keep_champion;
    std::vector<std::string> reasons;
};

// {
//   責務: [default_benchmark_set: 固定の benchmark 局面の一覧を返す（形式は BenchmarkCase）],
//   処理: [1: 種類ごとの固定の局面を並べる],
//   引数: [なし],
//   戻り値: [cases: benchmark 局面の一覧],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] std::vector<BenchmarkCase> default_benchmark_set();

// {
//   責務: [measure_profile: benchmark 局面で選択を行い、防御指標を集計する],
//   処理: [1: 各局面で choose_move を行う] [2: 選んだ手の報告から危険・壊滅・強制勝ちを数える] [3: 割合にする],
//   引数: [cases: benchmark 局面] [evaluator: 評価関数] [config: 選択の設定],
//   戻り値: [metrics: 集計した指標],
//   副作用: [なし],
//   エラー: [局面が不正なら std::invalid_argument、設定が不正なら std::invalid_argument]
// }
[[nodiscard]] ProfileMetrics measure_profile(const std::vector<BenchmarkCase>& cases,
                                             const alpha_beta::Evaluator& evaluator, const KataiConfig& config);

// {
//   責務: [judge_candidate: 候補を Champion と比べ、重大悪手が増えない候補だけを昇格させる（安全を先に見る）],
//   処理: [1: 両者の局面数が min_cases 未満なら needs_more_cases] [2: 危険手率・壊滅率が Champion より悪ければ keep_champion]
//         [3: 強制勝ち率が Champion より高ければ promote、同じか低ければ keep_champion],
//   引数: [champion: 現在の Champion の指標] [candidate: 候補の指標] [min_cases: 判定に必要な最少の測定数（仮の値 #201）],
//   戻り値: [result: 判定と理由],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] GateResult judge_candidate(const ProfileMetrics& champion, const ProfileMetrics& candidate,
                                         std::uint64_t min_cases);

// {
//   責務: [regression_report: Champion と候補の指標と判定を、人間が読む表にする],
//   処理: [1: 指標の値を並べる] [2: 判定と理由を続ける],
//   引数: [champion: Champion の指標] [candidate: 候補の指標] [result: 判定],
//   戻り値: [report: 表の文字列],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] std::string regression_report(const ProfileMetrics& champion, const ProfileMetrics& candidate,
                                            const GateResult& result);

} // namespace kadoka::katai
