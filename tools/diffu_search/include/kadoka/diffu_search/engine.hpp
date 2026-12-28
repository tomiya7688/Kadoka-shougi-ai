#pragma once

#include "kadoka/diffu_search/denoiser.hpp"
#include "kadoka/engine.hpp"

#include <atomic>

namespace kadoka::diffu_search {

/*
{ "責務": { "Correction": "原手法（none）と、別拡張の整合性補正を区別する。replay は再生盤面で状態tokenを置換し、rerank は整合する系列を重く数える" } }
*/
enum class Correction { none, replay, rerank };

/*
{ "責務": { "FutureInfo": "未来情報の寄与を調べる ablation。blocked は a0 以外を MASK、shuffled は a0 以外を無作為な token にする" } }
*/
enum class FutureInfo { normal, blocked, shuffled };

/*
{ "責務": { "InferenceConfig": "推論の予算と方式" },
  "フィールド": { "steps": "denoise 回数", "samples": "生成する未来の本数", "seed": "乱数の種（同じ入力と種で同じ結果）", "correction": "整合性補正", "future": "未来情報の ablation" } }
*/
struct InferenceConfig {
    int steps{4};   // 仮の値（#444）
    int samples{2}; // 仮の値（#444）
    std::uint64_t seed{1};
    Correction correction{Correction::none};
    FutureInfo future{FutureInfo::normal};
};

/*
{ "責務": { "StopReason": "推論が終わった理由" } }
*/
enum class StopReason { completed, time_limit, node_limit, cancelled, terminal };

/*
{ "責務": { "Trace": "1回の推論の診断" },
  "フィールド": { "stop": "停止理由", "steps_completed": "根の分布へ反映した denoise 回数の合計", "samples_completed": "最後まで生成した本数", "forward_passes": "モデル呼出し数", "fallback": "denoise が1回も終わらず初期の合法手を使ったか", "root_entropy": "根の分布のエントロピー", "legal_prefix": "本数ごとの合法prefix長", "first_illegal": "本数ごとの最初の不合法位置", "state_tokens_checked・state_mismatches": "盤面整合性の集計", "reply_diversity": "生成した合法な相手応手の種類数", "root_moves・root_probability": "合法手と校正前の確率" } }
*/
struct Trace {
    StopReason stop{StopReason::completed};
    int steps_completed{0};
    int samples_completed{0};
    std::uint64_t forward_passes{0};
    bool fallback{false};
    double root_entropy{0.0};
    std::vector<int> legal_prefix;
    std::vector<int> first_illegal;
    std::size_t state_tokens_checked{0};
    std::size_t state_mismatches{0};
    std::size_t reply_diversity{0};
    std::vector<shogi::Move> root_moves;
    std::vector<double> root_probability;
};

/*
{ "責務": { "DiffuSearchEngine": "誰も知らないせかい。木探索をせず、未来を denoise しながら現在の合法手を選ぶ" },
  "フィールド": { "model_": "denoiser", "config_": "推論設定", "cancel_": "外部の取消フラグ", "trace_": "直近の診断" } }
*/
class DiffuSearchEngine final : public shogi::Engine {
  public:
    /*
    { "責務": { "DiffuSearchEngine": "モデルと推論設定を受け取る" }, "処理": ["回数と本数を検査する"],
      "引数": { "model": "denoiser", "config": "推論設定" }, "戻り値": [], "エラー": { "std::invalid_argument": "回数か本数が1未満" } }
    */
    DiffuSearchEngine(Denoiser model, const InferenceConfig& config);

    /*
    { "責務": { "name": "正式名を返す" }, "処理": ["固定の名前"], "引数": {}, "戻り値": { "name": "誰も知らないせかい" } }
    */
    [[nodiscard]] std::string name() const override {
        return "誰も知らないせかい";
    }

    /*
    { "責務": { "history_aware": "履歴を条件に使うことを示す" }, "処理": ["true を返す"], "戻り値": { "aware": "true" } }
    */
    [[nodiscard]] bool history_aware() const override {
        return true;
    }

    /*
    { "責務": { "set_cancel": "取消フラグを設定する" }, "処理": ["ポインタを保持する"],
      "引数": { "cancel": "借用するフラグ。null で解除" }, "戻り値": [] }
    */
    void set_cancel(const std::atomic<bool>* cancel) noexcept {
        cancel_ = cancel;
    }

    /*
    { "責務": { "trace": "直近の推論の診断を返す" }, "処理": ["参照を返す"], "引数": {}, "戻り値": { "trace": "診断" } }
    */
    [[nodiscard]] const Trace& trace() const noexcept {
        return trace_;
    }

    /*
    { "責務": { "search": "局面だけから着手を決める" }, "処理": ["1局面の履歴として履歴つき探索へ渡す"],
      "引数": { "position": "現局面", "limits": "時間・node（モデル呼出し数）の制限" }, "戻り値": { "result": "探索結果" } }
    */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    /*
    { "責務": { "search": "雑音の未来から反復 denoise し、合法な現在手を選ぶ" },
      "処理": ["合法手の先頭を fallback にする", "本数ごとに未来を一様雑音で初期化し、間引いた時刻を順に denoise する", "完了した回の a0 分布を本数ごとに保持し、平均する（最良値は使わない）", "時間・node・取消を呼出しの前に確かめる", "生成系列を Core で再生して診断する"],
      "引数": { "request": "局面・制限・履歴。次の手番は実際の盤面から再生成する" }, "戻り値": { "result": "合法手。終局・合法手なしは投了" },
      "副作用": { "trace_": "診断を置き換える" }, "エラー": { "std::invalid_argument": "履歴が空か末尾が局面と違う" },
      "補足": ["depth_limit は使わない（horizon はモデルで固定）"] }
    */
    [[nodiscard]] shogi::SearchResult search(const shogi::SearchRequest& request) override;

  private:
    Denoiser model_;
    InferenceConfig config_;
    const std::atomic<bool>* cancel_{nullptr};
    Trace trace_;
};

} // namespace kadoka::diffu_search
