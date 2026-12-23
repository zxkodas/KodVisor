#include "options.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Reads a whole number. Returns false if it isn't between these two.
static bool read_number(const char *text, int min, int max, int *number)
{
    char *end;
    long value = strtol(text, &end, 10);
    *number = (int)value;
    return end != text && !*end && value >= min && value <= max;
}

static bool read_option(const char *option, const char *value, Options *options)
{
    const struct {
        const char *option;
        const char **place;
    } texts[] = {
        {"--bios", &options->bios}, {"--screen", &options->screen}, {"--floppy", &options->floppy},
        {"--name", &options->name}, {"--picture", &options->picture}, {"--setup", &options->setup},
        {"--pc-memory", &options->pc_memory}, {"--uefi-settings", &options->uefi_settings}
    };
    for (size_t i = 0; i < sizeof(texts) / sizeof(*texts); i++) {
        if (strcmp(option, texts[i].option) != 0) continue;
        *texts[i].place = value;
        return true;
    }
    if (strcmp(option, "--cd") == 0) {
        options->has_cd_drive = true;
        options->cd = strcmp(value, "none") == 0 ? NULL : value;
        return true;
    }
    if (strcmp(option, "--network") == 0) {
        options->has_network = strcmp(value, "nat") == 0;
        return options->has_network || strcmp(value, "none") == 0;
    }
    if (strcmp(option, "--clock") == 0) {
        options->has_utc_clock = strcmp(value, "utc") == 0;
        return options->has_utc_clock || strcmp(value, "local") == 0;
    }
    if (strcmp(option, "--disk") == 0) {
        if (options->disk_count == DISK_CABLES) return false;
        options->disks[options->disk_count++] = value;
        return true;
    }
    if (strcmp(option, "--memory") == 0) return read_number(value, MEMORY_MIN, MEMORY_MAX, &options->memory);
    if (strcmp(option, "--share-port") == 0) return read_number(value, 1, 65535, &options->shared_port);
    return false;
}

bool options_read(int argc, char **argv, Options *options)
{
    *options = (Options){0};
    int next = 1; // the next argument to look at
    for (; next + 1 < argc && strncmp(argv[next], "--", 2) == 0; next += 2) {
        if (!read_option(argv[next], argv[next + 1], options)) return false;
    }
    options->file_count = argc - next;
    if ((options->picture || options->setup) && !options->screen) return false;
    if (options->bios) return options->file_count == 0;
    if (options->file_count != 1 && options->file_count != 2) return false;
    for (int i = 0; i < options->file_count; i++) {
        options->files[i] = argv[next + i];
        if (strncmp(options->files[i], "--", 2) == 0) return false; // an option without its value
    }
    // Only a PC with a BIOS can use these. The memory too: boot.c prepares it for at most 1 GiB.
    return !options->screen && !options->floppy && !options->has_cd_drive && !options->disk_count
        && !options->memory && !options->name && !options->picture && !options->setup
        && !options->pc_memory && !options->uefi_settings && !options->has_network && !options->has_utc_clock;
}

void options_show_help(void)
{
    printf("Usage: vm [options] guest.bin\n"
           "       vm [options] linux-kernel [initramfs]\n"
           "       vm [options] --bios bios.bin\n"
           "       vm --new-disk disk.img 500\n"
           "--bios bios.bin    starts like a real PC, with this BIOS. It can also be OVMF, a UEFI\n"
           "--screen vga.bin   adds a screen, in a window, with this program for its graphics\n"
           "                   card. It needs --bios\n"
           "--setup setup.rom  shows KodVisor's start screen, instead of the BIOS's own menu. F2\n"
           "                   opens its setup. It needs --screen\n"
           "--pc-memory file   keeps the settings of the BIOS in this file while the PC is off.\n"
           "                   It needs --bios\n"
           "--uefi-settings file  the same for the settings of a UEFI, such as which system starts\n"
           "--disk disk.img    adds a hard disk, which is this file. The guest changes it. It\n"
           "                   needs --bios. Use it twice for two disks. The first one starts\n"
           "--cd disc.iso      adds a CD drive with this disc, which the guest can't change. It\n"
           "                   needs --bios. The first disk starts, and if it can't, the CD.\n"
           "                   With \"none\" the drive starts empty\n"
           "--new-disk         makes the file for an empty disk, of 500 MB here, and ends\n"
           "--floppy disk.img  adds a floppy disk, and starts from it. The file never changes.\n"
           "                   It needs --bios\n"
           "--memory 512       gives the PC 512 MB of memory, from 64 to 2048. Without this, it\n"
           "                   has 256. It needs --bios\n"
           "--name \"My PC\"     the name in the title of the window. It needs --bios\n"
           "--picture last.png saves a small picture of the screen there when the VM ends. It\n"
           "                   needs --screen\n"
           "--network nat      adds a network card, an Intel PRO/1000 T, which reaches the internet\n"
           "                   through this PC. With \"none\" there is no card, as without this\n"
           "                   option. It needs --bios. A guest without a BIOS always has a card\n"
           "--clock utc        sets the PC's clock to UTC, the time without time zones, as Linux wants\n"
           "                   it. Without this, or with \"local\", it shows your time, for Windows\n"
           "                   and DOS. It needs --bios. A guest without a BIOS always gets UTC\n"
           "--share-port 8000  lets the guest use port 8000 of this PC, as 10.0.2.2:8000\n"
           "In the terminal, Ctrl+Alt+C closes the VM. Without a screen, Ctrl+Alt+P pauses it\n"
           "or goes on.\n");
}
