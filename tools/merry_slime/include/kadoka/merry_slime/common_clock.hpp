#pragma once

// {
//   責務: [賢者メリースライムの共通時計（Clock・SteadyClock・ManualClock・Deadline）を提供する。統括頭脳の期限と専門AIの計測を、同じ時計の目盛りで測るための部品（Issue #443、#498）],
//   依存: [標準ライブラリのみ],
//   補足: [時計は単調増加の値（ミリ秒）を返す。取消の実行や超過の判定の変更は含まない。判定は既存の規則（自己申告）のまま。実時間の上限を用いた強制停止は取消契約（#498）の後に扱う]
// }

#include <chrono>

namespace kadoka::merry_slime {

// {
//   責務: [Clock: 単調増加の時刻（ミリ秒）を返す共通の時計の口],
//   補足: [同じ時計の値同士だけを比べる。値の絶対的な意味（起動からの経過など）は実装に依存する]
// }
class Clock {
  public:
    virtual ~Clock() = default;

    // {
    //   責務: [now_ms: 現在の時刻をミリ秒で返す],
    //   処理: [1: 実装の時計から現在の値を読む],
    //   引数: [なし],
    //   戻り値: [現在の時刻（ミリ秒、単調増加）],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] virtual double now_ms() const = 0;
};

// {
//   責務: [SteadyClock: std::chrono::steady_clock を使う実時間の時計],
//   補足: [本番の計測に使う。値は標準の単調時計の起点からのミリ秒]
// }
class SteadyClock final : public Clock {
  public:
    // {
    //   責務: [now_ms: 単調時計の現在値をミリ秒で返す],
    //   処理: [1: steady_clock の現在時刻を取る] [2: ミリ秒の浮動小数へ変換する],
    //   引数: [なし],
    //   戻り値: [現在の時刻（ミリ秒）],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] double now_ms() const override;
};

// {
//   責務: [ManualClock: 利用者が時刻を進める時計。試験で時間の経過を決定的に再現するために使う],
//   フィールド: [now: 現在の時刻（ミリ秒）]
// }
class ManualClock final : public Clock {
  public:
    // {
    //   責務: [ManualClock: 開始時刻を指定して時計を作る],
    //   処理: [1: 開始時刻が有限で0以上であることを確かめる] [2: 現在値として保持する],
    //   引数: [start_ms: 開始時刻（ミリ秒、0以上の有限値）],
    //   戻り値: [なし],
    //   副作用: [なし],
    //   エラー: [開始時刻が負・非有限なら invalid_argument]
    // }
    explicit ManualClock(double start_ms = 0.0);

    // {
    //   責務: [now_ms: 現在の時刻を返す],
    //   処理: [1: 保持している現在値を返す],
    //   引数: [なし],
    //   戻り値: [現在の時刻（ミリ秒）],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] double now_ms() const override;

    // {
    //   責務: [advance_ms: 時刻を指定した量だけ進める],
    //   処理: [1: 進める量が有限で0以上であることを確かめる] [2: 現在値に加える],
    //   引数: [delta_ms: 進める量（ミリ秒、0以上の有限値）],
    //   戻り値: [なし],
    //   副作用: [現在の時刻を変更する],
    //   エラー: [進める量が負・非有限なら invalid_argument]
    // }
    void advance_ms(double delta_ms);

  private:
    double now_ = 0.0;
};

// {
//   責務: [Deadline: 時計の開始時刻と予算から期限を作り、残り時間と期限切れを時計の値で判定する],
//   フィールド: [clock: 判定に使う時計（参照を保持し、所有しない）] [start_ms: 開始時刻] [budget_ms: 予算（ミリ秒）]
//   補足: [clock は Deadline より長く生存していなければならない]
// }
class Deadline {
  public:
    // {
    //   責務: [Deadline: 現在時刻を開始として予算付きの期限を作る],
    //   処理: [1: 予算が有限で0以上であることを確かめる] [2: 時計の現在値を開始時刻として保持する],
    //   引数: [clock: 判定に使う時計] [budget_ms: 予算（ミリ秒、0以上の有限値）],
    //   戻り値: [なし],
    //   副作用: [時計の現在値を読む],
    //   エラー: [予算が負・非有限なら invalid_argument]
    // }
    Deadline(const Clock& clock, double budget_ms);

    // {
    //   責務: [remaining_ms: 期限までの残り時間を返す],
    //   処理: [1: 現在値と開始時刻の差を予算から引く] [2: 負になれば0とする],
    //   引数: [なし],
    //   戻り値: [残り時間（ミリ秒、0以上）],
    //   副作用: [時計の現在値を読む],
    //   エラー: [なし]
    // }
    [[nodiscard]] double remaining_ms() const;

    // {
    //   責務: [expired: 期限を過ぎたかを返す],
    //   処理: [1: 残り時間が0なら真とする],
    //   引数: [なし],
    //   戻り値: [期限を過ぎていれば真],
    //   副作用: [時計の現在値を読む],
    //   エラー: [なし]
    // }
    [[nodiscard]] bool expired() const;

  private:
    const Clock* clock_;
    double start_ms_;
    double budget_ms_;
};

} // namespace kadoka::merry_slime
