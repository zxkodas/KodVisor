#include "options.h"
#include "tests.h"

#include <string.h>

// The command is one text here, with a "|" between its parts.
static bool read(const char *command, Options *options)
{
    static char text[256];
    char *argv[32] = {"vm"};
    int argc = 1;
    snprintf(text, sizeof(text), "%s", command);
    for (char *part = strtok(text, "|"); part; part = strtok(NULL, "|")) argv[argc++] = part;
    return options_read(argc, argv, options);
}

void test_options(void)
{
    Options options;
    CHECK(read("--bios|b|--disk|one|--disk|two|--cd|c|--floppy|f|--screen|s|--memory|512|--name|My PC|--picture|p|--setup|r|--pc-memory|m", &options), true);
    CHECK(strcmp(options.bios, "b"), 0);
    CHECK(options.disk_count, 2);
    CHECK(strcmp(options.disks[1], "two"), 0);
    CHECK(strcmp(options.cd, "c"), 0);
    CHECK(strcmp(options.floppy, "f"), 0);
    CHECK(strcmp(options.screen, "s"), 0);
    CHECK(options.memory, 512);
    CHECK(strcmp(options.name, "My PC"), 0);
    CHECK(strcmp(options.picture, "p"), 0);
    CHECK(strcmp(options.setup, "r"), 0);
    CHECK(strcmp(options.pc_memory, "m"), 0);
    CHECK(read("--share-port|8000|kernel|files", &options), true);
    CHECK(options.shared_port, 8000);
    CHECK(options.file_count, 2);
    CHECK(strcmp(options.files[1], "files"), 0);
    CHECK(options.memory, 0);
    CHECK(options.has_cd_drive, false);
    CHECK(read("--bios|b|--cd|none", &options), true);
    CHECK(options.has_cd_drive, true);
    CHECK(options.cd == NULL, true); // empty

    CHECK(options.has_network, false);
    CHECK(options.has_utc_clock, false);
    CHECK(read("--bios|b|--clock|utc", &options) && options.has_utc_clock, true);
    CHECK(read("--bios|b|--clock|local", &options) && !options.has_utc_clock, true);
    CHECK(read("--bios|b|--network|nat", &options), true);
    CHECK(options.has_network, true);
    CHECK(read("--bios|b|--network|none", &options), true);
    CHECK(options.has_network, false);

    CHECK(read("--bios|b|--memory|64", &options), true);
    CHECK(read("--bios|b|--memory|2048", &options), true);
    static const char *const wrong[] = {
        "", "--bios", "--bios|b|file", "a|b|c", "--what|x|file", "--cd|c|file", "--cd|none|file", "--memory|512|file",
        "--picture|p|file", "--bios|b|--picture|p", "--setup|r|file", "--pc-memory|m|file", "--bios|b|--setup|r",
        "--bios|b|--memory|63", "--bios|b|--memory|2049", "--bios|b|--memory|lots",
        "--bios|b|--memory|512x", "--bios|b|--disk|1|--disk|2|--disk|3", "--share-port|0|file",
        "--network|nat|file", "--bios|b|--network|wifi", "--clock|utc|file", "--bios|b|--clock|noon"
    };
    for (int i = 0; i < sizeof(wrong) / sizeof(*wrong); i++) {
        CHECK(read(wrong[i], &options), false);
    }
}
