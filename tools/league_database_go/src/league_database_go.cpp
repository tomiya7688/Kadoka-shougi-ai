#include "kadoka/league_database_go/league_database_go.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

namespace kadoka::shogi::league_db_go {

namespace {

// 暫定 #345: 戦略層の手数差を正規化する幅
constexpr double kStrategicPlyScale = 100.0;
// 暫定 #345: 戦略層の駒価値差を正規化する幅
constexpr double kStrategicMaterialScale = 20.0;
// 暫定 #345: 再解析 cp を sigmoid へ通す幅
constexpr double kReanalysisCpScale = 400.0;
// 暫定 #345: 中断・時間を確かめる観測の間隔
constexpr std::size_t kCancelCheckInterval = 1024;
// 千日手は同一局面 4 回が要るため、履歴が 13 局面以上の時だけ判定する（Core の判定と同じ）
constexpr std::size_t kRepetitionMinHistory = 13;
// 暫定 #345: 持ち駒の駒価値（歩・香・桂・銀・金・角・飛）
constexpr int kHandValues[7] = {1, 3, 3, 5, 6, 8, 10};

/*
{
  "責務": { "piece_value": "駒種の簡易な駒価値を返す（戦略層の材料）" },
  "引数": { "type": "駒種" },
  "戻り値": { "value": "駒価値。玉は 0" },
  "補足": ["暫定 #345"]
}
*/
int piece_value(PieceType type) {
    switch (type) {
    case PieceType::None:
    case PieceType::King:
        return 0;
    case PieceType::Pawn:
        return 1;
    case PieceType::Lance:
    case PieceType::Knight:
        return 3;
    case PieceType::Silver:
        return 5;
    case PieceType::Gold:
    case PieceType::ProPawn:
    case PieceType::ProLance:
    case PieceType::ProKnight:
    case PieceType::ProSilver:
        return 6;
    case PieceType::Bishop:
        return 8;
    case PieceType::Rook:
    case PieceType::Horse:
        return 10;
    case PieceType::Dragon:
        return 12;
    }
    return 0;
}

/*
{
  "責務": { "piece_code": "1 マスの駒を完全一致キー用の 1 文字にする" },
  "引数": { "piece": "駒" },
  "戻り値": { "code": "空は '.'。駒は種類と色から一意な大文字の 1 文字" }
}
*/
char piece_code(const Piece& piece) {
    if (piece.empty()) {
        return '.';
    }
    return static_cast<char>(60 + static_cast<int>(piece.type) + 16 * static_cast<int>(piece.color));
}

/*
{
  "責務": { "fnv1a64": "文字列の FNV-1a 64 bit ハッシュを返す（checksum と hash に使う）" },
  "引数": { "text": "ハッシュする文字列" },
  "戻り値": { "digest": "64 bit の値" }
}
*/
std::uint64_t fnv1a64(std::string_view text) {
    std::uint64_t digest = 1469598103934665603ULL;
    for (const unsigned char byte : text) {
        digest ^= byte;
        digest *= 1099511628211ULL;
    }
    return digest;
}

/*
{
  "責務": { "hex64": "64 bit の値を 16 桁の 16 進文字列にする" },
  "引数": { "value": "変換する値" },
  "戻り値": { "text": "16 桁の小文字の 16 進数" }
}
*/
std::string hex64(std::uint64_t value) {
    char buffer[17];
    std::snprintf(buffer, sizeof(buffer), "%016llx", static_cast<unsigned long long>(value));
    return std::string(buffer);
}

/*
{
  "責務": { "result_name": "対局結果を checksum 用の固定名にする" },
  "引数": { "result": "対局結果" },
  "戻り値": { "name": "固定名" }
}
*/
const char* result_name(GameResult result) {
    switch (result) {
    case GameResult::BlackWin:
        return "black_win";
    case GameResult::WhiteWin:
        return "white_win";
    case GameResult::Draw:
        return "draw";
    case GameResult::Unknown:
        return "unknown";
    }
    return "unknown";
}

/*
{
  "責務": { "outcome_signal": "指した側から見た結果を [floor, 1] の信号にする（負けも 0 にしない）" },
  "処理": [
    "勝ちは 1、引分と未確定は 0.5、負けは 0 とする",
    "信号を floor + (1 - floor) * s へ写す"
  ],
  "引数": {
    "result": "対局結果",
    "mover": "指した側",
    "floor": "負け手の下限（暫定 #345）"
  },
  "戻り値": { "signal": "結果信号" }
}
*/
double outcome_signal(GameResult result, Color mover, double floor) {
    double value = 0.5;
    if (result == GameResult::BlackWin) {
        value = mover == Color::Black ? 1.0 : 0.0;
    } else if (result == GameResult::WhiteWin) {
        value = mover == Color::White ? 1.0 : 0.0;
    }
    return floor + (1.0 - floor) * value;
}

/*
{
  "責務": { "record_outcome": "1 手の結果を完全一致の集計へ加える" },
  "処理": [
    "件数と系統の件数を 1 増やす",
    "結果を勝ち・引分・負け・未確定に振り分ける",
    "再解析評価値があれば別に積む（観測とは分ける）"
  ],
  "引数": {
    "stats": "集計先",
    "result": "対局結果",
    "mover": "指した側",
    "family": "系統名",
    "reanalysis_cp": "再解析評価値。無ければ空"
  },
  "副作用": { "stats": "件数と内訳が増える" }
}
*/
void record_outcome(MoveStats& stats, GameResult result, Color mover, const std::string& family,
                    const std::optional<std::int32_t>& reanalysis_cp) {
    ++stats.games;
    ++stats.family_games[family];
    if (result == GameResult::Unknown) {
        ++stats.unresolved;
    } else if (result == GameResult::Draw) {
        ++stats.draws;
    } else {
        const bool mover_won = (result == GameResult::BlackWin && mover == Color::Black) ||
                               (result == GameResult::WhiteWin && mover == Color::White);
        if (mover_won) {
            ++stats.wins;
        } else {
            ++stats.losses;
        }
    }
    if (reanalysis_cp) {
        ++stats.reanalysis_count;
        stats.reanalysis_sum_cp += static_cast<double>(*reanalysis_cp);
    }
}

/*
{
  "責務": { "stats_better": "同一局面の 2 手を決定順で比べる（勝率、件数、勝ち数、手の文字列の順）" },
  "処理": [
    "経験勝率が高い方を優先する",
    "同率なら件数、勝ち数の多い方を優先する",
    "なお同じなら USI 文字列の昇順で固定する"
  ],
  "引数": { "lhs": "一方の手の集計", "rhs": "もう一方の手の集計" },
  "戻り値": { "better": "lhs が優先されるなら true" }
}
*/
bool stats_better(const MoveStats& lhs, const MoveStats& rhs) {
    const double lhs_rate = lhs.win_rate();
    const double rhs_rate = rhs.win_rate();
    if (lhs_rate != rhs_rate) {
        return lhs_rate > rhs_rate;
    }
    if (lhs.games != rhs.games) {
        return lhs.games > rhs.games;
    }
    if (lhs.wins != rhs.wins) {
        return lhs.wins > rhs.wins;
    }
    return lhs.move_usi < rhs.move_usi;
}

/*
{
  "責務": { "replay_record": "棋譜を開始局面から合法手で再生し、各手の直前局面と手を返す" },
  "処理": [
    "開始局面を SFEN から作る。読めなければ異常として空を返す",
    "各手を現局面の合法手と照合し、合わなければ異常として直前までを返す",
    "合法手として指せた手の直前局面を順に残す"
  ],
  "引数": {
    "record": "対象の棋譜",
    "anomaly": "異常があれば true にする（入力では変えない値を受け取り、異常時だけ true にする）"
  },
  "戻り値": { "plies": "各手の直前局面・手・USI" },
  "副作用": { "anomaly": "不正な手や局面を見つけた時に true にする" }
}
*/
struct ReplayedPly {
    Position position;
    Move move;
    std::string move_usi;
};

std::vector<ReplayedPly> replay_record(const LeagueGameRecord& record, bool& anomaly) {
    std::vector<ReplayedPly> plies;
    Position current = Position::startpos();
    try {
        if (!record.start_sfen.empty()) {
            current = Position::from_sfen(record.start_sfen);
        }
    } catch (const std::exception&) {
        anomaly = true;
        return plies;
    }
    for (const std::string& text : record.moves_usi) {
        const std::optional<Move> move = move_from_usi(current, text);
        if (!move) {
            anomaly = true;
            break;
        }
        plies.push_back(ReplayedPly{current, *move, move_to_usi(*move)});
        current = current.after_move(*move);
    }
    return plies;
}

/*
{
  "責務": { "add_reanalysis": "再評価を検証して snapshot へ観測と分けて取り込む" },
  "処理": [
    "カットオフより後と除外対局の再評価を除く",
    "局面と手を合法手で検証し、不正は件数を数えて捨てる",
    "同じ局面・手・評価個体は最新の 1 件にする",
    "同じ局面の件数の逆数を重みにし、checksum 用の文字列へ加える"
  ],
  "引数": {
    "snapshot": "書き込み先",
    "options": "再評価の列とカットオフ",
    "excluded": "除外する対局 ID",
    "canonical": "checksum 用の文字列の追記先"
  },
  "副作用": { "snapshot": "reanalysis と件数が入る", "canonical": "再評価がある時だけ行が増える" }
}
*/
void add_reanalysis(LeagueDBSnapshot& snapshot, const SnapshotBuildOptions& options,
                    const std::set<std::uint64_t>& excluded, std::string& canonical) {
    std::map<std::string, std::pair<ReanalysisEntry, PositionFeatures>> latest;
    for (const ReanalysisEntry& entry : options.reanalysis) {
        if (entry.timestamp > options.cutoff_timestamp) {
            ++snapshot.excluded_future_reanalysis;
            continue;
        }
        if (entry.game_id != 0 && excluded.count(entry.game_id) != 0) {
            continue;
        }
        PositionFeatures features;
        try {
            const Position position = Position::from_sfen(entry.position_sfen);
            if (!move_from_usi(position, entry.move_usi)) {
                ++snapshot.rejected_reanalysis;
                continue;
            }
            features = position_features(position);
        } catch (const std::exception&) {
            ++snapshot.rejected_reanalysis;
            continue;
        }
        const std::string key = features.key + "|" + entry.move_usi + "|" + entry.source;
        const auto found = latest.find(key);
        const auto rank = [](const ReanalysisEntry& item) {
            return std::tie(item.timestamp, item.depth, item.nodes, item.score_cp);
        };
        if (found == latest.end() || rank(found->second.first) < rank(entry)) {
            latest.insert_or_assign(key, std::make_pair(entry, std::move(features)));
        }
    }
    std::map<std::string, std::size_t> per_position;
    for (const auto& [key, item] : latest) {
        ++per_position[item.second.key];
    }
    for (const auto& [key, item] : latest) {
        const auto& [entry, features] = item;
        snapshot.reanalysis.push_back(ReanalysisObservation{features, entry.move_usi, entry.score_cp, entry.depth,
                                                            entry.nodes, entry.source,
                                                            1.0 / static_cast<double>(per_position.at(features.key))});
        canonical += "R|" + key + "|" + std::to_string(entry.score_cp) + "|" + std::to_string(entry.depth) + "|" +
                     std::to_string(entry.nodes) + "\n";
    }
}

/*
{
  "責務": { "elapsed_over": "開始から時間上限を超えたかを判定する" },
  "引数": {
    "started": "判定を始めた時刻",
    "limit": "時間上限。空なら上限なし"
  },
  "戻り値": { "over": "上限があり、経過が上限以上なら true" }
}
*/
bool elapsed_over(std::chrono::steady_clock::time_point started,
                  const std::optional<std::chrono::milliseconds>& limit) {
    if (!limit) {
        return false;
    }
    return std::chrono::steady_clock::now() - started >= *limit;
}

/*
{
  "責務": { "mover_loses_by_repetition": "千日手の判定が、指した側の反則（連続王手）を示すかを返す" },
  "引数": {
    "status": "Core の千日手判定",
    "mover": "指した側"
  },
  "戻り値": { "loses": "指した側が反則側なら true" }
}
*/
bool mover_loses_by_repetition(RepetitionStatus status, Color mover) {
    return (status == RepetitionStatus::BlackLosesPerpetualCheck && mover == Color::Black) ||
           (status == RepetitionStatus::WhiteLosesPerpetualCheck && mover == Color::White);
}

/*
{
  "責務": { "uses_exact": "構成要素が完全一致の経験を使うかを返す" },
  "引数": { "kind": "構成要素" },
  "戻り値": { "uses": "使うなら true" }
}
*/
bool uses_exact(ComponentKind kind) {
    return kind == ComponentKind::LeagueDatabaseGo || kind == ComponentKind::PureExactLeagueLookupV1 ||
           kind == ComponentKind::PureLeagueMemoryV1;
}

/*
{
  "責務": { "uses_weighted": "構成要素が全 DB の重み付き投票を使うかを返す" },
  "引数": { "kind": "構成要素" },
  "戻り値": { "uses": "使うなら true" }
}
*/
bool uses_weighted(ComponentKind kind) {
    return kind == ComponentKind::LeagueDatabaseGo || kind == ComponentKind::PureWeightedLeagueVoteV1 ||
           kind == ComponentKind::PureLeagueMemoryV1;
}

/*
{
  "責務": { "Candidate": "現局面の合法手と、その USI 文字列の組" },
  "フィールド": {
    "usi": "正規化した手の文字列。決定順の tie-break に使う",
    "move": "Core の合法手"
  }
}
*/
struct Candidate {
    std::string usi;
    Move move;
};

/*
{
  "責務": { "DecisionContext": "1 回の決定で共有する入力と作業情報をまとめる" },
  "フィールド": {
    "snapshot": "判定に使う固定済みの snapshot",
    "config": "構成要素と重み",
    "position": "現局面",
    "limits": "時間上限",
    "cancel": "中断旗",
    "started": "判定の開始時刻",
    "features": "現局面の特徴",
    "candidates": "合法手（USI 昇順）。DB の手はこの中にあるものだけ使う",
    "legal_usi": "全合法手の USI 集合（千日手の除外前）"
  }
}
*/
struct DecisionContext {
    const LeagueDBSnapshot& snapshot;
    const LeagueDatabaseGoConfig& config;
    const Position& position;
    const SearchLimits& limits;
    const std::atomic<bool>& cancel;
    std::chrono::steady_clock::time_point started;
    PositionFeatures features;
    std::vector<Candidate> candidates;
    std::set<std::string> legal_usi;
};

/*
{
  "責務": { "interruption": "中断・時間切れを確かめ、理由を返す" },
  "引数": { "context": "決定の入力" },
  "戻り値": { "stop": "中断なら理由（cancel または time_limit）。無ければ空" }
}
*/
std::optional<std::string> interruption(const DecisionContext& context) {
    if (context.cancel.load(std::memory_order_relaxed)) {
        return std::string("cancel");
    }
    if (elapsed_over(context.started, context.limits.time_limit)) {
        return std::string("time_limit");
    }
    return std::nullopt;
}

/*
{
  "責務": { "find_candidate": "USI 文字列から候補手を探す" },
  "引数": { "context": "決定の入力", "usi": "探す手" },
  "戻り値": { "move": "見つかった候補。無ければ空" }
}
*/
const Candidate* find_candidate(const DecisionContext& context, const std::string& usi) {
    for (const Candidate& candidate : context.candidates) {
        if (candidate.usi == usi) {
            return &candidate;
        }
    }
    return nullptr;
}

/*
{
  "責務": { "finish_with": "選んだ手を決定に書き込む" },
  "引数": {
    "context": "決定の入力",
    "usi": "選んだ手の USI",
    "source": "選択の出所",
    "stop": "停止理由",
    "decision": "書き込み先"
  },
  "副作用": { "decision": "move と provenance の選択結果が入る" }
}
*/
void finish_with(const DecisionContext& context, const std::string& usi, const std::string& source,
                 const std::string& stop, LeagueDecision& decision) {
    const Candidate* candidate = find_candidate(context, usi);
    if (candidate == nullptr) {
        throw std::logic_error("selected move must be a legal candidate");
    }
    decision.move = candidate->move;
    decision.provenance.selected_move = usi;
    decision.provenance.selection_source = source;
    decision.provenance.stop = stop;
}

/*
{
  "責務": { "decide_exact": "完全一致局面の経験勝率が最大の合法手を選ぶ" },
  "処理": [
    "現局面のキーで集計を引き、候補手のうち件数が 1 以上のものを集める",
    "経験勝率、件数、勝ち数、USI の順で最も優先される手を選ぶ",
    "信頼度は件数 n/(n+k) とする（暫定 #345）"
  ],
  "引数": {
    "context": "決定の入力",
    "decision": "書き込み先"
  },
  "戻り値": { "decided": "完全一致で決めたら true" },
  "副作用": { "decision": "完全一致で決めた場合だけ書き込む" }
}
*/
bool decide_exact(const DecisionContext& context, LeagueDecision& decision) {
    const auto found = context.snapshot.exact_index.find(context.features.key);
    if (found == context.snapshot.exact_index.end()) {
        return false;
    }
    const std::map<std::string, MoveStats>& moves = found->second;
    std::uint64_t total_games = 0;
    for (const auto& [usi, stats] : moves) {
        total_games += stats.games;
        if (context.legal_usi.count(usi) == 0) {
            ++decision.provenance.rejected_illegal_db_moves;
        }
    }
    decision.provenance.exact_match_count = total_games;

    std::vector<const MoveStats*> legal_stats;
    for (const Candidate& candidate : context.candidates) {
        const auto stats = moves.find(candidate.usi);
        if (stats != moves.end() && stats->second.games > 0) {
            legal_stats.push_back(&stats->second);
        }
    }
    if (legal_stats.empty()) {
        return false;
    }
    std::sort(legal_stats.begin(), legal_stats.end(),
              [](const MoveStats* lhs, const MoveStats* rhs) { return stats_better(*lhs, *rhs); });

    const MoveStats& best = *legal_stats.front();
    const double games = static_cast<double>(best.games);
    decision.provenance.move_weight = best.win_rate();
    decision.provenance.confidence = games / (games + context.config.confidence_k);
    const std::size_t limit = std::min(context.config.top_alternatives, legal_stats.size());
    for (std::size_t index = 0; index < limit; ++index) {
        decision.provenance.top_alternatives.push_back(
            MoveVote{legal_stats[index]->move_usi, legal_stats[index]->win_rate(), legal_stats[index]->games});
    }
    finish_with(context, best.move_usi, "exact", "decided", decision);
    return true;
}

/*
{
  "責務": { "decide_weighted": "全 DB の観測を類似度と重みで一般化し、重み和が最大の合法手を選ぶ" },
  "処理": [
    "手番が一致する全観測を走査し、類似度が正のものを数える",
    "候補手に一致する観測へ 類似度 × 重み を積む。再解析は別の和に積む",
    "観測の和に再解析の和の重み倍を足した値が最大の手を選ぶ（同値は USI 昇順）",
    "実効標本数と上位の系統比率を provenance へ書く"
  ],
  "引数": {
    "context": "決定の入力",
    "source": "選択の出所の名前",
    "decision": "書き込み先"
  },
  "戻り値": { "decided": "寄与のある手があれば true" },
  "副作用": { "decision": "寄与があった場合だけ書き込む" },
  "エラー": { "std::logic_error": "候補の内部不整合（想定外）" }
}
*/
bool decide_weighted(const DecisionContext& context, const std::string& source, LeagueDecision& decision) {
    const bool reanalysis_on = context.config.component != ComponentKind::PureLeagueMemoryV1;
    const double reanalysis_weight = reanalysis_on ? context.config.reanalysis_weight : 0.0;
    std::set<std::string> candidate_usi;
    for (const Candidate& candidate : context.candidates) {
        candidate_usi.insert(candidate.usi);
    }

    std::map<std::string, double> observed;
    std::map<std::string, double> reanalysis;
    std::map<std::string, double> family_mass;
    double sum_weight = 0.0;
    double sum_weight_sq = 0.0;
    std::uint64_t neighbors = 0;
    std::uint64_t reanalysis_observations = 0;
    std::uint64_t scanned = 0;

    for (const PlyObservation& observation : context.snapshot.observations) {
        if (++scanned % kCancelCheckInterval == 0) {
            if (const std::optional<std::string> stop = interruption(context)) {
                decision.provenance.stop = *stop;
                return false;
            }
        }
        if (observation.mover != context.position.side_to_move()) {
            continue;
        }
        const double sim = similarity(observation.features, context.features, context.config);
        if (sim <= 0.0) {
            continue;
        }
        ++neighbors;
        if (candidate_usi.count(observation.move_usi) == 0) {
            continue;
        }
        const double base = sim * observation.weight;
        observed[observation.move_usi] += base;
        family_mass[observation.family] += base;
        sum_weight += base;
        sum_weight_sq += base * base;
        if (reanalysis_on && observation.reanalysis_cp) {
            const double cp = static_cast<double>(*observation.reanalysis_cp);
            reanalysis[observation.move_usi] += base / (1.0 + std::exp(-cp / kReanalysisCpScale));
            ++reanalysis_observations;
        }
    }
    if (reanalysis_on) {
        for (const ReanalysisObservation& entry : context.snapshot.reanalysis) {
            if (const std::optional<std::string> stop = interruption(context)) {
                decision.provenance.stop = *stop;
                return false;
            }
            if (entry.features.side != context.position.side_to_move() || candidate_usi.count(entry.move_usi) == 0) {
                continue;
            }
            const double sim = similarity(entry.features, context.features, context.config);
            if (sim <= 0.0) {
                continue;
            }
            const double cp = static_cast<double>(entry.score_cp);
            reanalysis[entry.move_usi] += sim * entry.weight / (1.0 + std::exp(-cp / kReanalysisCpScale));
            ++reanalysis_observations;
        }
    }
    decision.provenance.observations_scanned = scanned;
    decision.provenance.neighbor_count = neighbors;
    decision.provenance.reanalysis_observations = reanalysis_observations;
    decision.provenance.reanalysis_weight = reanalysis_weight;

    std::vector<MoveVote> votes;
    double total = 0.0;
    for (const Candidate& candidate : context.candidates) {
        const double observed_score = observed.count(candidate.usi) ? observed[candidate.usi] : 0.0;
        const double reanalysis_score = reanalysis.count(candidate.usi) ? reanalysis[candidate.usi] : 0.0;
        const double score = observed_score + reanalysis_weight * reanalysis_score;
        if (score > 0.0) {
            votes.push_back(MoveVote{candidate.usi, score, 0});
            total += score;
        }
    }
    if (votes.empty()) {
        return false;
    }
    std::sort(votes.begin(), votes.end(), [](const MoveVote& lhs, const MoveVote& rhs) {
        if (lhs.score != rhs.score) {
            return lhs.score > rhs.score;
        }
        return lhs.move_usi < rhs.move_usi;
    });

    const double effective = sum_weight_sq > 0.0 ? sum_weight * sum_weight / sum_weight_sq : 0.0;
    const double top_share = total > 0.0 ? votes.front().score / total : 0.0;
    decision.provenance.effective_sample_size = effective;
    decision.provenance.move_weight = votes.front().score;
    decision.provenance.confidence =
        std::clamp(effective / (effective + context.config.confidence_k) * top_share, 0.0, 1.0);
    for (const auto& [family, mass] : family_mass) {
        decision.provenance.top_source_families.emplace_back(family, sum_weight > 0.0 ? mass / sum_weight : 0.0);
    }
    std::sort(decision.provenance.top_source_families.begin(), decision.provenance.top_source_families.end(),
              [](const auto& lhs, const auto& rhs) {
                  if (lhs.second != rhs.second) {
                      return lhs.second > rhs.second;
                  }
                  return lhs.first < rhs.first;
              });
    const std::size_t limit = std::min(context.config.top_alternatives, votes.size());
    decision.provenance.top_alternatives.assign(votes.begin(), votes.begin() + static_cast<std::ptrdiff_t>(limit));
    finish_with(context, votes.front().move_usi, source, "decided", decision);
    return true;
}

/*
{
  "責務": { "decide_similar": "最も類似した 1 件の記録の手を選ぶ（PurePositionSimilarityDbV1）" },
  "処理": [
    "手番が一致する観測のうち、候補手に一致し類似度が最大のものを選ぶ",
    "同点は走査順（決定的な順序）の先頭を選ぶ"
  ],
  "引数": {
    "context": "決定の入力",
    "decision": "書き込み先"
  },
  "戻り値": { "decided": "候補があれば true" },
  "副作用": { "decision": "候補があった場合だけ書き込む" }
}
*/
bool decide_similar(const DecisionContext& context, LeagueDecision& decision) {
    std::set<std::string> candidate_usi;
    for (const Candidate& candidate : context.candidates) {
        candidate_usi.insert(candidate.usi);
    }
    double best_sim = -1.0;
    const PlyObservation* best = nullptr;
    std::uint64_t scanned = 0;
    for (const PlyObservation& observation : context.snapshot.observations) {
        if (++scanned % kCancelCheckInterval == 0) {
            if (const std::optional<std::string> stop = interruption(context)) {
                decision.provenance.stop = *stop;
                return false;
            }
        }
        if (observation.mover != context.position.side_to_move() || candidate_usi.count(observation.move_usi) == 0) {
            continue;
        }
        const double sim = similarity(observation.features, context.features, context.config);
        if (sim > best_sim) {
            best_sim = sim;
            best = &observation;
        }
    }
    decision.provenance.observations_scanned = scanned;
    if (best == nullptr || best_sim <= 0.0) {
        return false;
    }
    decision.provenance.move_weight = best_sim;
    decision.provenance.confidence = best_sim;
    finish_with(context, best->move_usi, "similar_record", "decided", decision);
    return true;
}

/*
{
  "責務": { "weighting_config_hash": "重み設定と snapshot の checksum から provenance 用の hash を作る" },
  "引数": { "config": "構成要素と重み", "snapshot": "使う snapshot" },
  "戻り値": { "hash": "fnv1a64: の接頭辞付き 16 桁" }
}
*/
std::string weighting_config_hash(const LeagueDatabaseGoConfig& config, const LeagueDBSnapshot& snapshot) {
    const std::string text =
        std::string(component_name(config.component)) + "|" + std::to_string(static_cast<int>(config.pin_mode)) + "|" +
        std::to_string(config.w_structural) + "|" + std::to_string(config.w_local) + "|" +
        std::to_string(config.w_strategic) + "|" + std::to_string(config.reanalysis_weight) + "|" +
        std::to_string(config.confidence_k) + "|" + std::to_string(config.score_scale_cp) + "|" +
        (config.embedder ? config.embedder->id() + "|" + std::to_string(config.w_embedding) + "|" : std::string()) +
        snapshot.checksum;
    return "fnv1a64:" + hex64(fnv1a64(text));
}

/*
{
  "責務": { "json_string": "文字列を引用符付きの JSON 文字列にする" },
  "引数": { "text": "元の文字列" },
  "戻り値": { "json": "引用符・逆斜線・制御文字をエスケープした文字列" }
}
*/
std::string json_string(std::string_view text) {
    std::string out = "\"";
    for (const char ch : text) {
        if (ch == '"' || ch == '\\') {
            out += '\\';
            out += ch;
        } else if (static_cast<unsigned char>(ch) < 0x20) {
            char buffer[7];
            std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned>(static_cast<unsigned char>(ch)));
            out += buffer;
        } else {
            out += ch;
        }
    }
    return out + "\"";
}

/*
{
  "責務": { "json_counts": "名前ごとの件数を JSON オブジェクトにする" },
  "引数": { "counts": "名前と件数" },
  "戻り値": { "json": "名前の昇順のオブジェクト" }
}
*/
std::string json_counts(const std::map<std::string, std::uint64_t>& counts) {
    std::string out = "{";
    for (const auto& [name, count] : counts) {
        out += std::string(out.size() > 1 ? "," : "") + json_string(name) + ":" + std::to_string(count);
    }
    return out + "}";
}

} // namespace

/*
{
  "責務": { "component_name": "構成要素の名前（Registry の個体名と Engine の名前に使う）を返す" },
  "引数": { "kind": "構成要素の種類" },
  "戻り値": { "name": "固定名。未知の値は unknown" }
}
*/
std::string_view component_name(ComponentKind kind) noexcept {
    switch (kind) {
    case ComponentKind::LeagueDatabaseGo:
        return "league_database_go";
    case ComponentKind::PureExactLeagueLookupV1:
        return "pure_exact_league_lookup_v1";
    case ComponentKind::PureWeightedLeagueVoteV1:
        return "pure_weighted_league_vote_v1";
    case ComponentKind::PurePositionSimilarityDbV1:
        return "pure_position_similarity_db_v1";
    case ComponentKind::PureLeagueMemoryV1:
        return "pure_league_memory_v1";
    }
    return "unknown";
}

/*
{
  "責務": { "win_rate": "経験勝率 wins / games を返す" },
  "戻り値": { "rate": "games が 0 なら 0" }
}
*/
double MoveStats::win_rate() const noexcept {
    if (games == 0) {
        return 0.0;
    }
    return static_cast<double>(wins) / static_cast<double>(games);
}

/*
{
  "責務": { "build_league_db_snapshot": "全 eligible 棋譜から時点固定の不変な snapshot を作る" },
  "処理": [
    "棋譜を時刻と ID の順に並べ、カットオフより後・除外 ID・重複 trajectory を除く",
    "残す棋譜は削除せず、異常は重みを下げ、系統の件数を数える",
    "各手の直前局面を観測にし、系統の逆頻度と自己の上限で重みを作る",
    "同じ局面・手の集計を完全一致の索引へ入れる",
    "棋譜列から checksum と snapshot_id を作る"
  ],
  "引数": {
    "records": "全 eligible 棋譜",
    "options": "構築の条件"
  },
  "戻り値": { "snapshot": "不変な snapshot" },
  "副作用": { "状態": "なし。入力を変更しない" },
  "エラー": { "なし": "異常な棋譜は例外を投げず anomaly として扱う" },
  "補足": [
    "異常な手を含む棋譜は、その手の直前までを残して anomaly にする",
    "系統の逆頻度重みは、系統ごとの重みの和を 1 に揃える"
  ]
}
*/
std::shared_ptr<const LeagueDBSnapshot> build_league_db_snapshot(std::span<const LeagueGameRecord> records,
                                                                 const SnapshotBuildOptions& options) {
    std::vector<const LeagueGameRecord*> ordered;
    ordered.reserve(records.size());
    for (const LeagueGameRecord& record : records) {
        ordered.push_back(&record);
    }
    std::stable_sort(ordered.begin(), ordered.end(), [](const LeagueGameRecord* lhs, const LeagueGameRecord* rhs) {
        if (lhs->timestamp != rhs->timestamp) {
            return lhs->timestamp < rhs->timestamp;
        }
        return lhs->game_id < rhs->game_id;
    });

    struct Included {
        const LeagueGameRecord* record;
        std::vector<ReplayedPly> plies;
        bool anomaly;
    };
    auto snapshot = std::make_shared<LeagueDBSnapshot>();
    const std::set<std::uint64_t> excluded(options.excluded_game_ids.begin(), options.excluded_game_ids.end());
    std::set<std::string> seen_trajectories;
    std::vector<Included> included;

    for (const LeagueGameRecord* record : ordered) {
        if (record->timestamp > options.cutoff_timestamp) {
            ++snapshot->excluded_future_games;
            continue;
        }
        if (excluded.count(record->game_id) != 0) {
            continue;
        }
        std::string trajectory = record->start_sfen + "\n";
        for (const std::string& move : record->moves_usi) {
            trajectory += move + " ";
        }
        if (!seen_trajectories.insert(trajectory).second) {
            ++snapshot->deduplicated_games;
            continue;
        }
        bool anomaly = record->anomaly;
        std::vector<ReplayedPly> plies = replay_record(*record, anomaly);
        if (anomaly) {
            ++snapshot->anomaly_games;
        }
        snapshot->max_game_id = std::max(snapshot->max_game_id, record->game_id);
        snapshot->max_timestamp = std::max(snapshot->max_timestamp, record->timestamp);
        ++snapshot->family_game_counts[record->source_family];
        ++snapshot->generation_game_counts[record->generation];
        included.push_back(Included{record, std::move(plies), anomaly});
    }
    snapshot->game_count = included.size();
    snapshot->filters = options.filters;

    std::uint32_t latest_self_generation = 0;
    for (const Included& item : included) {
        if (item.record->self_generated || item.record->source_family == options.self_family) {
            latest_self_generation = std::max(latest_self_generation, item.record->generation);
            ++snapshot->self_game_count;
        }
        snapshot->game_timestamps.push_back(item.record->timestamp);
    }

    std::string canonical;
    for (const Included& item : included) {
        const LeagueGameRecord& record = *item.record;
        const double family_count = static_cast<double>(snapshot->family_game_counts.at(record.source_family));
        const bool self = record.self_generated || record.source_family == options.self_family;
        double game_weight = std::clamp(record.reliability, 0.0, 1.0) / family_count;
        if (item.anomaly) {
            game_weight *= options.anomaly_factor;
        }
        if (self) {
            game_weight *= options.self_weight_cap;
            if (record.generation > 0) {
                game_weight *= std::pow(options.self_generation_decay,
                                        static_cast<double>(latest_self_generation - record.generation));
            }
        }
        for (std::size_t index = 0; index < item.plies.size(); ++index) {
            const ReplayedPly& ply = item.plies[index];
            const Color mover = ply.position.side_to_move();
            PlyObservation observation;
            observation.family = record.source_family;
            observation.mover = mover;
            observation.features = position_features(ply.position);
            observation.sfen = ply.position.to_sfen();
            observation.move_usi = ply.move_usi;
            observation.weight = game_weight * outcome_signal(record.result, mover, options.outcome_floor);
            if (index < record.reanalysis_cp_by_ply.size()) {
                observation.reanalysis_cp = record.reanalysis_cp_by_ply[index];
            }
            MoveStats& stats = snapshot->exact_index[observation.features.key][observation.move_usi];
            if (stats.move_usi.empty()) {
                stats.move_usi = observation.move_usi;
            }
            record_outcome(stats, record.result, mover, record.source_family, observation.reanalysis_cp);
            snapshot->observations.push_back(std::move(observation));
        }
        canonical += std::to_string(record.game_id) + "|" + std::to_string(record.timestamp) + "|" +
                     record.source_family + "|" + record.start_sfen + "|";
        for (const std::string& move : record.moves_usi) {
            canonical += move + " ";
        }
        canonical += std::string("|") + result_name(record.result) + "|" + std::to_string(record.reliability) + "|" +
                     (self ? "self" : "other") + "|" + (item.anomaly ? "anomaly" : "normal");
        if (self && record.generation > 0) {
            canonical +=
                "|gen=" + std::to_string(record.generation) + "|" + std::to_string(options.self_generation_decay);
        }
        canonical += "\n";
    }
    add_reanalysis(*snapshot, options, excluded, canonical);
    snapshot->position_count = snapshot->observations.size();
    snapshot->checksum = "fnv1a64:" + hex64(fnv1a64(canonical));
    snapshot->schema_version = kSchemaVersion;
    snapshot->ruleset = std::string(kRulesetId);
    snapshot->snapshot_id = options.label + "@snapshot_" + std::to_string(snapshot->max_game_id) + "_" +
                            hex64(fnv1a64(canonical)).substr(0, 12);
    return snapshot;
}

/*
{
  "責務": { "position_features": "局面から完全一致キーと類似度の材料を作る" },
  "引数": { "position": "対象の局面" },
  "戻り値": { "features": "局面の特徴" }
}
*/
PositionFeatures position_features(const Position& position) {
    PositionFeatures features;
    features.board_codes.reserve(81);
    int material = 0;
    const Board& board = position.board();
    for (std::size_t index = 0; index < board.size(); ++index) {
        const Piece& piece = board[index];
        features.board_codes.push_back(piece_code(piece));
        if (piece.empty()) {
            continue;
        }
        const int value = piece_value(piece.type);
        material += piece.color == Color::Black ? value : -value;
        if (piece.type == PieceType::King) {
            if (piece.color == Color::Black) {
                features.black_king = static_cast<int>(index);
            } else {
                features.white_king = static_cast<int>(index);
            }
        }
    }
    const Hands& hands = position.hands();
    for (std::size_t index = 0; index < 7; ++index) {
        features.hand_codes.push_back(static_cast<char>('0' + hands.black[index]));
        material += static_cast<int>(hands.black[index]) * kHandValues[index];
    }
    for (std::size_t index = 0; index < 7; ++index) {
        features.hand_codes.push_back(static_cast<char>('0' + hands.white[index]));
        material -= static_cast<int>(hands.white[index]) * kHandValues[index];
    }
    features.material = material;
    features.ply = position.ply();
    features.side = position.side_to_move();
    features.key = features.board_codes + "|" + features.hand_codes + "|" + (features.side == Color::Black ? "b" : "w");
    return features;
}

/*
{
  "責務": { "similarity": "2 局面の類似度を構造・局所・戦略の 3 層の重み付き平均で返す" },
  "処理": [
    "構造層は 81 マスの一致率と持ち駒の一致を 8:2 で合わせる",
    "局所層は先手玉と後手玉の位置の一致を見る",
    "戦略層は手数差と駒価値差から作る",
    "重みの和で割り [0,1] に収める"
  ],
  "引数": {
    "lhs": "一方の局面",
    "rhs": "もう一方の局面",
    "config": "層の重み"
  },
  "戻り値": { "similarity": "[0,1] の類似度" }
}
*/
double similarity(const PositionFeatures& lhs, const PositionFeatures& rhs, const LeagueDatabaseGoConfig& config) {
    std::size_t same = 0;
    for (std::size_t index = 0; index < 81; ++index) {
        if (lhs.board_codes[index] == rhs.board_codes[index]) {
            ++same;
        }
    }
    const double board_match = static_cast<double>(same) / 81.0;
    const double hands_match = lhs.hand_codes == rhs.hand_codes ? 1.0 : 0.0;
    const double structural = 0.8 * board_match + 0.2 * hands_match;

    const double local =
        (lhs.black_king == rhs.black_king ? 0.5 : 0.0) + (lhs.white_king == rhs.white_king ? 0.5 : 0.0);

    const double ply_gap =
        std::min(1.0, std::abs(static_cast<double>(lhs.ply) - static_cast<double>(rhs.ply)) / kStrategicPlyScale);
    const double material_gap =
        std::min(1.0, std::abs(static_cast<double>(lhs.material - rhs.material)) / kStrategicMaterialScale);
    const double strategic = 0.5 * (1.0 - ply_gap) + 0.5 * (1.0 - material_gap);

    double total = config.w_structural + config.w_local + config.w_strategic;
    double sum = config.w_structural * structural + config.w_local * local + config.w_strategic * strategic;
    if (config.embedder && config.w_embedding > 0.0) {
        total += config.w_embedding;
        sum += config.w_embedding * std::clamp(config.embedder->similarity(lhs, rhs), 0.0, 1.0);
    }
    if (total <= 0.0) {
        return 0.0;
    }
    const double value = sum / total;
    return std::clamp(value, 0.0, 1.0);
}

/*
{
  "責務": { "explore_position": "局面の完全一致の履歴を読み取り専用で返す（#323 DB explorer のデータ層）" },
  "引数": { "snapshot": "対象の snapshot", "position": "掘る局面" },
  "戻り値": { "view": "手ごとの集計、系統の内訳、類似の件数" },
  "副作用": { "状態": "なし" }
}
*/
ExplorerView explore_position(const LeagueDBSnapshot& snapshot, const Position& position) {
    ExplorerView view;
    view.snapshot_id = snapshot.snapshot_id;
    const PositionFeatures features = position_features(position);
    const auto found = snapshot.exact_index.find(features.key);
    if (found != snapshot.exact_index.end()) {
        for (const auto& [usi, stats] : found->second) {
            ExplorerRow row;
            row.move_usi = usi;
            row.games = stats.games;
            row.wins = stats.wins;
            row.draws = stats.draws;
            row.losses = stats.losses;
            row.win_rate = stats.win_rate();
            row.family_games = stats.family_games;
            view.exact_games += stats.games;
            for (const auto& [family, games] : stats.family_games) {
                view.family_distribution[family] += games;
            }
            view.rows.push_back(std::move(row));
        }
    }
    std::sort(view.rows.begin(), view.rows.end(), [](const ExplorerRow& lhs, const ExplorerRow& rhs) {
        if (lhs.win_rate != rhs.win_rate) {
            return lhs.win_rate > rhs.win_rate;
        }
        if (lhs.games != rhs.games) {
            return lhs.games > rhs.games;
        }
        return lhs.move_usi < rhs.move_usi;
    });
    const LeagueDatabaseGoConfig defaults{};
    for (const PlyObservation& observation : snapshot.observations) {
        if (observation.mover == position.side_to_move() &&
            similarity(observation.features, features, defaults) > 0.0) {
            ++view.neighbor_count;
        }
    }
    return view;
}

/*
{
  "責務": { "league_memory_prior": "完全一致の手を経験勝率に比例した事前分布として返す（#16 League Memory Expert 向け）" },
  "処理": [
    "現局面の完全一致の手のうち、合法手に含まれるものを集める",
    "経験勝率を重みにして正規化する。全て 0 なら件数を重みにする"
  ],
  "引数": { "snapshot": "対象の snapshot", "position": "局面" },
  "戻り値": { "prior": "手と確率の組。完全一致が無ければ空。合計は 1" },
  "副作用": { "状態": "なし" }
}
*/
std::vector<std::pair<std::string, double>> league_memory_prior(const LeagueDBSnapshot& snapshot,
                                                                const Position& position) {
    std::vector<std::pair<std::string, double>> prior;
    const auto found = snapshot.exact_index.find(position_features(position).key);
    if (found == snapshot.exact_index.end()) {
        return prior;
    }
    std::set<std::string> legal;
    for (const Move& move : generate_legal_moves(position)) {
        legal.insert(move_to_usi(move));
    }
    double rate_total = 0.0;
    double games_total = 0.0;
    for (const auto& [usi, stats] : found->second) {
        if (legal.count(usi) == 0 || stats.games == 0) {
            continue;
        }
        rate_total += stats.win_rate();
        games_total += static_cast<double>(stats.games);
        prior.emplace_back(usi, stats.win_rate());
    }
    for (auto& [usi, weight] : prior) {
        const double games = static_cast<double>(found->second.at(usi).games);
        if (rate_total > 0.0) {
            weight /= rate_total;
        } else {
            weight = games / games_total;
        }
    }
    return prior;
}

/*
{
  "責務": { "snapshot_metrics": "snapshot の標本量を数える純粋関数（telemetry 用）" },
  "処理": [
    "完全一致索引の局面と手の組を走査し、件数の最大と件数 1 の組を数える",
    "件数 1 で勝ちも 1 の組を別に数え、1/1 の 100% 問題を観測できるようにする",
    "系統と世代タグの種類の数を数える"
  ],
  "引数": { "snapshot": "対象の snapshot" },
  "戻り値": { "metrics": "標本量の集計" },
  "副作用": { "状態": "なし" }
}
*/
SnapshotMetrics snapshot_metrics(const LeagueDBSnapshot& snapshot) {
    SnapshotMetrics metrics;
    metrics.exact_position_count = snapshot.exact_index.size();
    metrics.family_count = snapshot.family_game_counts.size();
    metrics.generation_count = snapshot.generation_game_counts.size();
    metrics.reanalysis_count = snapshot.reanalysis.size();
    if (snapshot.game_count > 0) {
        const double total = static_cast<double>(snapshot.game_count);
        metrics.self_game_ratio = static_cast<double>(snapshot.self_game_count) / total;
        for (const auto& [family, games] : snapshot.family_game_counts) {
            const double share = static_cast<double>(games) / total;
            metrics.family_concentration += share * share;
        }
    }
    for (const auto& [key, moves] : snapshot.exact_index) {
        for (const auto& [usi, stats] : moves) {
            ++metrics.exact_move_count;
            metrics.max_games_per_move = std::max(metrics.max_games_per_move, stats.games);
            if (stats.games == 1) {
                ++metrics.single_game_move_count;
                if (stats.wins == 1) {
                    ++metrics.single_win_move_count;
                }
            }
        }
    }
    return metrics;
}

/*
{
  "責務": { "league_memory_expert": "局面の事前分布・件数・信頼度・意見の割れ・稀少さをまとめて返す（#16 向け）" },
  "処理": [
    "事前分布は league_memory_prior を使う",
    "事前分布に入る手の件数から件数の合計と正規化エントロピーを作る"
  ],
  "引数": { "snapshot": "対象の snapshot", "position": "局面", "config": "信頼度の k", "rare_threshold": "稀少の上限" },
  "戻り値": { "report": "要約" },
  "副作用": { "状態": "なし" }
}
*/
LeagueMemoryExpertReport league_memory_expert(const LeagueDBSnapshot& snapshot, const Position& position,
                                              const LeagueDatabaseGoConfig& config, std::uint64_t rare_threshold) {
    LeagueMemoryExpertReport report;
    report.snapshot_id = snapshot.snapshot_id;
    report.prior = league_memory_prior(snapshot, position);
    if (report.prior.empty()) {
        return report;
    }
    const auto& moves = snapshot.exact_index.at(position_features(position).key);
    for (const auto& [usi, weight] : report.prior) {
        report.exact_games += moves.at(usi).games;
    }
    const double total = static_cast<double>(report.exact_games);
    report.confidence = total / (total + config.confidence_k);
    report.rare = report.exact_games < rare_threshold;
    if (report.prior.size() > 1) {
        double entropy = 0.0;
        for (const auto& [usi, weight] : report.prior) {
            const double share = static_cast<double>(moves.at(usi).games) / total;
            entropy -= share * std::log(share);
        }
        report.disagreement = std::clamp(entropy / std::log(static_cast<double>(report.prior.size())), 0.0, 1.0);
    }
    return report;
}

/*
{
  "責務": { "explorer_json": "DB explorer（#323）の画面に必要な局面の詳細を JSON にする" },
  "引数": {
    "snapshot": "対象の snapshot",
    "position": "掘る局面",
    "config": "決定と類似度の設定",
    "neighbor_limit": "類似局面を書く上限"
  },
  "戻り値": { "json": "1 つの JSON オブジェクト" },
  "副作用": { "状態": "なし" }
}
*/
std::string explorer_json(const LeagueDBSnapshot& snapshot, const Position& position,
                          const LeagueDatabaseGoConfig& config, std::size_t neighbor_limit) {
    const ExplorerView view = explore_position(snapshot, position);
    const SnapshotMetrics metrics = snapshot_metrics(snapshot);
    const std::atomic<bool> cancel{false};
    const DecisionProvenance provenance =
        decide_move(snapshot, config, position, std::span<const Position>(&position, 1), SearchLimits{}, cancel)
            .provenance;

    std::string out = "{\"snapshot_id\":" + json_string(snapshot.snapshot_id);
    out += ",\"checksum\":" + json_string(snapshot.checksum);
    out += ",\"ruleset\":" + json_string(snapshot.ruleset);
    out += ",\"sfen\":" + json_string(position.to_sfen());
    out += ",\"game_count\":" + std::to_string(snapshot.game_count);
    out += ",\"position_count\":" + std::to_string(snapshot.position_count);
    out += ",\"exact_hit\":" + std::string(view.exact_games > 0 ? "true" : "false");
    out += ",\"exact_games\":" + std::to_string(view.exact_games);

    out += ",\"growth\":[";
    for (std::size_t index = 0; index < snapshot.game_timestamps.size(); ++index) {
        out += std::string(index ? "," : "") + "[" + std::to_string(snapshot.game_timestamps[index]) + "," +
               std::to_string(index + 1) + "]";
    }
    out += "],\"metrics\":{\"self_game_ratio\":" + std::to_string(metrics.self_game_ratio) +
           ",\"family_concentration\":" + std::to_string(metrics.family_concentration) +
           ",\"single_win_move_count\":" + std::to_string(metrics.single_win_move_count) +
           ",\"reanalysis_count\":" + std::to_string(metrics.reanalysis_count) + "}";

    out += ",\"family_games\":" + json_counts(snapshot.family_game_counts);
    out += ",\"moves\":[";
    for (std::size_t index = 0; index < view.rows.size(); ++index) {
        const ExplorerRow& row = view.rows[index];
        out += std::string(index ? "," : "") + "{\"move\":" + json_string(row.move_usi) +
               ",\"games\":" + std::to_string(row.games) + ",\"wins\":" + std::to_string(row.wins) +
               ",\"draws\":" + std::to_string(row.draws) + ",\"losses\":" + std::to_string(row.losses) +
               ",\"win_rate\":" + std::to_string(row.win_rate) + ",\"families\":" + json_counts(row.family_games) + "}";
    }

    const PositionFeatures features = position_features(position);
    std::vector<std::size_t> histogram(10, 0);
    std::vector<std::pair<double, const PlyObservation*>> neighbors;
    for (const PlyObservation& observation : snapshot.observations) {
        if (observation.mover != position.side_to_move()) {
            continue;
        }
        const double sim = similarity(observation.features, features, config);
        if (sim <= 0.0) {
            continue;
        }
        ++histogram[std::min<std::size_t>(9, static_cast<std::size_t>(sim * 10.0))];
        neighbors.emplace_back(sim, &observation);
    }
    std::stable_sort(neighbors.begin(), neighbors.end(),
                     [](const auto& lhs, const auto& rhs) { return lhs.first > rhs.first; });
    neighbors.resize(std::min(neighbors.size(), neighbor_limit));
    out += "],\"neighbors\":[";
    for (std::size_t index = 0; index < neighbors.size(); ++index) {
        const PlyObservation& observation = *neighbors[index].second;
        out += std::string(index ? "," : "") + "{\"sfen\":" + json_string(observation.sfen) +
               ",\"move\":" + json_string(observation.move_usi) + ",\"family\":" + json_string(observation.family) +
               ",\"similarity\":" + std::to_string(neighbors[index].first) + "}";
    }
    out += "],\"similarity_histogram\":[";
    for (std::size_t index = 0; index < histogram.size(); ++index) {
        out += std::string(index ? "," : "") + std::to_string(histogram[index]);
    }

    out += "],\"reanalysis\":[";
    bool first = true;
    for (const ReanalysisObservation& entry : snapshot.reanalysis) {
        if (entry.features.key != features.key) {
            continue;
        }
        out += std::string(first ? "" : ",") + "{\"move\":" + json_string(entry.move_usi) +
               ",\"score_cp\":" + std::to_string(entry.score_cp) + ",\"depth\":" + std::to_string(entry.depth) +
               ",\"nodes\":" + std::to_string(entry.nodes) + ",\"source\":" + json_string(entry.source) + "}";
        first = false;
    }

    out += "],\"decision\":{\"move\":" + json_string(provenance.selected_move) +
           ",\"source\":" + json_string(provenance.selection_source) +
           ",\"confidence\":" + std::to_string(provenance.confidence) +
           ",\"move_weight\":" + std::to_string(provenance.move_weight) +
           ",\"effective_sample_size\":" + std::to_string(provenance.effective_sample_size) +
           ",\"config_hash\":" + json_string(provenance.weighting_config_hash) + ",\"votes\":[";
    for (std::size_t index = 0; index < provenance.top_alternatives.size(); ++index) {
        const MoveVote& vote = provenance.top_alternatives[index];
        out += std::string(index ? "," : "") + "{\"move\":" + json_string(vote.move_usi) +
               ",\"score\":" + std::to_string(vote.score) + ",\"games\":" + std::to_string(vote.games) + "}";
    }
    out += "]}}";
    return out;
}

/*
{
  "責務": { "decide_move": "完全一致・一般化・Pure 構成要素の規則で 1 手を決める純粋関数" },
  "処理": [
    "終局・合法手なしなら指さずに理由を返す",
    "Core の千日手判定で反則側になる手は、他に手があれば候補から外す",
    "構成要素に応じて完全一致、重み付き投票、類似 1 件のいずれかを使う",
    "中断・時間切れの時は合法手の先頭を返す",
    "DB の手は現局面の合法手に無ければ捨てる"
  ],
  "引数": {
    "snapshot": "判定に使う固定済みの snapshot",
    "config": "構成要素と重み",
    "position": "現局面",
    "history": "実対局の局面履歴。末尾は position",
    "limits": "時間上限",
    "cancel": "中断旗"
  },
  "戻り値": { "decision": "選んだ手と provenance" },
  "副作用": { "状態": "なし" },
  "補足": [
    "同じ snapshot・局面・設定なら同じ手を返す（乱数を使わない）",
    "候補の決定順は USI 文字列の昇順で固定する"
  ]
}
*/
LeagueDecision decide_move(const LeagueDBSnapshot& snapshot, const LeagueDatabaseGoConfig& config,
                           const Position& position, std::span<const Position> history, const SearchLimits& limits,
                           const std::atomic<bool>& cancel) {
    LeagueDecision decision;
    DecisionProvenance& provenance = decision.provenance;
    provenance.snapshot_id = snapshot.snapshot_id;
    provenance.weighting_config_hash = weighting_config_hash(config, snapshot);
    provenance.selection_source = "none";

    const TerminalPositionResult terminal = adjudicate_terminal_position(position);
    if (terminal.status != TerminalPositionStatus::Ongoing) {
        provenance.stop = "terminal";
        return decision;
    }
    const std::vector<Move> legal = generate_legal_moves(position);
    if (legal.empty()) {
        provenance.stop = "no_legal_moves";
        return decision;
    }

    DecisionContext context{
        snapshot, config, position, limits, cancel, std::chrono::steady_clock::now(), position_features(position),
        {},       {}};
    for (const Move& move : legal) {
        context.candidates.push_back(Candidate{move_to_usi(move), move});
    }
    std::stable_sort(context.candidates.begin(), context.candidates.end(),
                     [](const Candidate& lhs, const Candidate& rhs) { return lhs.usi < rhs.usi; });
    for (const Candidate& candidate : context.candidates) {
        context.legal_usi.insert(candidate.usi);
    }

    // Core の千日手判定で、指した側が反則になる手は他に手があれば外す
    if (!history.empty() && history.size() + 1 >= kRepetitionMinHistory) {
        std::vector<Candidate> allowed;
        for (const Candidate& candidate : context.candidates) {
            std::vector<Position> extended(history.begin(), history.end());
            extended.push_back(position.after_move(candidate.move));
            const RepetitionStatus status = adjudicate_repetition(extended).status;
            if (!mover_loses_by_repetition(status, position.side_to_move())) {
                allowed.push_back(candidate);
            }
        }
        if (!allowed.empty()) {
            context.candidates = std::move(allowed);
        }
    }

    const ComponentKind kind = config.component;
    bool decided = false;
    if (uses_exact(kind) && !interruption(context)) {
        decided = decide_exact(context, decision);
    }
    if (!decided && uses_weighted(kind) && !interruption(context)) {
        decided = decide_weighted(
            context, kind == ComponentKind::PureWeightedLeagueVoteV1 ? "weighted_vote" : "unknown", decision);
    }
    if (!decided && kind == ComponentKind::PurePositionSimilarityDbV1 && !interruption(context)) {
        decided = decide_similar(context, decision);
    }
    if (decided) {
        return decision;
    }

    // 根拠が無い、または中断された時は合法手の先頭を指す
    const std::optional<std::string> stop = interruption(context);
    const std::string reason = stop ? *stop : std::string("fallback_first_legal");
    finish_with(context, context.candidates.front().usi, "fallback", reason, decision);
    return decision;
}

/*
{
  "責務": { "LeagueDatabaseGoEngine": "設定と初期 snapshot を受けて Engine を作る" },
  "引数": {
    "config": "構成要素と重み",
    "snapshot": "初期の snapshot。空は許さない"
  },
  "エラー": { "std::invalid_argument": "snapshot が空" }
}
*/
LeagueDatabaseGoEngine::LeagueDatabaseGoEngine(LeagueDatabaseGoConfig config,
                                               std::shared_ptr<const LeagueDBSnapshot> snapshot)
    : config_(config), latest_(snapshot), pinned_(snapshot) {
    if (!snapshot) {
        throw std::invalid_argument("league database snapshot must not be empty");
    }
}

/*
{
  "責務": { "name": "構成要素の名前を返す" },
  "戻り値": { "name": "league_database_go など。Registry の個体名と同じ" }
}
*/
std::string LeagueDatabaseGoEngine::name() const {
    return std::string(component_name(config_.component));
}

/*
{
  "責務": { "search": "履歴なしの探索。局面だけを履歴とみなして決定する" },
  "引数": {
    "position": "探索対象の局面",
    "limits": "時間上限"
  },
  "戻り値": { "result": "best_move は合法手。info に出所と停止理由" }
}
*/
SearchResult LeagueDatabaseGoEngine::search(const Position& position, const SearchLimits& limits) {
    const Position single[1] = {position};
    return search_with_history_result(position, limits, std::span<const Position>(single, 1));
}

/*
{
  "責務": { "history_aware": "履歴を千日手判定に使うため true を返す" },
  "戻り値": { "aware": "true" }
}
*/
bool LeagueDatabaseGoEngine::history_aware() const {
    return true;
}

/*
{
  "責務": { "search": "履歴つきの探索要求を処理する" },
  "処理": [
    "履歴が空、または末尾が探索対象と一致しなければ例外を投げる",
    "探索本体へ履歴を渡す"
  ],
  "引数": { "request": "局面・上限・履歴をまとめた要求" },
  "戻り値": { "result": "探索結果" },
  "エラー": { "std::invalid_argument": "履歴が空、または末尾が探索対象と一致しない" }
}
*/
SearchResult LeagueDatabaseGoEngine::search(const SearchRequest& request) {
    if (request.history.positions.empty() ||
        !detail::same_position(request.history.positions.back(), request.position)) {
        throw std::invalid_argument("search request history must end at the searched position");
    }
    return search_with_history_result(request.position, request.limits, request.history.positions);
}

/*
{
  "責務": { "begin_game": "対局開始時に最新の snapshot を pin する（Frozen で有効）" },
  "副作用": { "pinned_": "最新の snapshot へ差し替える" }
}
*/
void LeagueDatabaseGoEngine::begin_game() {
    pinned_ = latest_;
}

/*
{
  "責務": { "update_snapshot": "DB の新しい snapshot を登録する（Frozen の対局中は pin を変えない）" },
  "引数": { "snapshot": "新しい snapshot。空は許さない" },
  "副作用": { "latest_": "差し替える" },
  "エラー": { "std::invalid_argument": "snapshot が空" }
}
*/
void LeagueDatabaseGoEngine::update_snapshot(std::shared_ptr<const LeagueDBSnapshot> snapshot) {
    if (!snapshot) {
        throw std::invalid_argument("league database snapshot must not be empty");
    }
    latest_ = std::move(snapshot);
}

/*
{
  "責務": { "decide": "現在使う snapshot で provenance 付きの決定を返す" },
  "引数": {
    "position": "現局面",
    "history": "局面履歴。末尾は position",
    "limits": "時間上限"
  },
  "戻り値": { "decision": "選んだ手と provenance" }
}
*/
LeagueDecision LeagueDatabaseGoEngine::decide(const Position& position, std::span<const Position> history,
                                              const SearchLimits& limits) const {
    const std::shared_ptr<const LeagueDBSnapshot> snapshot = active_snapshot();
    return decide_move(*snapshot, config_, position, history, limits, cancel_);
}

/*
{
  "責務": { "request_cancel": "実行中または次の探索へ中断を要求する" },
  "副作用": { "cancel_": "true になる" }
}
*/
void LeagueDatabaseGoEngine::request_cancel() noexcept {
    cancel_.store(true, std::memory_order_relaxed);
}

/*
{
  "責務": { "clear_cancel": "中断要求を取り消す" },
  "副作用": { "cancel_": "false になる" }
}
*/
void LeagueDatabaseGoEngine::clear_cancel() noexcept {
    cancel_.store(false, std::memory_order_relaxed);
}

/*
{
  "責務": { "cancel_requested": "中断要求が立っているかを返す" },
  "戻り値": { "requested": "旗が立っていれば true" }
}
*/
bool LeagueDatabaseGoEngine::cancel_requested() const noexcept {
    return cancel_.load(std::memory_order_relaxed);
}

/*
{
  "責務": { "active_snapshot": "現在の pin 方式で使う snapshot を返す" },
  "処理": [
    "Frozen は対局開始時に pin した snapshot を使う",
    "Live は最新の snapshot を使う"
  ],
  "戻り値": { "snapshot": "使う snapshot" }
}
*/
std::shared_ptr<const LeagueDBSnapshot> LeagueDatabaseGoEngine::active_snapshot() const {
    return config_.pin_mode == PinMode::Frozen ? pinned_ : latest_;
}

/*
{
  "責務": { "search_with_history_result": "決定を探索結果へ変換する内部の共通処理" },
  "処理": [
    "decide で決定と provenance を得る",
    "完全一致の手だけ勝率から評価値を作る（暫定 #345）",
    "info に出所・停止理由・snapshot・選んだ手を書く"
  ],
  "引数": {
    "position": "探索対象の局面",
    "limits": "時間上限",
    "history": "局面履歴"
  },
  "戻り値": { "result": "探索結果" }
}
*/
SearchResult LeagueDatabaseGoEngine::search_with_history_result(const Position& position, const SearchLimits& limits,
                                                                std::span<const Position> history) {
    const LeagueDecision decision = decide(position, history, limits);
    const DecisionProvenance& provenance = decision.provenance;
    SearchResult result;
    if (decision.move) {
        result.best_move = *decision.move;
        result.depth = 1;
    }
    if (provenance.selection_source == "exact") {
        result.score_cp = static_cast<std::int32_t>(
            std::lround((provenance.move_weight - 0.5) * 2.0 * static_cast<double>(config_.score_scale_cp)));
    }
    result.nodes = provenance.observations_scanned;
    result.info = std::string(component_name(config_.component)) + " source=" + provenance.selection_source +
                  " stop=" + provenance.stop + " snapshot=" + provenance.snapshot_id +
                  " selected=" + provenance.selected_move;
    return result;
}

} // namespace kadoka::shogi::league_db_go
