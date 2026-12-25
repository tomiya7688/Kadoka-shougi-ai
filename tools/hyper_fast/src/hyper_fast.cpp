#include "kadoka/hyper_fast/hyper_fast.hpp"

#include "kadoka/best/manifest.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/opening/opening_provider.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <map>
#include <new>
#include <stdexcept>

namespace kadoka::shogi::hyper_fast {

namespace {

// 同一局面が 4 回出現するには少なくとも 13 局面の履歴が要る（Core の千日手判定の前提）
constexpr std::size_t kRepetitionMinHistory = 13;
// コンテキストのアラインメント（キャッシュライン）
constexpr std::size_t kContextAlignment = 64;

/*
{
  "責務": { "escape_json": "JSON 文字列に入れる値をエスケープする" },
  "引数": { "text": "元の文字列" },
  "戻り値": { "escaped": "引用符とバックスラッシュと制御文字を退避した文字列" }
}
*/
std::string escape_json(const std::string& text) {
    std::string out;
    for (const char ch : text) {
        if (ch == '"' || ch == '\\') {
            out.push_back('\\');
            out.push_back(ch);
        } else if (static_cast<unsigned char>(ch) < 0x20) {
            char buffer[8];
            std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned>(ch));
            out += buffer;
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

/*
{
  "責務": { "timeline_json": "(work, 値) の列を JSON 配列にする" },
  "引数": { "timeline": "(work unit, 値) の列" },
  "戻り値": { "json": "[[work,value],...] 形式の文字列" }
}
*/
std::string timeline_json(const std::vector<std::pair<std::uint32_t, int>>& timeline) {
    std::string out = "[";
    for (std::size_t i = 0; i < timeline.size(); ++i) {
        if (i > 0) {
            out += ",";
        }
        out += "[" + std::to_string(timeline[i].first) + "," + std::to_string(timeline[i].second) + "]";
    }
    return out + "]";
}

/*
{
  "責務": { "loses_by_repetition": "着手が連続王手の千日手で自分の負けになるかを、実対局の履歴で判定する" },
  "処理": ["履歴が 13 局面未満なら判定しない", "履歴の末尾へ着手後の局面を足して Core の adjudicate_repetition に渡す"],
  "引数": { "history": "実対局の履歴", "position": "探索対象の局面", "move": "候補の着手" },
  "戻り値": { "loses": "自分が反則負けになるなら true" }
}
*/
bool loses_by_repetition(std::span<const Position> history, const Position& position, const Move& move) {
    if (history.size() + 1 < kRepetitionMinHistory) {
        return false;
    }
    std::vector<Position> extended(history.begin(), history.end());
    extended.push_back(position.after_move(move));
    const RepetitionStatus status = adjudicate_repetition(extended).status;
    return (position.side_to_move() == Color::Black && status == RepetitionStatus::BlackLosesPerpetualCheck) ||
           (position.side_to_move() == Color::White && status == RepetitionStatus::WhiteLosesPerpetualCheck);
}

/*
{
  "責務": { "build_trajectory": "C コアのイベント列から、候補ごとの trajectory を組み立てる" },
  "処理": ["イベントを候補の添字ごとに集める", "初期順位・最終順位・best 初出・外した時点・戻した時点を求める"],
  "引数": { "core": "コンテキスト", "legal": "正本の合法手", "chosen": "選んだ合法手の添字", "work_units": "判断全体の work unit 数" },
  "戻り値": { "candidates": "候補ごとの記録（採点した候補だけ）" }
}
*/
std::vector<CandidateTrajectory> build_trajectory(const hf_context* core, const std::vector<Move>& legal, int chosen,
                                                  std::uint64_t work_units) {
    std::vector<CandidateTrajectory> out(legal.size());
    std::vector<bool> seen(legal.size(), false);
    std::uint32_t overflow = 0;
    const std::uint32_t count = hf_trajectory_count(core, &overflow);
    for (std::uint32_t i = 0; i < count; ++i) {
        hf_traj_event event{};
        if (hf_trajectory_get(core, i, &event) != 0 || event.index >= legal.size()) {
            continue;
        }
        CandidateTrajectory& entry = out[event.index];
        seen[event.index] = true;
        switch (event.kind) {
        case 0:
        case 1:
        case 3:
        case 5:
            entry.rank_timeline.emplace_back(event.work, event.rank);
            entry.score_timeline.emplace_back(event.work, event.score);
            if (event.kind == 3) {
                entry.revived_at = event.work;
            }
            break;
        case 2:
            entry.dropped_at = event.work;
            break;
        case 4:
            if (entry.first_seen_best_at < 0) {
                entry.first_seen_best_at = event.work;
            }
            break;
        default:
            break;
        }
    }
    std::vector<CandidateTrajectory> result;
    for (std::size_t index = 0; index < legal.size(); ++index) {
        if (!seen[index]) {
            continue;
        }
        hf_entry entry{};
        std::int32_t initial = -1;
        std::int32_t final_rank = -1;
        (void)hf_candidate_by_index(core, static_cast<std::uint32_t>(index), &entry, &initial, &final_rank);
        CandidateTrajectory item = std::move(out[index]);
        item.move_usi = move_to_usi(legal[index]);
        item.initial_rank = initial;
        item.final_rank = final_rank;
        item.work_units = work_units;
        item.selected = static_cast<int>(index) == chosen;
        result.push_back(std::move(item));
    }
    return result;
}

} // namespace

/*
{
  "責務": { "to_core_position": "正本の Position を C コアの compact working state へ変換する" },
  "処理": ["盤面は同じ升の並びなので 81 バイトをそのまま写す", "後手は駒コードに HF_COLOR_WHITE_BIT を足す"],
  "引数": { "position": "正本の局面" },
  "戻り値": { "converted": "変換済みの局面" }
}
*/
hf_position to_core_position(const Position& position) {
    hf_position out{};
    const Board& board = position.board();
    for (std::size_t i = 0; i < board.size(); ++i) {
        const Piece& piece = board[i];
        out.board[i] = piece.type == PieceType::None
                           ? 0
                           : static_cast<std::uint8_t>(static_cast<std::uint8_t>(piece.type) |
                                                       (piece.color == Color::White ? HF_COLOR_WHITE_BIT : 0u));
    }
    for (std::size_t i = 0; i < 7; ++i) {
        out.hands[0][i] = position.hands().black[i];
        out.hands[1][i] = position.hands().white[i];
    }
    out.side = position.side_to_move() == Color::White ? 1 : 0;
    return out;
}

/*
{
  "責務": { "to_core_move": "正本の Move を C コアの着手へ変換する" },
  "引数": { "move": "正本の着手" },
  "戻り値": { "converted": "コアの着手" }
}
*/
hf_move to_core_move(const Move& move) {
    hf_move out{};
    out.to = static_cast<std::uint8_t>((move.to.rank - 1) * 9 + (move.to.file - 1));
    out.from = move.from ? static_cast<std::uint8_t>((move.from->rank - 1) * 9 + (move.from->file - 1))
                         : static_cast<std::uint8_t>(HF_NO_SQUARE);
    out.drop_piece = static_cast<std::uint8_t>(move.drop_piece);
    out.promote = move.promote ? 1 : 0;
    return out;
}

/*
{
  "責務": { "same_core_move": "2 つの正本の手が C コアの着手として同じかを判定する" },
  "引数": { "a": "比較する手", "b": "比較する手" },
  "戻り値": { "same": "同じなら true" }
}
*/
bool same_core_move(const Move& a, const Move& b) {
    const hf_move x = to_core_move(a);
    const hf_move y = to_core_move(b);
    return x.from == y.from && x.to == y.to && x.drop_piece == y.drop_piece && x.promote == y.promote;
}

/*
{
  "責務": { "from_core_move": "C コアの着手を正本の Move へ戻す" },
  "引数": { "move": "コアの着手" },
  "戻り値": { "converted": "正本の着手" }
}
*/
Move from_core_move(const hf_move& move) {
    Move out{};
    out.to = Square{static_cast<std::uint8_t>(move.to % 9 + 1), static_cast<std::uint8_t>(move.to / 9 + 1)};
    if (move.from != HF_NO_SQUARE) {
        out.from = Square{static_cast<std::uint8_t>(move.from % 9 + 1), static_cast<std::uint8_t>(move.from / 9 + 1)};
    }
    out.drop_piece = static_cast<PieceType>(move.drop_piece);
    out.promote = move.promote != 0;
    return out;
}

/*
{
  "責務": { "stop_reason_name": "C コアの停止理由を名前にする" },
  "引数": { "reason": "hf_stop_reason の値" },
  "戻り値": { "name": "停止理由の名前" }
}
*/
std::string stop_reason_name(std::uint32_t reason) {
    switch (reason) {
    case HF_STOP_NONE:
        return "running";
    case HF_STOP_CONVERGED:
        return "converged";
    case HF_STOP_WORK_LIMIT:
        return "work_limit";
    case HF_STOP_DEADLINE:
        return "deadline";
    case HF_STOP_CANCEL:
        return "cancel";
    case HF_STOP_SINGLE_MOVE:
        return "single_move";
    case HF_STOP_PROBE_LIMIT:
        return "probe_limit";
    case HF_STOP_NO_MOVES:
        return "no_moves";
    default:
        return "unknown";
    }
}

/*
{
  "責務": { "make_provenance": "設定から dataset provenance を作る" },
  "引数": { "config": "個体の設定" },
  "戻り値": { "provenance": "由来" }
}
*/
DatasetProvenance make_provenance(const HyperFastConfig& config) {
    DatasetProvenance provenance;
    provenance.engine = std::string(kHyperFastRegistryId) + "/" + hf_core_version();
    provenance.checkpoint = config.preset_id == 0 ? "preset_default_v1" : "preset_learned_tiny_v1";
    std::map<std::string, std::string> settings{
        {"preset_id", std::to_string(config.preset_id)},
        {"fixed_work_units", std::to_string(config.fixed_work_units)},
        {"default_time_ms", std::to_string(config.default_time_ms)},
        {"hard_deadline_ms", std::to_string(config.hard_deadline_ms)},
        {"scan_only", config.scan_only ? "1" : "0"},
        {"core", hf_core_version()},
    };
    // 定跡を使う個体だけ供給源の名前を hash に入れる（使わない個体の hash は変えない。Issue #503）
    if (config.opening_provider) {
        settings.emplace("opening_provider", config.opening_provider->name());
    }
    provenance.config_hash = best::compute_config_hash(settings);
    provenance.c_core_version = hf_core_version();
    provenance.budget_class = config.budget_class;
    provenance.hardware_profile = config.hardware_profile;
    return provenance;
}

/*
{
  "責務": { "trajectory_to_json": "1 回の判断の candidate trajectory を 1 行の JSON にする" },
  "引数": { "decision": "判断の記録" },
  "戻り値": { "json": "改行を含まない JSON 文字列" }
}
*/
std::string trajectory_to_json(const DecisionTrajectory& decision) {
    const DatasetProvenance& p = decision.provenance;
    std::string out = "{\"schema_version\":" + std::to_string(p.trajectory_schema_version);
    out += ",\"provenance\":{\"source_ai\":\"" + escape_json(p.source_ai) + "\",\"engine\":\"" + escape_json(p.engine) +
           "\",\"checkpoint\":\"" + escape_json(p.checkpoint) + "\",\"config_hash\":\"" + escape_json(p.config_hash) +
           "\",\"c_core_version\":\"" + escape_json(p.c_core_version) + "\",\"budget_class\":\"" +
           escape_json(p.budget_class) + "\",\"hardware_profile\":\"" + escape_json(p.hardware_profile) + "\"}";
    out += ",\"position_id\":\"" + escape_json(decision.position_id) + "\",\"side\":\"" + escape_json(decision.side) +
           "\",\"selected_move\":\"" + escape_json(decision.selected_move) + "\",\"stop_reason\":\"" +
           escape_json(decision.stop_reason) + "\",\"final_result\":\"" + escape_json(decision.final_result) + "\"";
    out += ",\"candidates\":[";
    for (std::size_t i = 0; i < decision.candidates.size(); ++i) {
        const CandidateTrajectory& c = decision.candidates[i];
        if (i > 0) {
            out += ",";
        }
        out += "{\"move\":\"" + escape_json(c.move_usi) + "\",\"initial_rank\":" + std::to_string(c.initial_rank) +
               ",\"final_rank\":" + std::to_string(c.final_rank) +
               ",\"rank_timeline\":" + timeline_json(c.rank_timeline) +
               ",\"score_timeline\":" + timeline_json(c.score_timeline) +
               ",\"work_units\":" + std::to_string(c.work_units) +
               ",\"first_seen_best_at\":" + std::to_string(c.first_seen_best_at) +
               ",\"dropped_at\":" + std::to_string(c.dropped_at) + ",\"revived_at\":" + std::to_string(c.revived_at) +
               ",\"selected\":" + (c.selected ? "true" : "false") +
               ",\"teacher_value\":" + (c.teacher_value ? std::to_string(*c.teacher_value) : std::string("null")) + "}";
    }
    return out + "]}";
}

/*
{
  "責務": { "write_trajectory_jsonl": "candidate trajectory を 1 判断 1 行の JSON Lines として追記する" },
  "処理": ["出力先を追記モードで開く", "判断ごとに trajectory_to_json の 1 行と改行を書く", "閉じる時に書き込みの失敗を確かめる"],
  "引数": { "path": "出力先（既存なら末尾へ追記）", "decisions": "判断の記録の列" },
  "戻り値": { "written": "書いた行数" },
  "エラー": { "std::runtime_error": "出力先を開けない時、または書き込みに失敗した時" },
  "副作用": "出力先ファイルへ追記する"
}
*/
std::size_t write_trajectory_jsonl(const std::string& path, std::span<const DecisionTrajectory> decisions) {
    std::FILE* file = std::fopen(path.c_str(), "ab");
    if (file == nullptr) {
        throw std::runtime_error("cannot open trajectory file: " + path);
    }
    std::size_t written = 0;
    for (const DecisionTrajectory& decision : decisions) {
        const std::string line = trajectory_to_json(decision) + "\n";
        if (std::fwrite(line.data(), 1, line.size(), file) != line.size()) {
            std::fclose(file);
            throw std::runtime_error("cannot write trajectory file: " + path);
        }
        ++written;
    }
    if (std::fclose(file) != 0) {
        throw std::runtime_error("cannot close trajectory file: " + path);
    }
    return written;
}

/*
{
  "責務": { "ContextDeleter::operator()":"アラインメント付きで確保したコンテキストを解放する" },
  "引数": { "context": "解放するコンテキスト（NULL 可）" }
}
*/
void HyperFastRunner::ContextDeleter::operator()(hf_context* context) const noexcept {
    ::operator delete(static_cast<void*>(context), std::align_val_t{kContextAlignment});
}

/*
{
  "責務": { "HyperFastRunner": "設定を受けてコンテキストを確保・初期化する" },
  "引数": { "config": "個体の設定" },
  "エラー": { "std::invalid_argument": "未知の preset_id" }
}
*/
HyperFastRunner::HyperFastRunner(HyperFastConfig config) : config_(std::move(config)) {
    hf_params params{};
    if (hf_params_preset(&params, config_.preset_id) != 0) {
        throw std::invalid_argument("hyper fast preset_id is unknown");
    }
    void* memory = ::operator new(hf_context_size(), std::align_val_t{kContextAlignment});
    context_.reset(static_cast<hf_context*>(memory));
    if (hf_init(context_.get(), &params) != 0) {
        throw std::invalid_argument("hyper fast context could not be initialized");
    }
    hf_enable_trajectory(context_.get(), config_.record_trajectory ? 1 : 0);
    core_moves_.reserve(HF_MAX_MOVES);
}

HyperFastRunner::~HyperFastRunner() = default;

/*
{
  "責務": { "set_params": "C コアの重みを差し替えてコンテキストを初期化し直す" },
  "引数": { "params": "新しい重み" },
  "副作用": { "context_": "探索状態は消える" },
  "エラー": { "std::invalid_argument": "初期化に失敗" }
}
*/
void HyperFastRunner::set_params(const hf_params& params) {
    if (hf_init(context_.get(), &params) != 0) {
        throw std::invalid_argument("hyper fast context could not be initialized");
    }
    hf_enable_trajectory(context_.get(), config_.record_trajectory ? 1 : 0);
}

/*
{
  "責務": { "core": "C コアのコンテキストを返す" },
  "戻り値": { "context": "コンテキストのポインタ" }
}
*/
hf_context* HyperFastRunner::core() noexcept {
    return context_.get();
}

/*
{
  "責務": { "config": "設定を返す" },
  "戻り値": { "config": "設定" }
}
*/
const HyperFastConfig& HyperFastRunner::config() const noexcept {
    return config_;
}

/*
{
  "責務": { "run_prepared": "合法手を C コアの形へ変えて begin し、指定の停止条件で run する" },
  "引数": { "position": "局面", "legal": "正本の合法手", "limits": "コアの停止条件" },
  "戻り値": { "snapshot": "終了時の snapshot" },
  "エラー": { "std::invalid_argument": "合法手が上限を超える" }
}
*/
hf_snapshot HyperFastRunner::run_prepared(const Position& position, const std::vector<Move>& legal,
                                          const hf_limits& limits) {
    if (legal.size() > HF_MAX_MOVES) {
        throw std::invalid_argument("hyper fast legal move count exceeds the core limit");
    }
    core_moves_.clear();
    for (const Move& move : legal) {
        core_moves_.push_back(to_core_move(move));
    }
    const hf_position converted = to_core_position(position);
    if (hf_begin(context_.get(), &converted, core_moves_.data(), static_cast<std::uint32_t>(core_moves_.size())) != 0) {
        throw std::invalid_argument("hyper fast begin rejected the position");
    }
    hf_snapshot snapshot{};
    (void)hf_run(context_.get(), &limits, &snapshot);
    return snapshot;
}

/*
{
  "責務": { "select_opening_hint": "定跡の候補から、合法手のうち信頼度×重みが最大の手を選ぶ（Issue #503）" },
  "処理": ["局面の SFEN を識別子に定跡の候補を取る", "合法手に含まれない候補は捨てる", "同点は先に並んだ候補を選ぶ（決定的）"],
  "引数": { "provider": "定跡の供給源", "position": "局面", "legal": "正本の合法手" },
  "戻り値": { "hint": "選んだ手。使える候補が無ければ nullopt" },
  "副作用": { "なし": "探索は変更しない。hint は加点だけに使われる" }
}
*/
std::optional<Move> select_opening_hint(const kadoka::opening::OpeningProvider& provider, const Position& position,
                                        const std::vector<Move>& legal) {
    std::optional<Move> best;
    double best_score = -1.0;
    for (const kadoka::opening::OpeningCandidate& candidate : provider.candidates(position.to_sfen())) {
        const bool is_legal = std::any_of(legal.begin(), legal.end(),
                                          [&](const Move& move) { return same_core_move(move, candidate.move); });
        if (!is_legal) {
            continue;
        }
        const double score = candidate.confidence * candidate.weight;
        if (!best || score > best_score) {
            best = candidate.move;
            best_score = score;
        }
    }
    return best;
}

/*
{
  "責務": { "run": "履歴つきの探索を 1 回実行し、期限までに必ず合法な best_so_far を返す" },
  "処理": ["履歴を検証し、終端なら着手なしで返す", "合法手を取って変換し、fallback を確保する", "期限と work 上限を決めて C コアを動かす", "千日手の反則負けになる手を避けて最終手を決める"],
  "引数": { "position": "局面", "history": "履歴", "limits": "上限", "cancel": "中断旗" },
  "戻り値": { "outcome": "探索結果と最終状態" },
  "エラー": { "std::invalid_argument": "履歴が空、または末尾が局面と不一致" }
}
*/
HyperFastOutcome HyperFastRunner::run(const Position& position, std::span<const Position> history,
                                      const SearchLimits& limits, const std::atomic<std::int32_t>* cancel) {
    const std::uint64_t started = hf_now_ns();
    if (history.empty()) {
        throw std::invalid_argument("hyper fast history must not be empty");
    }
    if (!detail::same_position(history.back(), position)) {
        throw std::invalid_argument("hyper fast history must end at the searched position");
    }
    HyperFastOutcome outcome;
    const std::string name(kHyperFastRegistryId);

    const TerminalPositionResult terminal = adjudicate_terminal_position(position);
    if (terminal.status != TerminalPositionStatus::Ongoing) {
        outcome.stop = "terminal";
        outcome.result.info = name + " stop=terminal";
        outcome.total_ns = hf_now_ns() - started;
        return outcome;
    }
    const std::uint64_t legal_start = hf_now_ns();
    outcome.legal_moves = generate_legal_moves(position);
    outcome.legal_ns = hf_now_ns() - legal_start;
    if (outcome.legal_moves.empty()) {
        outcome.stop = "no_legal_moves";
        outcome.result.info = name + " stop=no_legal_moves";
        outcome.total_ns = hf_now_ns() - started;
        return outcome;
    }

    // 期限: time_limit と hard deadline の小さい方。どちらも無く固定 work も無ければ既定時間
    std::int64_t deadline_ms = config_.hard_deadline_ms;
    if (limits.time_limit) {
        deadline_ms = std::min<std::int64_t>(deadline_ms, std::max<std::int64_t>(0, limits.time_limit->count()));
    } else if (config_.fixed_work_units == 0 && !limits.node_limit) {
        deadline_ms = std::min(deadline_ms, config_.default_time_ms);
    }
    hf_limits core_limits{};
    core_limits.deadline_ns = started + static_cast<std::uint64_t>(deadline_ms) * 1000000ULL;
    core_limits.cancel = reinterpret_cast<const volatile std::int32_t*>(cancel);
    core_limits.max_work_units = config_.fixed_work_units;
    if (limits.node_limit) {
        core_limits.max_work_units = core_limits.max_work_units == 0
                                         ? *limits.node_limit
                                         : std::min<std::uint64_t>(core_limits.max_work_units, *limits.node_limit);
    }
    if (config_.scan_only) {
        const std::uint64_t scan_units = outcome.legal_moves.size();
        core_limits.max_work_units = core_limits.max_work_units == 0
                                         ? scan_units
                                         : std::min<std::uint64_t>(core_limits.max_work_units, scan_units);
    }
    core_limits.timing = 0;

    core_moves_.clear();
    const std::uint64_t convert_start = hf_now_ns();
    for (const Move& move : outcome.legal_moves) {
        core_moves_.push_back(to_core_move(move));
    }
    const hf_position converted = to_core_position(position);
    outcome.convert_ns = hf_now_ns() - convert_start;
    if (outcome.legal_moves.size() > HF_MAX_MOVES ||
        hf_begin(context_.get(), &converted, core_moves_.data(), static_cast<std::uint32_t>(core_moves_.size())) != 0) {
        // コアの上限を超える局面は fallback の先頭手を返す
        outcome.result.best_move = outcome.legal_moves.front();
        outcome.chosen_index = 0;
        outcome.stop = "core_limit";
        outcome.result.info = name + " stop=core_limit";
        outcome.total_ns = hf_now_ns() - started;
        return outcome;
    }
    // 定跡の hint は局面ごとに設定し直す（hf_begin は hint を保つため、取り消してから渡す）
    hf_clear_hint(context_.get());
    if (config_.opening_provider) {
        if (const std::optional<Move> hint =
                select_opening_hint(*config_.opening_provider, position, outcome.legal_moves)) {
            hf_set_hint(context_.get(), to_core_move(*hint));
            outcome.opening_hint_used = true;
        }
    }
    (void)hf_run(context_.get(), &core_limits, &outcome.snapshot);

    // 順位の高い候補から、連続王手の千日手で負けにならない最初の手を選ぶ
    int chosen = outcome.snapshot.top_count > 0 ? outcome.snapshot.top[0].index : 0;
    const std::uint32_t ranks = std::min<std::uint32_t>(outcome.snapshot.top_count, 8);
    bool found = false;
    for (std::uint32_t rank = 0; rank < ranks && !found; ++rank) {
        const int index = outcome.snapshot.top[rank].index;
        if (!loses_by_repetition(history, position, outcome.legal_moves[static_cast<std::size_t>(index)])) {
            chosen = index;
            found = true;
        }
    }
    // 上位 8 手がすべて反則負けになる時は、残りの合法手から反則負けにならない手を探す（#503 の安全側の既定）
    for (std::size_t index = 0; index < outcome.legal_moves.size() && !found; ++index) {
        if (!loses_by_repetition(history, position, outcome.legal_moves[index])) {
            chosen = static_cast<int>(index);
            found = true;
        }
    }
    outcome.chosen_index = chosen;
    outcome.result.best_move = outcome.legal_moves[static_cast<std::size_t>(chosen)];
    hf_entry entry{};
    std::int32_t initial = -1;
    std::int32_t final_rank = -1;
    (void)hf_candidate_by_index(context_.get(), static_cast<std::uint32_t>(chosen), &entry, &initial, &final_rank);
    outcome.result.score_cp = outcome.snapshot.legal_count == 1 ? 0 : entry.score;
    outcome.result.nodes = outcome.snapshot.probes;
    outcome.result.depth = entry.stage;
    outcome.stop = stop_reason_name(outcome.snapshot.stop_reason);
    outcome.result.info = name + " stop=" + outcome.stop + " work=" + std::to_string(outcome.snapshot.work_units) +
                          " updates=" + std::to_string(outcome.snapshot.candidate_updates) +
                          " k=" + std::to_string(outcome.snapshot.active_k) +
                          " conf=" + std::to_string(outcome.snapshot.confidence) + " core=" + hf_core_version();
    outcome.total_ns = hf_now_ns() - started;

    if (config_.record_trajectory) {
        DecisionTrajectory decision;
        decision.provenance = make_provenance(config_);
        decision.position_id = position.to_sfen();
        decision.side = position.side_to_move() == Color::Black ? "b" : "w";
        decision.selected_move = move_to_usi(outcome.result.best_move);
        decision.stop_reason = outcome.stop;
        decision.candidates =
            build_trajectory(context_.get(), outcome.legal_moves, chosen, outcome.snapshot.work_units);
        outcome.trajectory = std::move(decision);
    }
    return outcome;
}

/*
{
  "責務": { "HyperFastEngine": "設定を受けて Engine を作る" },
  "引数": { "config": "個体の設定" }
}
*/
HyperFastEngine::HyperFastEngine(HyperFastConfig config) : runner_(std::move(config)) {}

/*
{
  "責務": { "name": "Registry ID と同じ名前を返す" },
  "戻り値": { "name": "hyper_fast" }
}
*/
std::string HyperFastEngine::name() const {
    return std::string(kHyperFastRegistryId);
}

/*
{
  "責務": { "search": "履歴なしの探索。局面だけを履歴とみなして履歴つき探索へ渡す" },
  "引数": { "position": "局面", "limits": "上限" },
  "戻り値": { "result": "探索結果" }
}
*/
SearchResult HyperFastEngine::search(const Position& position, const SearchLimits& limits) {
    const Position single[1] = {position};
    const SearchRequest request{position, limits, SearchHistoryView{std::span<const Position>(single, 1)}};
    return search(request);
}

/*
{
  "責務": { "history_aware": "履歴つき探索を実装しているため true を返す" },
  "戻り値": { "aware": "true" }
}
*/
bool HyperFastEngine::history_aware() const {
    return true;
}

/*
{
  "責務": { "search": "履歴つきの探索要求を処理し、直近の結果と判断記録を保持する" },
  "引数": { "request": "局面・上限・履歴" },
  "戻り値": { "result": "探索結果" },
  "エラー": { "std::invalid_argument": "履歴が空、または末尾が局面と一致しない" }
}
*/
SearchResult HyperFastEngine::search(const SearchRequest& request) {
    last_ = runner_.run(request.position, request.history.positions, request.limits, &cancel_);
    if (last_.trajectory) {
        log_.push_back(*last_.trajectory);
    }
    return last_.result;
}

/*
{
  "責務": { "request_cancel": "実行中または次の探索へ中断を要求する" },
  "副作用": { "cancel_": "1 になる" }
}
*/
void HyperFastEngine::request_cancel() noexcept {
    cancel_.store(1, std::memory_order_relaxed);
}

/*
{
  "責務": { "clear_cancel": "中断要求を取り消す" },
  "副作用": { "cancel_": "0 になる" }
}
*/
void HyperFastEngine::clear_cancel() noexcept {
    cancel_.store(0, std::memory_order_relaxed);
}

/*
{
  "責務": { "last_outcome": "直近の探索の最終状態を返す" },
  "戻り値": { "outcome": "直近の結果" }
}
*/
const HyperFastOutcome& HyperFastEngine::last_outcome() const noexcept {
    return last_;
}

/*
{
  "責務": { "runner": "実行器を返す" },
  "戻り値": { "runner": "実行器" }
}
*/
HyperFastRunner& HyperFastEngine::runner() noexcept {
    return runner_;
}

/*
{
  "責務": { "take_trajectory_log": "記録した判断を取り出して空にする" },
  "戻り値": { "log": "判断の記録" }
}
*/
std::vector<DecisionTrajectory> HyperFastEngine::take_trajectory_log() {
    std::vector<DecisionTrajectory> out;
    out.swap(log_);
    return out;
}

} // namespace kadoka::shogi::hyper_fast
