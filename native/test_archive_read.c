#undef NDEBUG
#include <assert.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <psyz/cd.h>
#include "afile.h"
#include "cd_audio.h"
#include "farm_state.h"

FarmState game_state;

void cd_audio_stop(void) {}

int main(int argc, char **argv) {
    enum { RAW_SECTOR_SIZE = 2352, MODE1_PAYLOAD_OFFSET = 16 };
    enum { OLD_SECTOR = 1, NEW_SECTOR = 4, SECTOR_COUNT = 8 };
    enum { OLD_SIZE = DISC_SECTOR_SIZE, NEW_SIZE = 2 * DISC_SECTOR_SIZE };
    static const char cue_path[] = "./archive-test.cue";
    static const char image_path[] = "archive-test.bin";
    unsigned char sector[RAW_SECTOR_SIZE] = {0};
    u_long transfer[2 * DISC_SECTOR_SIZE / sizeof(u_long)];
    u_long other_transfer[OLD_SIZE / sizeof(u_long)];
    u8 *buffer = (u8 *)transfer;
    u8 *other_buffer = (u8 *)other_transfer;

    if (argc == 2) {
        assert(Psyz_CdSetDiskPath(cue_path) == 0);
        if (strcmp(argv[1], "--short-read") == 0) {
            afile_read_bytes(0, (SECTOR_COUNT - 1) * DISC_SECTOR_SIZE, NEW_SIZE, buffer, 1, 1);
        } else {
            assert(strcmp(argv[1], "--missing-archive") == 0);
            ResetGraph(0);
            afile_init();
        }
        return EXIT_SUCCESS;
    }

    FILE *image;
    assert(fopen_s(&image, image_path, "wb") == 0);
    for (int i = 0; i < SECTOR_COUNT; ++i) {
        memset(sector + MODE1_PAYLOAD_OFFSET, i, DISC_SECTOR_SIZE);
        assert(fwrite(sector, 1, sizeof(sector), image) == sizeof(sector));
    }
    assert(fclose(image) == 0);
    FILE *cue;
    assert(fopen_s(&cue, cue_path, "w") == 0);
    assert(fputs("FILE \"archive-test.bin\" BINARY\n"
                 "  TRACK 01 MODE1/2352\n"
                 "    INDEX 01 00:00:00\n",
                 cue) >= 0);
    assert(fclose(cue) == 0);
    assert(Psyz_CdSetDiskPath(cue_path) == 0);

    assert(afile_read_bytes(0, OLD_SECTOR * DISC_SECTOR_SIZE, OLD_SIZE, buffer, 1, 1) == NULL);
    assert(buffer[0] == OLD_SECTOR);
    assert(afile_read_bytes(0, NEW_SECTOR * DISC_SECTOR_SIZE, NEW_SIZE, buffer, 1, 1) == NULL);
    assert(afile_read_bytes(0, OLD_SECTOR * DISC_SECTOR_SIZE, OLD_SIZE, buffer, 1, 0) == NULL);
    u8 *loaded = afile_read_bytes(0, NEW_SECTOR * DISC_SECTOR_SIZE, NEW_SIZE, buffer, 1, 0);
    if (!loaded) {
        loaded = afile_read_bytes(0, NEW_SECTOR * DISC_SECTOR_SIZE, NEW_SIZE, buffer, 1, 0);
    }
    assert(loaded == buffer);
    assert(buffer[0] == NEW_SECTOR && buffer[NEW_SIZE - 1] == NEW_SECTOR + 1);

    assert(afile_read_bytes(0, OLD_SECTOR * DISC_SECTOR_SIZE, OLD_SIZE, buffer, 1, 1) == NULL);
    assert(afile_read_bytes(0, OLD_SECTOR * DISC_SECTOR_SIZE, OLD_SIZE, other_buffer, 1, 0) == NULL);
    assert(afile_read_bytes(0, OLD_SECTOR * DISC_SECTOR_SIZE, OLD_SIZE, other_buffer, 1, 0) ==
           other_buffer);
    assert(other_buffer[0] == OLD_SECTOR && other_buffer[OLD_SIZE - 1] == OLD_SECTOR);

    assert(Psyz_CdSetDiskPath(NULL) == 0);
    assert(_spawnl(_P_WAIT, argv[0], argv[0], "--short-read", (char *)NULL) == EXIT_FAILURE);
    assert(_spawnl(_P_WAIT, argv[0], argv[0], "--missing-archive", (char *)NULL) == EXIT_FAILURE);
    assert(remove(cue_path) == 0);
    assert(remove(image_path) == 0);
    return 0;
}
