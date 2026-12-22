#include "../core/source/cue.hpp"
#include "check.hpp"

using rb::cue_matches;

namespace {
const std::vector<std::string> tracks = {"My Game (Track 1).bin", "two.bin"};
}

TEST(names_with_and_without_quotes) {
    CHECK(cue_matches("FILE \"My Game (Track 1).bin\" BINARY\r\n  TRACK 01 MODE2/2352\r\n    INDEX 01 00:00:00\r\n", tracks));
    CHECK(cue_matches("FILE My Game (Track 1).bin BINARY\nFILE two.bin BINARY", tracks));
    CHECK(cue_matches("  file\ttwo.bin\tBINARY \r  Track 01 AUDIO\r", tracks));
    CHECK(cue_matches("FILE two.bin", tracks));
    CHECK(cue_matches("FILE\"two.bin\"BINARY", tracks));
    CHECK(cue_matches("\xef\xbb\xbf" "FiLe \"two.bin\" BINARY\n", tracks));
}

TEST(names_that_are_not_there) {
    for (const char* cue : {"FILE \"Two.bin\" BINARY", "FILE \"three.bin\" BINARY", "FILE \"disc/two.bin\" BINARY",
                            "FILE \"two.bin BINARY", "FILE \"two.bin \" BINARY", "FILE \"\" BINARY", "FILE", "FILE \"",
                            "FILE \"two.bin\" BINARY\nFILE \"three.bin\" BINARY"})
        CHECK(!cue_matches(cue, tracks));
}

TEST(no_file_line) {
    CHECK(!cue_matches("", tracks));
    CHECK(!cue_matches("REM FILE \"two.bin\" BINARY\nTRACK 01 AUDIO\n", tracks));
    CHECK(!cue_matches("FILES \"two.bin\" BINARY\n", tracks));
}

TEST_MAIN
