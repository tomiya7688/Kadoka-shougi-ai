#include "kadoka/music/midi_export.hpp"
#include "kadoka/music/research.hpp"

#include <fstream>
#include <iostream>
#include <string>
#include <utility>

namespace {

// { "責務": { "save": "バイト列をファイルへ保存する" }, "引数": ["path: 保存先", "bytes: 内容"], "戻り値": ["成功なら true"] }
bool save(const std::string& path, const std::vector<std::uint8_t>& bytes) {
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return static_cast<bool>(out);
}

} // namespace

/*
{
  "責務": { "main": "自己対局実験を実行して指標を表示し、任意で1局目の MIDI と WAV を書き出す" },
  "引数": ["argv: [局数] [手数上限] [深さ] [出力の接頭辞]"],
  "戻り値": ["0: 成功、1: 引数か保存の失敗"]
}
*/
int main(const int argc, char** argv) {
    using namespace kadoka::music;
    try {
        const std::size_t games = argc > 1 ? std::stoul(argv[1]) : 4;
        const std::size_t plies = argc > 2 ? std::stoul(argv[2]) : 40;
        const int depth = argc > 3 ? std::stoi(argv[3]) : 1;
        // 減点の有無を同じ seed で比べる
        for (const auto& [label, penalty] : {std::pair{"guard", 300}, std::pair{"no_guard", 0}}) {
            std::vector<GameRecord> records;
            for (std::size_t game = 0; game < games; ++game) {
                SearchConfig config;
                config.depth = depth;
                config.seed = game * 1000;
                config.degeneracy_penalty = penalty;
                // 深さ1は抽出が無いので、開始の手を seed で変えて局を分ける
                auto start = kadoka::shogi::Position::startpos();
                MusicGame opening(start, first_sonifier_preset(), EvaluatorConfig{});
                SearchConfig first;
                const auto legal = search_music_move(opening, first).candidates;
                start = start.after_move(legal[game % legal.size()].move);
                records.push_back(run_self_play(start, config, plies));
            }
            const auto s = summarize_games(records);
            std::cout << label << " games=" << s.games << " music=" << s.mean_music << " held_out=" << s.mean_held_out
                      << " degenerate_permille=" << s.degenerate_permille << " plies=" << s.mean_plies
                      << " unique_positions=" << s.unique_positions << '\n';
            if (argc > 4 && !records.empty()) {
                const std::string prefix = std::string(argv[4]) + "_" + label;
                const auto midi = encode_midi(records.front().notes, MidiExportConfig{});
                const auto wav = encode_wav(records.front().notes);
                if (midi.error || !wav || !save(prefix + ".mid", midi.bytes) || !save(prefix + ".wav", *wav))
                    return 1;
            }
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
