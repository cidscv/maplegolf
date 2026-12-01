/*
 * Tests of the program's command line: each option read into its field,
 * the limits of the numbers, and what isn't an option.
 */

#include <SDL3/SDL.h>

#include "config.h"
#include "options.h"
#include "test_support.h"

// Parses the words given after the program's name, which ends with NULL
static bool ParseWords(Options *options, const char *const *words) {
    char *argv[16];
    int argc = 1;

    argv[0] = "mariogolf64";
    while (words[argc - 1] != NULL) {
        SDL_assert(argc < (int)SDL_arraysize(argv));
        argv[argc] = (char *)words[argc - 1];
        argc++;
    }

    return ParseOptions(argc, argv, options);
}

// A macro's value as a string
#define STRING_OF(macro) SDL_STRINGIFY_ARG(macro)

#define PARSE(options, ...) ParseWords((options), (const char *const[]) {__VA_ARGS__, NULL})

// With no options, each is unset, whatever the structure held before
static void TestNoOptionsLeavesAllUnset(void) {
    Options options;
    char *argv[] = {"mariogolf64"};

    SDL_memset(&options, 0xA5, sizeof(options));
    EXPECT(ParseOptions(1, argv, &options));
    EXPECT(options.romPath == NULL);
    EXPECT(options.savePath == NULL);
    EXPECT(options.configPath == NULL);
    EXPECT(options.screenshotPath == NULL);
    EXPECT(options.inputScriptPath == NULL);
    EXPECT(options.recordingPath == NULL);
    EXPECT(options.renderScale == 0);
    EXPECT(options.frameLimit == 0);
    EXPECT(options.gameFrameLimit == 0);
    EXPECT(!options.isFullscreen);
    EXPECT(!options.isGpuDebug);
    EXPECT(!options.isHeadless);
    EXPECT(!options.isVersionShown);
}

// Each path goes to its own field, and a word that isn't an option is the ROM
static void TestPathsGoToTheirFields(void) {
    Options options;

    EXPECT(PARSE(
        &options,
        "--save",
        "a.sra",
        "--config",
        "b.ini",
        "--screenshot",
        "c.png",
        "--input-script",
        "d.txt",
        "--record",
        "e.txt",
        "rom.z64"
    ));
    EXPECT_STRING(options.savePath, "a.sra");
    EXPECT_STRING(options.configPath, "b.ini");
    EXPECT_STRING(options.screenshotPath, "c.png");
    EXPECT_STRING(options.inputScriptPath, "d.txt");
    EXPECT_STRING(options.recordingPath, "e.txt");
    EXPECT_STRING(options.romPath, "rom.z64");
}

// Each switch sets its own field alone
static void TestSwitchesSetTheirFields(void) {
    Options options;

    EXPECT(PARSE(&options, "--headless"));
    EXPECT(options.isHeadless && !options.isFullscreen && !options.isGpuDebug);
    EXPECT(!options.isVersionShown && !options.isRealTime);
    EXPECT(PARSE(&options, "--headless", "--real-time"));
    EXPECT(options.isHeadless && options.isRealTime);
    EXPECT(PARSE(&options, "--fullscreen"));
    EXPECT(!options.isHeadless && options.isFullscreen && !options.isGpuDebug);
    EXPECT(PARSE(&options, "--gpu-debug"));
    EXPECT(!options.isHeadless && !options.isFullscreen && options.isGpuDebug);
    EXPECT(PARSE(&options, "--version"));
    EXPECT(!options.isHeadless && !options.isFullscreen && !options.isGpuDebug);
    EXPECT(options.isVersionShown);
}

// The scale goes from 1 to CONFIG_SCALE_MAX
static void TestScaleIsWithinItsLimits(void) {
    Options options;

    EXPECT(!PARSE(&options, "--scale", "0"));
    EXPECT(PARSE(&options, "--scale", "1"));
    EXPECT(options.renderScale == 1);
    EXPECT(PARSE(&options, "--scale", STRING_OF(CONFIG_SCALE_MAX)));
    EXPECT(options.renderScale == CONFIG_SCALE_MAX);
    EXPECT(!PARSE(&options, "--scale", "9"));
}

// The resolution is a height in pixels, from the N64's 240 up
static void TestResolutionIsWithinItsLimits(void) {
    Options options;

    EXPECT(!PARSE(&options, "--resolution", "239"));
    EXPECT(PARSE(&options, "--resolution", "1440"));
    EXPECT(options.renderHeight == 1440 && options.renderScale == 0);
    EXPECT(PARSE(&options, "--resolution", STRING_OF(CONFIG_RESOLUTION_MAX)));
    EXPECT(options.renderHeight == CONFIG_RESOLUTION_MAX);
    EXPECT(!PARSE(&options, "--resolution", "4321"));
    EXPECT(!PARSE(&options, "--resolution", "1080p"));
}

// Both counts of frames start at 1, each going to its own field
// The input delay is a count of frames, from 0, or auto
static void TestInputDelay(void) {
    Options options;

    EXPECT(PARSE(&options, "--host", "27064") && options.inputDelay == OPTIONS_DEFAULT_INPUT_DELAY);
    EXPECT(PARSE(&options, "--input-delay", "0") && options.inputDelay == 0);
    EXPECT(PARSE(&options, "--input-delay", "30") && options.inputDelay == 30);
    EXPECT(
        PARSE(&options, "--input-delay", "auto") && options.inputDelay == OPTIONS_INPUT_DELAY_AUTO
    );
    EXPECT(!PARSE(&options, "--input-delay", "31"));
    EXPECT(!PARSE(&options, "--input-delay", "-1"));
    EXPECT(!PARSE(&options, "--input-delay", "Auto"));
}

// The name to go by online is taken as typed; the game cleans it
static void TestPlayerName(void) {
    Options options;

    EXPECT(PARSE(&options, "--host-room") && options.playerName == NULL);
    EXPECT(PARSE(&options, "--name", "Ann Lee") && SDL_strcmp(options.playerName, "Ann Lee") == 0);
    EXPECT(!PARSE(&options, "--name"));
}

// Coming back to a room takes its code and a token, together
static void TestReturnRoom(void) {
    Options options;

    EXPECT(PARSE(&options, "--return-room", "BCDFG", "--room-token", "00ff00ff00ff00ff"));
    EXPECT(SDL_strcmp(options.returnRoomCode, "BCDFG") == 0);
    EXPECT(options.roomToken == 0x00ff00ff00ff00ffull);
    EXPECT(!PARSE(&options, "--return-room", "BCDFG"));
    EXPECT(!PARSE(&options, "--room-token", "1"));
    EXPECT(!PARSE(&options, "--return-room", "BCDFG", "--room-token", "0"));
    EXPECT(!PARSE(&options, "--return-room", "BCDFG", "--room-token", "xyz"));
    EXPECT(!PARSE(&options, "--return-room", "BCDFG", "--room-token", "1", "--host-room"));
    EXPECT(
        PARSE(&options, "--online-notice", "Bo left.") &&
        SDL_strcmp(options.onlineNotice, "Bo left.") == 0
    );
}

static void TestFrameCountsStartAtOne(void) {
    Options options;

    EXPECT(!PARSE(&options, "--frames", "0"));
    EXPECT(!PARSE(&options, "--frames", "-1"));
    EXPECT(PARSE(&options, "--frames", "1"));
    EXPECT(options.frameLimit == 1 && options.gameFrameLimit == 0);
    EXPECT(!PARSE(&options, "--game-frames", "0"));
    EXPECT(!PARSE(&options, "--game-frames", "-1"));
    EXPECT(PARSE(&options, "--game-frames", "1"));
    EXPECT(options.gameFrameLimit == 1 && options.frameLimit == 0);
    EXPECT(PARSE(&options, "--frames", "29478", "--game-frames", "12345"));
    EXPECT(options.frameLimit == 29478 && options.gameFrameLimit == 12345);
}

// A number must be the option's whole word: not empty, and with nothing
// after its digits
static void TestNumbersAreWholeWords(void) {
    Options options;

    EXPECT(!PARSE(&options, "--scale", "2x"));
    EXPECT(!PARSE(&options, "--scale", ""));
    EXPECT(!PARSE(&options, "--frames", "10abc"));
    EXPECT(!PARSE(&options, "--frames", "1.5"));
    EXPECT(!PARSE(&options, "--frames", ""));
    EXPECT(!PARSE(&options, "--game-frames", "7 8"));
    EXPECT(!PARSE(&options, "--game-frames", "x"));
}

// The counts end at the largest 32-bit number on every host, the largest
// long where it is 32 bits wide, as on Windows
static void TestFrameCountsEndAtLargestInt32(void) {
    Options options;

    EXPECT(PARSE(&options, "--frames", "2147483647"));
    EXPECT(options.frameLimit == 2147483647L);
    EXPECT(!PARSE(&options, "--frames", "2147483648"));
    EXPECT(!PARSE(&options, "--frames", "99999999999999999999"));
    EXPECT(PARSE(&options, "--game-frames", "2147483647"));
    EXPECT(options.gameFrameLimit == 2147483647L);
    EXPECT(!PARSE(&options, "--game-frames", "2147483648"));
}

// An unknown option, a second ROM or an option without its value is refused
static void TestOtherWordsAreRefused(void) {
    Options options;

    EXPECT(!PARSE(&options, "--sale", "a.sra"));
    EXPECT(!PARSE(&options, "-h"));
    EXPECT(!PARSE(&options, "one.z64", "two.z64"));
    EXPECT(!PARSE(&options, "--save"));
    EXPECT(!PARSE(&options, "--frames"));
    EXPECT(!PARSE(&options, "--scale"));
}

// Without limits
static const Options f_Unlimited = {0};
// With a limit on the retraces, or on the game's frames
static const Options f_TenRetraces = {.frameLimit = 10};
static const Options f_HundredGameFrames = {.gameFrameLimit = 100};
// With both, of which the first reached ends the run
static const Options f_BothLimits = {.frameLimit = 10, .gameFrameLimit = 100};

// A run without limits ends whenever it stops, even before its first frame
static void TestUnlimitedRunEndsAnywhere(void) {
    EXPECT(HasRunReachedLimit(&f_Unlimited, 0, 0));
    EXPECT(HasRunReachedLimit(&f_Unlimited, 1, 0));
    EXPECT(HasRunReachedLimit(&f_Unlimited, 2147483647L, 2147483647L));
}

// A limited run is finished at its limit and past it, not one frame short,
// whatever the other count, which no limit governs
static void TestLimitedRunEndsAtItsLimit(void) {
    EXPECT(!HasRunReachedLimit(&f_TenRetraces, 0, 0));
    EXPECT(!HasRunReachedLimit(&f_TenRetraces, 9, 2147483647L));
    EXPECT(HasRunReachedLimit(&f_TenRetraces, 10, 0));
    EXPECT(HasRunReachedLimit(&f_TenRetraces, 11, 0));
    EXPECT(!HasRunReachedLimit(&f_HundredGameFrames, 0, 0));
    EXPECT(!HasRunReachedLimit(&f_HundredGameFrames, 2147483647L, 99));
    EXPECT(HasRunReachedLimit(&f_HundredGameFrames, 0, 100));
    EXPECT(HasRunReachedLimit(&f_HundredGameFrames, 0, 101));
}

// With both limits, reaching either finishes the run
static void TestEitherLimitEndsRun(void) {
    EXPECT(!HasRunReachedLimit(&f_BothLimits, 9, 99));
    EXPECT(HasRunReachedLimit(&f_BothLimits, 10, 99));
    EXPECT(HasRunReachedLimit(&f_BothLimits, 9, 100));
    EXPECT(HasRunReachedLimit(&f_BothLimits, 10, 100));
}

// Starting again keeps the program, its settings and its ROM, and drops
// what plays a game at once, with each option's value
static void TestRestartDropsWhatPlaysAtOnce(void) {
    char *argv[] = {
        "./mariogolf64",
        "--config",
        "my.ini",
        "--host-room",
        "--players",
        "3",
        "--relay",
        "relay.example.com",
        "--input-script",
        "a.txt",
        "--frames",
        "60",
        "--fullscreen",
        "--join-room",
        "BCDFG",
        "--headless",
        "rom.z64"
    };
    const char *expected[] = {
        "./mariogolf64",
        "--config",
        "my.ini",
        "--relay",
        "relay.example.com",
        "--fullscreen",
        "rom.z64",
        NULL
    };
    char **arguments = MakeRestartArguments((int)SDL_arraysize(argv), argv);
    size_t i;

    EXPECT(arguments != NULL);
    if (arguments == NULL) {
        return;
    }

    for (i = 0; i < SDL_arraysize(expected); i++) {
        EXPECT(
            (arguments[i] == NULL && expected[i] == NULL) ||
            (arguments[i] != NULL &&
                expected[i] != NULL &&
                SDL_strcmp(arguments[i], expected[i]) == 0)
        );
    }

    SDL_free(arguments);
}

int main(void) {
    TestInputDelay();
    TestPlayerName();
    TestReturnRoom();
    TestNoOptionsLeavesAllUnset();
    TestPathsGoToTheirFields();
    TestSwitchesSetTheirFields();
    TestScaleIsWithinItsLimits();
    TestResolutionIsWithinItsLimits();
    TestFrameCountsStartAtOne();
    TestNumbersAreWholeWords();
    TestFrameCountsEndAtLargestInt32();
    TestOtherWordsAreRefused();
    TestUnlimitedRunEndsAnywhere();
    TestLimitedRunEndsAtItsLimit();
    TestEitherLimitEndsRun();
    TestRestartDropsWhatPlaysAtOnce();
    return ReportTestResults("options_test");
}
