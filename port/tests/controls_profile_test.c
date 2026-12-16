/*
 * Tests of the controls profiles: their text, the [controls] section alone,
 * which reads back the same, and their files, saved, listed in order,
 * loaded and deleted, in a folder of the test's own.
 */

#include <SDL3/SDL.h>

#include "config.h"
#include "controls_profile.h"
#include "test_support.h"

#define FOLDER "controls_profile_test_folder/"

// A set of bindings unlike the defaults, with a stick of its own
static PadBindings MakeBindings(void) {
    PadBindings bindings;

    SetDefaultPadBindings(&bindings);
    ClearPadSources(&bindings, PAD_CONTROL_A);
    (void)AddPadSource(&bindings, PAD_CONTROL_A, (PadSource) {PAD_SOURCE_KEY, SDL_SCANCODE_SPACE});
    (void)AddPadSource(
        &bindings,
        PAD_CONTROL_A,
        (PadSource) {PAD_SOURCE_BUTTON, SDL_GAMEPAD_BUTTON_EAST}
    );
    ClearPadSources(&bindings, PAD_CONTROL_Z);
    bindings.stick.deadZone = 1000;
    bindings.stick.fullThrow = 25000;
    bindings.stick.range = 70;
    return bindings;
}

// The profile's text has the controls and nothing else, and reads back as
// they were
static void TestTextReadsBack(void) {
    const PadBindings written = MakeBindings();
    PadBindings read;
    int problems = -1;
    char *text = FormatControlsProfile(&written);

    EXPECT(text != NULL);
    if (text == NULL) {
        return;
    }

    EXPECT(SDL_strstr(text, "[controls]") != NULL);
    EXPECT(SDL_strstr(text, "[video]") == NULL && SDL_strstr(text, "[online]") == NULL);
    EXPECT(ParseControlsProfile(text, SDL_strlen(text), &read, &problems));
    EXPECT(problems == 0);
    EXPECT(SDL_memcmp(&read, &written, sizeof(read)) == 0);
    SDL_free(text);

    // A stick that can't be used is a problem, and the default stick stays
    text = SDL_strdup("[controls]\nstick_dead_zone = 30000\nstick_full_throw = 20000\n");
    EXPECT(ParseControlsProfile(text, SDL_strlen(text), &read, &problems));
    EXPECT(problems == 1 && read.stick.deadZone < read.stick.fullThrow);
    SDL_free(text);
}

// Names are of letters, digits, spaces, hyphens, underscores and brackets,
// at most 40, with no space first
static void TestNames(void) {
    EXPECT(IsControlsProfileNameValid("Smash layout (2)"));
    EXPECT(IsControlsProfileNameValid("a-b_c"));
    EXPECT(!IsControlsProfileNameValid(""));
    EXPECT(!IsControlsProfileNameValid(" lead"));
    EXPECT(!IsControlsProfileNameValid("../escape"));
    EXPECT(!IsControlsProfileNameValid("dot.ini"));
    EXPECT(IsControlsProfileNameValid("0123456789012345678901234567890123456789"));
    EXPECT(!IsControlsProfileNameValid("01234567890123456789012345678901234567890"));
}

// Saved profiles list in order, load as saved, take a new save of the same
// name in place of the old, and go when deleted; a bad name saves nothing
static void TestFiles(void) {
    char names[CONTROLS_PROFILE_MAX][CONTROLS_PROFILE_NAME_SIZE];
    PadBindings bindings = MakeBindings();
    PadBindings loaded;
    PadBindings defaults;

    (void)SDL_RemovePath(FOLDER "zeta.ini");
    (void)SDL_RemovePath(FOLDER "Alpha.ini");
    (void)SDL_RemovePath(FOLDER);
    SetControlsProfileFolder(FOLDER);
    EXPECT(ListControlsProfiles(names, CONTROLS_PROFILE_MAX) == 0);

    SetDefaultPadBindings(&defaults);
    EXPECT(SaveControlsProfile("zeta", &defaults));
    EXPECT(SaveControlsProfile("Alpha", &bindings));
    EXPECT(!SaveControlsProfile("../out", &bindings));
    EXPECT(ListControlsProfiles(names, CONTROLS_PROFILE_MAX) == 2);
    EXPECT_STRING(names[0], "Alpha");
    EXPECT_STRING(names[1], "zeta");

    EXPECT(LoadControlsProfile("Alpha", &loaded));
    EXPECT(SDL_memcmp(&loaded, &bindings, sizeof(loaded)) == 0);
    EXPECT(SaveControlsProfile("Alpha", &defaults));
    EXPECT(LoadControlsProfile("Alpha", &loaded));
    EXPECT(SDL_memcmp(&loaded, &defaults, sizeof(loaded)) == 0);
    EXPECT(!LoadControlsProfile("missing", &loaded));

    EXPECT(DeleteControlsProfile("zeta"));
    EXPECT(ListControlsProfiles(names, CONTROLS_PROFILE_MAX) == 1);
    EXPECT(!DeleteControlsProfile("zeta"));
    EXPECT(DeleteControlsProfile("Alpha"));
    (void)SDL_RemovePath(FOLDER);
    SetControlsProfileFolder(NULL);
}

int main(void) {
    TestTextReadsBack();
    TestNames();
    TestFiles();
    return ReportTestResults("controls_profile_test");
}
