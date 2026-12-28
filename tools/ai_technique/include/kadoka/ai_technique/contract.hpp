#pragma once

// AI手法の共通契約（Strategy / Trainer / Experience）。Issue #205 / #208 の先行宣言。
// 盤面やゲーム固有の型を知らない。ゲーム側は State / Move を型として渡す（Game Adapter の外に出さない）。
// 既存の Engine（engine/include/kadoka/engine.hpp）には依存しない。接続は StrategyEngine（#208 の後続）で行う。

#include <algorithm>
#include <chrono>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <istream>
#include <map>
#include <optional>
#include <ostream>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::ai_technique {

/*
{
  "責務": { "is_valid_technique_id": "手法の識別子が 'family.technique@version' の形式かを判定する" },
  "処理": [
    "'@' がちょうど1つあることを確かめる",
    "'@' より前が 'family.technique' の形で、'.' がちょうど1つあることを確かめる",
    "family と technique は英小文字・数字・'_' のみ、空でないことを確かめる",
    "version は英数字・'.'・'_'・'-' のみ、空でないことを確かめる"
  ],
  "引数": { "id": "判定する識別子" },
  "戻り値": { "valid": "形式が正しければ true" },
  "補足": ["Registry の family は family 部分へ対応させる（設計書 4.6）"]
}
*/
inline bool is_valid_technique_id(std::string_view id) {
    const std::size_t at = id.find('@');
    if (at == std::string_view::npos || id.find('@', at + 1) != std::string_view::npos) {
        return false;
    }
    const std::string_view head = id.substr(0, at);
    const std::string_view version = id.substr(at + 1);
    const std::size_t dot = head.find('.');
    if (dot == std::string_view::npos || head.find('.', dot + 1) != std::string_view::npos) {
        return false;
    }
    const auto name_ok = [](std::string_view part) {
        return !part.empty() && std::all_of(part.begin(), part.end(), [](char c) {
            return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
        });
    };
    if (!name_ok(head.substr(0, dot)) || !name_ok(head.substr(dot + 1))) {
        return false;
    }
    return !version.empty() && std::all_of(version.begin(), version.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' ||
               c == '-';
    });
}

/*
{
  "責務": { "DecisionLimits": "1手の決定に与える時間・ノード・深さの制限を表す（SearchLimits と同じ形）" },
  "フィールド": {
    "time_limit": "時間の上限。empty なら無制限",
    "node_limit": "評価ノード数の上限。empty なら無制限",
    "depth_limit": "探索深さの上限。empty なら無制限"
  },
  "補足": ["shogi の SearchLimits とは別の型にして、ゲーム非依存のヘッダに保つ（設計書 4.2 の変更点）"]
}
*/
struct DecisionLimits {
    std::optional<std::chrono::milliseconds> time_limit{};
    std::optional<std::uint64_t> node_limit{};
    std::optional<unsigned> depth_limit{};
};

/*
{
  "責務": { "DecisionRequest": "1手の決定に必要な入力（局面、合法手、制限、乱数の種）をまとめる" },
  "フィールド": {
    "state": "探索対象の局面。寿命は呼び出し側が保証する（借用）",
    "legal_moves": "Game Adapter が生成した合法手の列。空の場合は decide を呼ばない",
    "limits": "時間・ノード・深さの制限",
    "seed": "乱数の種。同じ入力と種で同じ結果を返す（再現性）"
  },
  "補足": ["参照メンバを持つため代入はできない"]
}
*/
template <class State, class Move> struct DecisionRequest {
    const State& state;
    std::span<const Move> legal_moves;
    DecisionLimits limits{};
    std::uint64_t seed{0};
};

/*
{
  "責務": { "Decision": "Strategy が返す1手の結果を表す" },
  "フィールド": {
    "move": "選んだ手。必ず legal_moves の要素である",
    "score": "手の評価。単位は手法ごと（#205 仮: センチポーン相当）。手法間の比較には使わない",
    "confidence": "確信度。範囲は [0, 1]。値がない手法は empty（#205 仮。#212 で定義）",
    "nodes": "評価したノード数。推論コストの記録に使う",
    "depth": "到達した深さ。浅い探索では 0 でよい",
    "info": "診断の短い説明"
  },
  "補足": ["投了や宣言などの EngineAction は含めない（設計書 4.2）"]
}
*/
template <class Move> struct Decision {
    Move move{};
    double score{0.0};
    std::optional<double> confidence{};
    std::uint64_t nodes{0};
    unsigned depth{0};
    std::string info{};
};

/*
{
  "責務": { "StrategyLike": "Strategy が満たす契約（名前と1手の決定）を表す概念" },
  "要件": [
    "name() は文字列を返す。is_valid_technique_id を満たすことを checked_decide が確かめる",
    "decide(DecisionRequest) は Decision<Move> を返す"
  ],
  "補足": ["テンプレート（コンパイル時に決まる型）を既定とする（設計書 7 の 3 への #205 仮の決定）"]
}
*/
template <class S, class State, class Move>
concept StrategyLike = requires(S& strategy, const DecisionRequest<State, Move>& request) {
    { strategy.name() } -> std::convertible_to<std::string>;
    { strategy.decide(request) } -> std::same_as<Decision<Move>>;
};

/*
{
  "責務": { "checked_decide": "Strategy に1手を決めさせ、契約違反を例外にして返す" },
  "処理": [
    "legal_moves が空なら std::invalid_argument を投げる（decide は呼ばない）",
    "name() が is_valid_technique_id を満たさなければ std::logic_error を投げる",
    "strategy.decide(request) を呼ぶ",
    "選んだ手が legal_moves に無ければ std::logic_error を投げる",
    "confidence があれば有限かつ [0, 1] であることを確かめ、違えば std::logic_error を投げる",
    "score が有限でなければ std::logic_error を投げる",
    "検査を通った Decision を返す"
  ],
  "引数": {
    "strategy": "1手を決める手法",
    "request": "決定の入力"
  },
  "戻り値": { "decision": "契約を満たす決定結果" },
  "エラー": {
    "std::invalid_argument": "合法手が空",
    "std::logic_error": "名前の形式違反、非合法手、確信度・評価値の範囲外"
  },
  "補足": ["Adapter が例外にする規則（設計書 4.2）をここで実装する"]
}
*/
template <class S, class State, class Move>
    requires StrategyLike<S, State, Move> && std::equality_comparable<Move>
Decision<Move> checked_decide(S& strategy, const DecisionRequest<State, Move>& request) {
    if (request.legal_moves.empty()) {
        throw std::invalid_argument("legal_moves must not be empty");
    }
    const std::string name = strategy.name();
    if (!is_valid_technique_id(name)) {
        throw std::logic_error("technique name violates family.technique@version: " + name);
    }
    Decision<Move> decision = strategy.decide(request);
    const bool is_legal =
        std::find(request.legal_moves.begin(), request.legal_moves.end(), decision.move) != request.legal_moves.end();
    if (!is_legal) {
        throw std::logic_error("strategy returned a move outside legal_moves");
    }
    if (decision.confidence.has_value()) {
        const double value = *decision.confidence;
        if (!std::isfinite(value) || value < 0.0 || value > 1.0) {
            throw std::logic_error("confidence must be finite and within [0, 1]");
        }
    }
    if (!std::isfinite(decision.score)) {
        throw std::logic_error("score must be finite");
    }
    return decision;
}

/*
{
  "責務": { "ExperienceSource": "経験の由来を表す。外部棋譜は学習材料であり、正解として扱わない（D-46、D-48）" },
  "値": {
    "self_play": "自己対局で生成した経験",
    "league": "リーグ対局で生成した経験",
    "external": "外部の棋譜や外部エンジン由来の経験"
  }
}
*/
enum class ExperienceSource : std::uint8_t {
    self_play,
    league,
    external,
};

/*
{
  "責務": { "Split": "経験を学習用か検証用かに分ける。分けは対局単位で行う" },
  "値": {
    "train": "学習に使う",
    "heldout": "検証だけに使う。学習には入れない"
  }
}
*/
enum class Split : std::uint8_t {
    train,
    heldout,
};

/*
{
  "責務": { "Experience": "学習に渡す1局面分の経験の記録を表す" },
  "フィールド": {
    "game_id": "対局の識別子。train と heldout は対局単位で分ける",
    "ply": "手数",
    "state_key": "局面の同一性を表すキー（Adapter の state_key）",
    "side": "手番（席）",
    "move": "指された手",
    "outcome": "対局終了後に埋める、手番側から見た期待値。範囲は [0, 1]（#205 仮）。未終局は empty",
    "source": "経験の由来",
    "source_rating": "対局の由来の rating。任意（#212 の重み付けで使う）",
    "split": "学習用か検証用か"
  }
}
*/
template <class Move> struct Experience {
    std::string game_id{};
    unsigned ply{0};
    std::string state_key{};
    int side{0};
    Move move{};
    std::optional<double> outcome{};
    ExperienceSource source{ExperienceSource::self_play};
    std::optional<double> source_rating{};
    Split split{Split::train};
};

/*
{
  "責務": { "TrainingConfig": "学習の設定。由来ごとの混合比率と乱数の種を持つ" },
  "フィールド": {
    "self_play_ratio": "自己対局の混合比率。[0, 1]",
    "league_ratio": "リーグ対局の混合比率。[0, 1]",
    "external_ratio": "外部棋譜の混合比率。[0, 1]",
    "seed": "学習の乱数の種"
  },
  "補足": ["3つの比率の合計は 1 でなければならない（validate_training_config で検査）"]
}
*/
struct TrainingConfig {
    double self_play_ratio{1.0};
    double league_ratio{0.0};
    double external_ratio{0.0};
    std::uint64_t seed{0};
};

/*
{
  "責務": { "TrainReport": "1回の学習の結果の要約を表す" },
  "フィールド": {
    "samples": "学習に使った経験の数",
    "steps": "更新の回数",
    "loss": "最後の損失。手法ごとに意味が異なる",
    "checkpoint_id": "作成した checkpoint の識別子"
  }
}
*/
struct TrainReport {
    std::uint64_t samples{0};
    std::uint64_t steps{0};
    double loss{0.0};
    std::string checkpoint_id{};
};

/*
{
  "責務": { "Metrics": "検証用の経験で出した指標の名前と値の組" },
  "補足": ["指標の名前は手法ごとに決める。ゲームをまたいで数値を直接比べない（設計書 1.3）"]
}
*/
using Metrics = std::map<std::string, double>;

/*
{
  "責務": { "validate_training_config": "学習の設定の比率を検査する" },
  "処理": [
    "3つの比率が有限かつ [0, 1] であることを確かめる",
    "3つの比率の合計が 1 から 1e-9 以内であることを確かめる"
  ],
  "引数": { "config": "検査する学習の設定" },
  "戻り値": { "なし": "検査を通れば何もしない" },
  "エラー": { "std::invalid_argument": "比率が範囲外、または合計が 1 でない" }
}
*/
inline void validate_training_config(const TrainingConfig& config) {
    const double ratios[] = {config.self_play_ratio, config.league_ratio, config.external_ratio};
    for (const double ratio : ratios) {
        if (!std::isfinite(ratio) || ratio < 0.0 || ratio > 1.0) {
            throw std::invalid_argument("training ratio must be finite and within [0, 1]");
        }
    }
    const double total = config.self_play_ratio + config.league_ratio + config.external_ratio;
    if (std::abs(total - 1.0) > 1e-9) {
        throw std::invalid_argument("training ratios must sum to 1");
    }
}

/*
{
  "責務": { "validate_splits": "学習用と検証用の経験が対局単位で分かれているかを検査する" },
  "処理": [
    "各経験の outcome が empty でなければ [0, 1] であることを確かめる",
    "train に現れる game_id の集合を作る",
    "heldout の game_id が train の集合に含まれないことを確かめる"
  ],
  "引数": { "batch": "検査する経験の列（学習用と検証用の両方を含みうる）" },
  "戻り値": { "なし": "検査を通れば何もしない" },
  "エラー": { "std::invalid_argument": "同じ対局が両方に現れる、または outcome が範囲外" },
  "補足": ["同じ対局を train と heldout の両方に入れると、検証の値が過大になるため禁止する（設計書 4.4）"]
}
*/
template <class Move> inline void validate_splits(std::span<const Experience<Move>> batch) {
    std::set<std::string> train_games;
    for (const auto& experience : batch) {
        if (experience.outcome.has_value()) {
            const double value = *experience.outcome;
            if (!std::isfinite(value) || value < 0.0 || value > 1.0) {
                throw std::invalid_argument("outcome must be finite and within [0, 1]");
            }
        }
        if (experience.split == Split::train) {
            train_games.insert(experience.game_id);
        }
    }
    for (const auto& experience : batch) {
        if (experience.split == Split::heldout && train_games.contains(experience.game_id)) {
            throw std::invalid_argument("the same game must not appear in both train and heldout");
        }
    }
}

/*
{
  "責務": { "TrainerLike": "Trainer が満たす契約（学習、評価、checkpoint の保存と復元）を表す概念" },
  "要件": [
    "train(batch, config) は TrainReport を返す",
    "evaluate(batch) は Metrics を返す",
    "save_checkpoint(std::ostream&) と load_checkpoint(std::istream&) を持つ"
  ],
  "補足": [
    "保存先を path ではなく stream にして、ファイルシステムに依存しない試験を可能にする（設計書 4.4 の変更点）",
    "既存の tools/reference_trainer の Trainer との統合は #211 で決める"
  ]
}
*/
template <class T, class Move>
concept TrainerLike = requires(T& trainer, std::span<const Experience<Move>> batch, const TrainingConfig& config,
                               std::ostream& out, std::istream& in) {
    { trainer.train(batch, config) } -> std::same_as<TrainReport>;
    { trainer.evaluate(batch) } -> std::same_as<Metrics>;
    trainer.save_checkpoint(out);
    trainer.load_checkpoint(in);
};

/*
{
  "責務": { "checked_train": "学習用の経験だけを検査してから Trainer::train を呼ぶ" },
  "処理": [
    "config の比率を validate_training_config で検査する",
    "batch の各経験の split が train であることを確かめる",
    "batch 全体を validate_splits で検査する",
    "trainer.train(batch, config) を呼んで結果を返す"
  ],
  "引数": {
    "trainer": "学習を行う Trainer",
    "batch": "学習用の経験の列",
    "config": "学習の設定"
  },
  "戻り値": { "report": "Trainer::train の結果" },
  "エラー": { "std::invalid_argument": "比率の違反、heldout の経験の混入、対局の分割違反" },
  "副作用": { "trainer": "Trainer の状態が学習により更新される" }
}
*/
template <class T, class Move>
    requires TrainerLike<T, Move>
TrainReport checked_train(T& trainer, std::span<const Experience<Move>> batch, const TrainingConfig& config) {
    validate_training_config(config);
    for (const auto& experience : batch) {
        if (experience.split != Split::train) {
            throw std::invalid_argument("checked_train accepts only train experiences");
        }
    }
    validate_splits(batch);
    return trainer.train(batch, config);
}

/*
{
  "責務": { "checked_evaluate": "検証用の経験だけを検査してから Trainer::evaluate を呼ぶ" },
  "処理": [
    "batch の各経験の split が heldout であることを確かめる",
    "trainer.evaluate(batch) を呼んで結果を返す"
  ],
  "引数": {
    "trainer": "評価を行う Trainer",
    "batch": "検証用の経験の列"
  },
  "戻り値": { "metrics": "Trainer::evaluate の結果" },
  "エラー": { "std::invalid_argument": "train の経験が混入している" },
  "副作用": { "trainer": "評価のみで Trainer の状態は変えない（実装の規則）" }
}
*/
template <class T, class Move>
    requires TrainerLike<T, Move>
Metrics checked_evaluate(T& trainer, std::span<const Experience<Move>> batch) {
    for (const auto& experience : batch) {
        if (experience.split != Split::heldout) {
            throw std::invalid_argument("checked_evaluate accepts only heldout experiences");
        }
    }
    return trainer.evaluate(batch);
}

/*
{
  "責務": { "GameAdapterLike": "Strategy とゲーム固有部分の境界（盤面・合法手・終局）を表す概念" },
  "要件": [
    "型 State、Action を持つ。Action は == で比較できる",
    "legal_actions(state) は合法手の列、apply(state, action) は後継局面を返す（引数は変更しない）",
    "is_terminal(state) は終局なら true、outcome(state, viewer) は終局局面の viewer 視点の有限値を返す",
    "side_to_move(state) は手番の席（0 始まり）を返す"
  ],
  "補足": [
    "名前と型は Game AI 契約（#208 の GameAdapter）に揃える。side_to_move は本契約で追加した要件（#205）",
    "観測（hidden）と確率事象の拡張は含めない（#210、#212）"
  ]
}
*/
template <class G>
concept GameAdapterLike =
    std::equality_comparable<typename G::Action> &&
    requires(const G& game, const typename G::State& state, const typename G::Action& action, std::uint32_t viewer) {
        { game.legal_actions(state) } -> std::same_as<std::vector<typename G::Action>>;
        { game.apply(state, action) } -> std::same_as<typename G::State>;
        { game.is_terminal(state) } -> std::same_as<bool>;
        { game.outcome(state, viewer) } -> std::same_as<double>;
        { game.side_to_move(state) } -> std::same_as<std::uint32_t>;
    };

/*
{
  "責務": { "EvaluatingGameAdapterLike": "1手読みや固定深さ探索が使う、局面の静的評価を持つ Adapter を表す概念" },
  "要件": [ "evaluate(state, viewer) は viewer 視点の有限値を返す。大きいほど viewer に有利" ]
}
*/
template <class G>
concept EvaluatingGameAdapterLike =
    GameAdapterLike<G> && requires(const G& game, const typename G::State& state, std::uint32_t viewer) {
        { game.evaluate(state, viewer) } -> std::same_as<double>;
    };

} // namespace kadoka::ai_technique
