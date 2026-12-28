#pragma once

#include "kadoka/position.hpp"
#include "kadoka/runtime/player_api.hpp"

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::shogi::runtime {

/*
{
  "責務": { "ScriptPlayerOutcome": "1回の指し手要求の結果の種類を表す" },
  "処理": [
    "Accepted: 合法な手が適用され、next_position が設定される",
    "Illegal: 不正な手。盤面と手番は変わらず、同じ局面で再要求できる",
    "Resigned: 投了。next_position は設定されない",
    "Error: 通信・応答の失敗。error_kind に理由が入る"
  ]
}
*/
enum class ScriptPlayerOutcome : std::uint8_t {
    Accepted,
    Illegal,
    Resigned,
    Error,
};

/*
{
  "責務": { "ScriptPlayerErrorKind": "Error 結果の原因を分類する" },
  "処理": [
    "Timeout: 応答行が時間内に届かなかった",
    "ChannelClosed: 子プロセスの終了や入出力の断絶で送受信できなかった",
    "MalformedAction: 応答行が PlayerAction の JSON として解釈できなかった"
  ]
}
*/
enum class ScriptPlayerErrorKind : std::uint8_t {
    None,
    Timeout,
    ChannelClosed,
    MalformedAction,
};

/*
{
  "責務": { "ChannelReadStatus": "受信の結果を分類する" },
  "処理": [
    "Line: 1行を受信した",
    "Timeout: 時間内に行が届かなかった",
    "Closed: 相手が終了し、これ以上の行が来ない"
  ]
}
*/
enum class ChannelReadStatus : std::uint8_t {
    Line,
    Timeout,
    Closed,
};

/*
{
  "責務": { "ChannelReadResult": "受信1回分の結果（状態と行の内容）を保持する" },
  "フィールド": {
    "status": "受信の分類",
    "line": "受信した1行（改行を除く）。status が Line の時だけ意味を持つ"
  }
}
*/
struct ChannelReadResult {
    ChannelReadStatus status{ChannelReadStatus::Closed};
    std::string line{};
};

/*
{
  "責務": { "ScriptPlayerTurnResult": "1回の指し手要求の結果を呼び出し側へ返す" },
  "フィールド": {
    "outcome": "結果の種類",
    "next_position": "Accepted の時だけ設定される、適用後の正規の局面",
    "error_kind": "Error の時の原因。それ以外は None",
    "detail": "原因の説明文（英語の例外文や日本語の補足を含む）"
  },
  "補足": ["入力の Position は変更されない。呼び出し側は next_position を採用するかを決める"]
}
*/
struct ScriptPlayerTurnResult {
    ScriptPlayerOutcome outcome{ScriptPlayerOutcome::Error};
    std::optional<Position> next_position{};
    ScriptPlayerErrorKind error_kind{ScriptPlayerErrorKind::None};
    std::string detail{};
};

/*
{
  "責務": { "ScriptPlayerChannel": "Script AI との1行単位の双方向通信口を抽象化する" },
  "処理": [
    "1行の JSON を送る",
    "時間制限付きで1行の JSON を受け取る"
  ],
  "補足": ["テストでは擬似チャンネル、本番では子プロセスの標準入出力を使う"]
}
*/
class ScriptPlayerChannel {
  public:
    virtual ~ScriptPlayerChannel() = default;

    /*
    {
      "責務": { "send_line": "1行を相手へ送る" },
      "処理": ["行末の改行を付けて書き込む", "書き込みに失敗したら false を返す"],
      "引数": { "line": "改行を含まない1行の JSON 文字列" },
      "戻り値": { "成功": "送信できた時 true" },
      "エラー": { "送信失敗": "相手が閉じている時は false（例外は投げない）" }
    }
    */
    [[nodiscard]] virtual bool send_line(const std::string& line) = 0;

    /*
    {
      "責務": { "receive_line": "時間制限付きで相手からの1行を受け取る" },
      "処理": ["受信バッファに改行があればその行を返す", "無ければ timeout まで待つ", "EOF なら Closed を返す"],
      "引数": { "timeout": "行を待つ最大時間" },
      "戻り値": { "result": "受信の分類と行の内容" },
      "エラー": { "時間切れ": "Timeout を返す（例外は投げない）" }
    }
    */
    [[nodiscard]] virtual ChannelReadResult receive_line(std::chrono::milliseconds timeout) = 0;
};

/*
{
  "責務": { "ScriptPlayerTransport": "Player API v1 の observation と action を Script AI と1手ずつ交換する" },
  "フィールド": {
    "channel_": "相手との通信口。所有する",
    "response_timeout_": "1手の応答を待つ最大時間",
    "broken_": "通信の失敗後 true。以後は送受信しない"
  },
  "処理": [
    "PlayerObservation を JSON 1行にして送る（見える情報だけ）",
    "応答行を PlayerAction として解釈する",
    "apply_player_action で合法性を判定し、結果を ActionResult として通知する",
    "失敗は ScriptPlayerErrorKind に分類して返す"
  ],
  "補足": [
    "不正な手は ActionResult の illegal として通知し、盤面を変えない。再要求は呼び出し側が行う",
    "合法手一覧・王手フラグ・繰り返し履歴・対局 ID は送らない（Player API v1 の仕様）",
    "Timeout・ChannelClosed・MalformedAction の後は通信を使わず、以後の要求は ChannelClosed を返す（遅れた応答を次の手に使わないため）",
    "再開する時は呼び出し側が通信口と転送器を作り直す。子プロセスは転送器の破棄で停止する"
  ]
}
*/
class ScriptPlayerTransport final {
  public:
    /*
    {
      "責務": { "ScriptPlayerTransport": "通信口と応答時間制限を受け取り、転送器を作る" },
      "処理": ["通信口の所有権を受け取る", "応答時間制限を保存する"],
      "引数": {
        "channel": "相手との通信口。null は許可しない",
        "response_timeout": "1手の応答を待つ最大時間。既定は 5000 ms（PersistentProcessBackendConfig と同じ）"
      },
      "エラー": { "std::invalid_argument": "channel が null の時" }
    }
    */
    explicit ScriptPlayerTransport(std::unique_ptr<ScriptPlayerChannel> channel,
                                   std::chrono::milliseconds response_timeout = std::chrono::milliseconds{5000});

    /*
    {
      "責務": { "request_action": "現在の局面と持ち時間を Script AI へ渡し、1手分の応答を適用する" },
      "処理": [
        "make_player_observation で見える情報だけを作り、JSON 1行で送る",
        "応答を受信し、タイムアウトや切断を Error に分類する",
        "応答を PlayerAction として解釈し、失敗は MalformedAction に分類する",
        "apply_player_action で判定し、ActionResult を相手へ通知する",
        "Accepted は次の局面を、Illegal と Resigned は局面なしの結果を返す"
      ],
      "引数": {
        "position": "現在の正規の局面。変更されない",
        "clock": "プレイヤーに見える持ち時間"
      },
      "戻り値": { "result": "ScriptPlayerTurnResult（outcome、next_position、error_kind、detail）" },
      "副作用": { "通信口": "observation と ActionResult を1行ずつ送信する" },
      "エラー": {
        "Timeout": "応答行が response_timeout 内に届かない",
        "ChannelClosed": "送信失敗、応答前後の EOF、または以前の失敗で通信を打ち切った後の要求",
        "MalformedAction": "応答行が PlayerAction として解釈できない",
        "std::invalid_argument": "clock に負の値がある時（呼び出し側の誤り。何も送信せず、通信は打ち切らない）"
      }
    }
    */
    [[nodiscard]] ScriptPlayerTurnResult request_action(const Position& position, const PlayerClock& clock = {});

  private:
    std::unique_ptr<ScriptPlayerChannel> channel_;
    std::chrono::milliseconds response_timeout_;
    bool broken_{false};
};

/*
{
  "責務": { "ProcessScriptPlayerChannel": "子プロセスの標準入出力を1行単位の通信口として扱う" },
  "フィールド": { "impl_": "子プロセス、パイプ、受信バッファを保持する実装詳細" },
  "処理": [
    "コンストラクタで子プロセスを起動し、標準入力と標準出力をパイプでつなぐ",
    "送信は標準入力へ改行付きで書く",
    "受信は標準出力から改行区切りで読む",
    "デストラクタで子プロセスを停止して回収する"
  ],
  "補足": [
    "POSIX は fork/exec とパイプ、Windows は CreateProcess と匿名パイプを使う",
    "送信は待たない。相手が読まずにパイプが満杯になった時は失敗にする",
    "64 KiB を超える受信行は切断扱いにする"
  ]
}
*/
class ProcessScriptPlayerChannel final : public ScriptPlayerChannel {
  public:
    /*
    {
      "責務": { "ProcessScriptPlayerChannel": "実行ファイルと引数から子プロセスを起動する" },
      "処理": ["標準入出力用のパイプを作る", "子プロセスを起動する", "親側の不要な端を閉じる"],
      "引数": {
        "executable": "起動する実行ファイル名またはパス（PATH を探索する）",
        "arguments": "実行ファイルに渡す引数（先頭の argv[0] は executable になる）"
      },
      "副作用": { "プロセス": "子プロセスを1つ起動する" },
      "エラー": {
        "std::runtime_error": "パイプの作成や子プロセスの起動に失敗した時（POSIX の exec 失敗は受信時の Closed になる）"
      }
    }
    */
    ProcessScriptPlayerChannel(std::string executable, std::vector<std::string> arguments);

    /*
    {
      "責務": { "~ProcessScriptPlayerChannel": "子プロセスを停止して回収し、パイプを閉じる" },
      "処理": ["標準入力と標準出力を閉じる", "子プロセスを強制終了する", "終了を待って回収する"],
      "副作用": { "プロセス": "子プロセスを終了させる" }
    }
    */
    ~ProcessScriptPlayerChannel() override;

    ProcessScriptPlayerChannel(const ProcessScriptPlayerChannel&) = delete;
    ProcessScriptPlayerChannel& operator=(const ProcessScriptPlayerChannel&) = delete;

    /*
    {
      "責務": { "send_line": "子プロセスの標準入力へ1行を書く" },
      "処理": ["改行を付ける", "待たずに書き込む", "POSIX では SIGPIPE を親へ漏らさない"],
      "引数": { "line": "改行を含まない1行" },
      "戻り値": { "成功": "全バイトを書けた時 true" },
      "副作用": { "標準入力": "1行を書き込む" },
      "エラー": { "書き込み失敗": "子プロセスが閉じている時、またはパイプが満杯の時は false" }
    }
    */
    [[nodiscard]] bool send_line(const std::string& line) override;

    /*
    {
      "責務": { "receive_line": "子プロセスの標準出力から時間制限付きで1行を読む" },
      "処理": ["受信バッファに改行があれば返す", "残り時間だけ待つ", "行が上限を超えたら Closed を返す", "読めたデータをバッファへ追加する", "EOF なら Closed を返す"],
      "引数": { "timeout": "行を待つ最大時間" },
      "戻り値": { "result": "Line（改行と末尾の CR を除いた行）、Timeout、Closed のいずれか" },
      "副作用": { "受信バッファ": "読み取った残りのデータを保持する" }
    }
    */
    [[nodiscard]] ChannelReadResult receive_line(std::chrono::milliseconds timeout) override;

  private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace kadoka::shogi::runtime
