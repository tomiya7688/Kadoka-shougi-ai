#include "kadoka/ai_package/sandboxed_runner.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::shogi::ai_package {

namespace {

/*
{
  "責務": {
    "json_escape": "文字列をJSONの文字列リテラルの中身として安全な形へ変換する"
  },
  "引数": {
    "text": "変換する文字列（UTF-8 の多バイト文字はそのまま通す）"
  },
  "戻り値": {
    "escaped": "引用符や制御文字をエスケープした文字列"
  },
  "処理": [
    "引用符・バックスラッシュ・改行・タブ・復帰を2文字の表記へ変える",
    "その他の制御文字（0x20未満）は \\u00XX の形にする"
  ]
}
*/
std::string json_escape(std::string_view text) {
    // 16進の桁を表す文字列。\u00XX の下位2桁の変換に使う
    constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(text.size());
    for (const char c : text) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default: {
            const auto code = static_cast<unsigned char>(c);
            if (code < 0x20) {
                out += "\\u00";
                out += kHex[code >> 4];
                out += kHex[code & 0x0F];
            } else {
                out += c;
            }
            break;
        }
        }
    }
    return out;
}

/*
{
  "責務": {
    "bool_text": "真偽値をJSONの真偽リテラルへ変換する"
  },
  "引数": {
    "value": "変換する真偽値"
  },
  "戻り値": {
    "text": "true または false"
  }
}
*/
std::string bool_text(bool value) {
    return value ? "true" : "false";
}

/*
{
  "責務": {
    "optional_int_text": "任意の整数をJSONの数値またはnullへ変換する"
  },
  "引数": {
    "value": "変換する整数。空の場合がある"
  },
  "戻り値": {
    "text": "値があれば10進数の文字列、無ければ null"
  }
}
*/
std::string optional_int_text(const std::optional<int>& value) {
    return value ? std::to_string(*value) : std::string("null");
}

/*
{
  "責務": {
    "stream_text": "捕捉した出力の大きさと打ち切りの有無を、本文を除いたJSONオブジェクトへ変換する"
  },
  "引数": {
    "stream": "変換する捕捉結果"
  },
  "戻り値": {
    "json": "bytes・kept・truncated を持つJSONオブジェクト"
  },
  "処理": [
    "総バイト数・保持したバイト数・打ち切りの有無だけを書く"
  ]
}
*/
std::string stream_text(const CapturedStream& stream) {
    return "{\"bytes\":" + std::to_string(stream.total_bytes) + ",\"kept\":" + std::to_string(stream.text.size()) +
           ",\"truncated\":" + bool_text(stream.truncated) + "}";
}

/*
{
  "責務": {
    "find_option_problem": "オプションと起動設定の不備を探し、最初の1件の説明を返す"
  },
  "引数": {
    "options": "検査するオプション",
    "launch": "検査する起動設定"
  },
  "戻り値": {
    "problem": "不備の説明。問題がなければ空"
  },
  "処理": [
    "timeout と poll_interval が正の値で、poll_interval が timeout 以下であることを確認する",
    "作業ディレクトリが空でないことを確認する"
  ]
}
*/
std::optional<std::string> find_option_problem(const SandboxedRunnerOptions& options,
                                               const SandboxLaunchConfig& launch) {
    const std::chrono::milliseconds zero{0};
    if (options.timeout <= zero) {
        return std::string("timeout は正の値が必要です");
    }
    if (options.poll_interval <= zero) {
        return std::string("poll_interval は正の値が必要です");
    }
    if (options.poll_interval > options.timeout) {
        return std::string("poll_interval は timeout 以下が必要です");
    }
    if (launch.working_directory.empty()) {
        return std::string("作業ディレクトリが空です");
    }
    return std::nullopt;
}

/*
{
  "責務": {
    "collect_output": "子プロセスの出力を取り出し、流れごとに上限つきで報告へ捕捉する"
  },
  "引数": {
    "session": "出力を取り出す子プロセス",
    "report": "捕捉先の報告"
  },
  "処理": [
    "溜まっている出力のかたまりを発生順に、対応する流れの捕捉器へ渡す"
  ],
  "副作用": {
    "内部状態": "報告の捕捉結果を更新する"
  }
}
*/
void collect_output(ProcessSession& session, SandboxedRunnerExitReport& report) {
    for (const OutputChunk& chunk : session.drain_output()) {
        if (chunk.stream == StreamKind::standard_output) {
            report.standard_output.append(chunk.bytes);
        } else {
            report.standard_error.append(chunk.bytes);
        }
    }
}

} // namespace

/*
{
  "責務": {
    "CapturedStream::append": "出力のかたまりを上限まで取り込み、超えた分は捨てて打ち切りを記録する"
  },
  "処理": [
    "総バイト数を必ず加算する",
    "上限までの残り容量だけを text へ追加する",
    "総バイト数が上限を超えていれば truncated を立てる"
  ]
}
*/
void CapturedStream::append(std::string_view bytes) {
    total_bytes += bytes.size();
    if (text.size() < limit_bytes) {
        // 上限までの残り容量だけを取り込み、残りは捨てる
        const std::size_t room = limit_bytes - text.size();
        text.append(bytes.substr(0, std::min(room, bytes.size())));
    }
    truncated = total_bytes > limit_bytes;
}

/*
{
  "責務": {
    "sandboxed_runner_state_name": "進行段階を固定の英小文字の名前へ変換する"
  },
  "戻り値": {
    "name": "created 等の固定名"
  }
}
*/
std::string_view sandboxed_runner_state_name(SandboxedRunnerState state) noexcept {
    switch (state) {
    case SandboxedRunnerState::created:
        return "created";
    case SandboxedRunnerState::prepared:
        return "prepared";
    case SandboxedRunnerState::running:
        return "running";
    case SandboxedRunnerState::exited:
        return "exited";
    case SandboxedRunnerState::killed:
        return "killed";
    case SandboxedRunnerState::failed:
        return "failed";
    }
    return "unknown";
}

/*
{
  "責務": {
    "runner_outcome_name": "実行結果の種類を固定の英小文字の名前へ変換する"
  },
  "戻り値": {
    "name": "completed 等の固定名"
  }
}
*/
std::string_view runner_outcome_name(RunnerOutcome outcome) noexcept {
    switch (outcome) {
    case RunnerOutcome::completed:
        return "completed";
    case RunnerOutcome::nonzero_exit:
        return "nonzero_exit";
    case RunnerOutcome::crashed:
        return "crashed";
    case RunnerOutcome::timed_out:
        return "timed_out";
    case RunnerOutcome::cancelled:
        return "cancelled";
    case RunnerOutcome::policy_rejected:
        return "policy_rejected";
    case RunnerOutcome::refused_by_backend:
        return "refused_by_backend";
    case RunnerOutcome::refused_unisolated:
        return "refused_unisolated";
    case RunnerOutcome::launch_failed:
        return "launch_failed";
    case RunnerOutcome::invalid_config:
        return "invalid_config";
    case RunnerOutcome::internal_error:
        return "internal_error";
    }
    return "unknown";
}

/*
{
  "責務": {
    "sandboxed_runner_transition_allowed": "進行段階の遷移が許されるかを判定する（状態機械の定義）"
  },
  "戻り値": {
    "allowed": "許される遷移なら true"
  }
}
*/
bool sandboxed_runner_transition_allowed(SandboxedRunnerState from, SandboxedRunnerState to) noexcept {
    switch (from) {
    case SandboxedRunnerState::created:
        return to == SandboxedRunnerState::prepared || to == SandboxedRunnerState::failed;
    case SandboxedRunnerState::prepared:
        return to == SandboxedRunnerState::running || to == SandboxedRunnerState::failed;
    case SandboxedRunnerState::running:
        return to == SandboxedRunnerState::exited || to == SandboxedRunnerState::killed ||
               to == SandboxedRunnerState::failed;
    case SandboxedRunnerState::exited:
    case SandboxedRunnerState::killed:
    case SandboxedRunnerState::failed:
        // 終了した実行はどの段階へも戻らない
        return false;
    }
    return false;
}

/*
{
  "責務": {
    "SandboxedRunner::SandboxedRunner": "依存と設定を保持し、未実行の runner を作る"
  },
  "副作用": {
    "内部状態": "依存と設定を保持し、状態を created にする"
  }
}
*/
SandboxedRunner::SandboxedRunner(const SandboxBackend& backend, ProcessLauncher& launcher, ManifestPermissions manifest,
                                 SandboxLaunchConfig launch, SandboxedRunnerOptions options)
    : backend_(backend), launcher_(launcher), manifest_(std::move(manifest)), launch_(std::move(launch)),
      options_(std::move(options)) {}

/*
{
  "責務": {
    "SandboxedRunner::state": "現在の進行段階を返す"
  },
  "戻り値": {
    "state": "現在の段階"
  }
}
*/
SandboxedRunnerState SandboxedRunner::state() const noexcept {
    return state_;
}

/*
{
  "責務": {
    "SandboxedRunner::transition_to": "進行段階を遷移させ、許されない遷移なら例外にする"
  },
  "引数": {
    "next": "移る先の段階"
  },
  "エラー": {
    "std::logic_error": "状態機械で許されない遷移の場合"
  },
  "副作用": {
    "内部状態": "state_ を更新する"
  }
}
*/
void SandboxedRunner::transition_to(SandboxedRunnerState next) {
    if (!sandboxed_runner_transition_allowed(state_, next)) {
        throw std::logic_error(std::string("不正な状態遷移です: ") + std::string(sandboxed_runner_state_name(state_)) +
                               " -> " + std::string(sandboxed_runner_state_name(next)));
    }
    state_ = next;
}

/*
{
  "責務": {
    "SandboxedRunner::finish_failed": "失敗の結果を報告へ入れて、failed へ遷移させる"
  },
  "引数": {
    "report": "途中までの報告",
    "outcome": "失敗の種類",
    "message": "理由"
  },
  "戻り値": {
    "report": "失敗として確定した報告"
  },
  "副作用": {
    "内部状態": "state_ を failed にする"
  }
}
*/
SandboxedRunnerExitReport SandboxedRunner::finish_failed(SandboxedRunnerExitReport report, RunnerOutcome outcome,
                                                         std::string message) {
    // killed や exited からは遷移できないため、終端状態から例外中の報告を返す時は直接 failed にする。
    if (sandboxed_runner_transition_allowed(state_, SandboxedRunnerState::failed)) {
        transition_to(SandboxedRunnerState::failed);
    } else {
        state_ = SandboxedRunnerState::failed;
    }
    report.state = state_;
    report.outcome = outcome;
    report.message = std::move(message);
    return report;
}

/*
{
  "責務": {
    "SandboxedRunner::run": "方針の作成・判定・起動・監視・報告を一度だけ行い、最終結果を返す"
  },
  "処理": [
    "backend の名前と能力を取得する。例外は internal_error として報告する",
    "オプション検査、方針作成、backend の判定、隔離の要否の判定の順に進む",
    "判定を通った後だけ起動し、poll_interval ごとに出力を捕捉して終了を確認する",
    "timeout・キャンセルでは強制終了し、grace の間だけ終了を待つ"
  ],
  "戻り値": {
    "report": "構造化された最終報告。失敗でも必ず返す"
  },
  "エラー": {
    "std::logic_error": "2回目以降の呼び出し（状態機械の不正な遷移を含む）",
    "internal_error": "backend の名前・能力の取得、または起動前後の処理で例外が出た場合（報告として返す）"
  },
  "副作用": {
    "プロセス": "判定を通れば子プロセスを起動し、必要なら強制終了する",
    "内部状態": "状態を進める"
  }
}
*/
SandboxedRunnerExitReport SandboxedRunner::run() {
    if (started_) {
        throw std::logic_error("SandboxedRunner::run は1つの runner につき1回だけ呼べます");
    }
    started_ = true;

    SandboxedRunnerExitReport report{};
    report.standard_output.limit_bytes = options_.stdout_limit_bytes;
    report.standard_error.limit_bytes = options_.stderr_limit_bytes;

    // backend の名前と能力の取得も例外を出しうるため、失敗は internal_error として報告する
    SandboxCapabilityReport capabilities{};
    try {
        report.backend_name = backend_.name();
        capabilities = backend_.capabilities();
    } catch (const std::exception& failure) {
        return finish_failed(std::move(report), RunnerOutcome::internal_error,
                             std::string("backend の情報取得で例外が発生しました: ") + failure.what());
    }
    report.provides_isolation = capabilities.provides_isolation;

    // 1. オプションと起動設定の検査（不正なら何も起動しない）
    if (const auto problem = find_option_problem(options_, launch_)) {
        return finish_failed(std::move(report), RunnerOutcome::invalid_config, *problem);
    }

    // 2. manifest から既定拒否の方針を作る。失敗は方針の拒否として扱う
    SandboxPolicy policy{};
    try {
        policy = PolicyBuilder{}.build(manifest_);
    } catch (const SandboxPolicyError& error) {
        return finish_failed(std::move(report), RunnerOutcome::policy_rejected,
                             std::string("manifest から方針を作れませんでした: ") + error.what());
    }

    // 3〜5. backend の判定・起動の途中で例外が出ても、失敗の報告を必ず返す
    std::unique_ptr<ProcessSession> session;
    try {
        // 3. backend に起動前の判定を求める。拒否なら起動しない
        const SandboxPrepareResult decision = backend_.prepare(policy, launch_);
        report.unsupported_features = decision.unsupported_features;
        if (decision.status == SandboxPrepareStatus::refused) {
            return finish_failed(std::move(report), RunnerOutcome::refused_by_backend, decision.message);
        }

        // 4. 隔離が必要な方針を、未隔離で動く起動（隔離を提供しない backend、または強制できない項目を残した受理）で起動しない。
        //    backend の受理と runner の同意は別で、同意は options_.allow_unisolated で明示された場合だけ与える
        const bool runs_unisolated =
            !capabilities.provides_isolation || decision.status == SandboxPrepareStatus::accepted_unisolated;
        if (!required_enforcement(policy).empty() && runs_unisolated && !options_.allow_unisolated) {
            return finish_failed(
                std::move(report), RunnerOutcome::refused_unisolated,
                "隔離が必要な方針ですが、未隔離で起動することを許可されていないため起動を拒否しました");
        }

        // 5. 判定を通った後だけ起動する
        transition_to(SandboxedRunnerState::prepared);
        // 隔離を提供しない backend、または強制できない項目を残したまま受理された場合は未隔離として報告する
        report.unisolated = runs_unisolated;
        std::string error;
        session = launcher_.launch(launch_, error);
        if (!session) {
            return finish_failed(std::move(report), RunnerOutcome::launch_failed,
                                 "プロセスの起動に失敗しました: " + error);
        }
    } catch (const std::exception& failure) {
        return finish_failed(std::move(report), RunnerOutcome::internal_error,
                             std::string("起動前の処理で例外が発生しました: ") + failure.what());
    }
    transition_to(SandboxedRunnerState::running);

    // 6. 終了・timeout・キャンセルまで監視する。例外が出た時は子プロセスを止めてから報告する
    const SandboxedRunnerExitReport snapshot = report;
    try {
        return drive(*session, std::move(report));
    } catch (const std::exception& failure) {
        try {
            session->request_kill();
        } catch (...) {
            // 強制終了も失敗した場合は、元の例外の報告を優先する。
        }
        return finish_failed(snapshot, RunnerOutcome::internal_error,
                             std::string("監視中に例外が発生しました: ") + failure.what());
    }
}

/*
{
  "責務": {
    "SandboxedRunner::drive": "起動済みの子プロセスを、終了・timeout・キャンセルまで監視する"
  },
  "引数": {
    "session": "監視する子プロセス",
    "report": "途中までの報告"
  },
  "戻り値": {
    "report": "監視結果を入れた報告"
  },
  "処理": [
    "出力を取り出し、キャンセル要求を確認し、poll_interval だけ終了を待つ",
    "終了していれば結果を確定し、超えた時間が timeout 以上なら強制終了する"
  ],
  "副作用": {
    "プロセス": "必要なら子プロセスを強制終了する",
    "内部状態": "状態を進める"
  }
}
*/
SandboxedRunnerExitReport SandboxedRunner::drive(ProcessSession& session, SandboxedRunnerExitReport report) {
    const std::chrono::milliseconds slice = options_.poll_interval;
    for (;;) {
        collect_output(session, report);

        // キャンセル要求は待つ前に確認する
        if (options_.cancel_requested && options_.cancel_requested()) {
            return stop(session, std::move(report), RunnerOutcome::cancelled, "中止要求により強制終了しました");
        }

        // 論理時間は待った分だけ進める（実時計を読まない）
        report.elapsed += slice;
        if (std::optional<ProcessExit> exit = session.wait_for_exit(slice)) {
            // 終了と同じ区間に溜まった出力も取り込む
            collect_output(session, report);
            transition_to(SandboxedRunnerState::exited);
            report.state = state_;
            report.exit_code = exit->exit_code;
            report.signal = exit->signal;
            if (exit->signal) {
                report.outcome = RunnerOutcome::crashed;
                report.message = "子プロセスがシグナルで停止しました";
            } else if (exit->exit_code && *exit->exit_code == 0) {
                report.outcome = RunnerOutcome::completed;
                report.message = "正常に終了しました";
            } else {
                report.outcome = RunnerOutcome::nonzero_exit;
                report.message = "0以外の終了コードで終了しました";
            }
            return report;
        }

        if (report.elapsed >= options_.timeout) {
            return stop(session, std::move(report), RunnerOutcome::timed_out, "制限時間を超えたため強制終了しました");
        }
    }
}

/*
{
  "責務": {
    "SandboxedRunner::stop": "子プロセスを強制終了し、grace の間だけ終了を確認して報告を確定する"
  },
  "引数": {
    "session": "強制終了する子プロセス",
    "report": "途中までの報告",
    "outcome": "強制終了の理由（timed_out か cancelled）",
    "message": "理由の説明"
  },
  "戻り値": {
    "report": "強制終了後の報告"
  },
  "副作用": {
    "プロセス": "終了シグナルを送る",
    "内部状態": "状態を killed にする"
  }
}
*/
SandboxedRunnerExitReport SandboxedRunner::stop(ProcessSession& session, SandboxedRunnerExitReport report,
                                                RunnerOutcome outcome, std::string message) {
    transition_to(SandboxedRunnerState::killed);
    session.request_kill();

    // 強制終了の後、grace の回数だけ終了を確認する。終わらなければ終了情報は空のまま
    const std::chrono::milliseconds slice = options_.poll_interval;
    for (std::size_t i = 0; i < options_.kill_grace_polls; ++i) {
        report.elapsed += slice;
        if (std::optional<ProcessExit> exit = session.wait_for_exit(slice)) {
            report.exit_code = exit->exit_code;
            report.signal = exit->signal;
            break;
        }
    }
    collect_output(session, report);

    report.state = state_;
    report.outcome = outcome;
    report.message = std::move(message);
    return report;
}

/*
{
  "責務": {
    "summarize_sandboxed_runner_report": "報告の要約を、固定の順序のJSON文字列へ変換する（捕捉した本文は含めない）"
  },
  "引数": {
    "report": "要約する報告"
  },
  "戻り値": {
    "json": "state・outcome・終了情報・出力の大きさ・理由を持つJSON文字列"
  },
  "処理": [
    "文字列は JSON の規則に従ってエスケープする",
    "捕捉した出力の本文は含めず、バイト数と打ち切りの有無だけを書く"
  ]
}
*/
std::string summarize_sandboxed_runner_report(const SandboxedRunnerExitReport& report) {
    std::string json = "{";
    json += "\"state\":\"" + std::string(sandboxed_runner_state_name(report.state)) + "\"";
    json += ",\"outcome\":\"" + std::string(runner_outcome_name(report.outcome)) + "\"";
    json += ",\"backend\":\"" + json_escape(report.backend_name) + "\"";
    json += ",\"provides_isolation\":" + bool_text(report.provides_isolation);
    json += ",\"unisolated\":" + bool_text(report.unisolated);
    json += ",\"exit_code\":" + optional_int_text(report.exit_code);
    json += ",\"signal\":" + optional_int_text(report.signal);
    json += ",\"elapsed_ms\":" + std::to_string(report.elapsed.count());
    json += ",\"stdout\":" + stream_text(report.standard_output);
    json += ",\"stderr\":" + stream_text(report.standard_error);
    json += ",\"unsupported_features\":[";
    for (std::size_t i = 0; i < report.unsupported_features.size(); ++i) {
        if (i > 0) {
            json += ",";
        }
        json += "\"" + std::string(sandbox_feature_name(report.unsupported_features[i])) + "\"";
    }
    json += "],\"message\":\"" + json_escape(report.message) + "\"}";
    return json;
}

} // namespace kadoka::shogi::ai_package
