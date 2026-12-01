#undef NDEBUG
#include <assert.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <libspu.h>
#include <psyz/audio.h>
#include <psyz/cd.h>
#include <psyz/spu.h>
#include "afile.h"
#include "cd_audio.h"
#include "farm_state.h"
#include "frame_buffers.h"
#include "main.h"
#include "overlay_regions.h"
#include "seq_player.h"

FarmState game_state;
FrameState frame_records[2];
FrameState *current_frame = &frame_records[0];
static _Alignas(OT_TYPE) u8 frame_region[FRAME_REGION_BYTES];
u8 *region_base = frame_region;

void cd_audio_stop(void) {}

static void write_xa_sector(FILE *image, unsigned char channel, unsigned char sample) {
    enum { RAW_SIZE = 2352, SUBHEADER = 16, USER_DATA = 24, XA_BLOCKS = 18, BLOCK_SIZE = 128 };
    unsigned char sector[RAW_SIZE] = {0};
    sector[15] = 2;
    sector[SUBHEADER] = 1;
    sector[SUBHEADER + 1] = channel;
    sector[SUBHEADER + 2] = 0xe4; /* last realtime Form 2 audio sector */
    sector[SUBHEADER + 3] = 1;    /* stereo, 37.8 kHz, 4-bit */
    memcpy(sector + SUBHEADER + 4, sector + SUBHEADER, 4);
    for (int block = 0; block < XA_BLOCKS; block++) {
        unsigned char *data = sector + USER_DATA + block * BLOCK_SIZE;
        memset(data + 16, sample, BLOCK_SIZE - 16);
    }
    assert(fwrite(sector, 1, sizeof(sector), image) == sizeof(sector));
}

static void check_xa_location(int sector) {
    unsigned char reply[8] = {0};
    CdlLOC position;
    CdIntToPos(sector, &position);
    assert(CdControlF(CdlGetlocP, NULL) == 1);
    assert(CdLastCom() == CdlGetlocP);
    assert(CdSync(1, reply) == CdlComplete);
    assert(reply[0] == 1 && reply[1] == 1 && reply[2] == 0 && reply[3] == 0);
    assert(reply[4] == position.sector);
    assert(reply[5] == position.minute && reply[6] == position.second && reply[7] == position.sector);
}

static void check_xa_mixer_handoff(CdlLOC *start) {
    enum { FRAMES = 32, MAX_VOLUME = 0x3fff };
    short samples[FRAMES * 2];
    SpuCommonAttr volume = {
        .mask = SPU_COMMON_MVOLL | SPU_COMMON_MVOLR | SPU_COMMON_CDVOLL | SPU_COMMON_CDVOLR |
                SPU_COMMON_CDMIX,
        .mvol = {MAX_VOLUME, MAX_VOLUME},
        .cd = {.volume = {MAX_VOLUME, MAX_VOLUME}, .mix = 1},
    };
    SpuSetCommonAttr(&volume);
    unsigned char filter[] = {1, 0};
    assert(CdControlB(CdlSetfilter, filter, NULL) == 1);
    assert(CdControl(CdlReadS, (unsigned char *)start, NULL) == 1);
    Psyz_SpuPullSamples(samples, FRAMES);
    const short first = samples[FRAMES * 2 - 1];
    assert(first > 0);

    filter[1] = 1;
    assert(CdControlB(CdlSetfilter, filter, NULL) == 1);
    assert(CdControl(CdlReadS, (unsigned char *)start, NULL) == 1);
    Psyz_SpuPullSamples(samples, FRAMES);
    assert(samples[FRAMES * 2 - 1] > 0 && samples[FRAMES * 2 - 1] < first);

    assert(CdStandby() == 1);
    Psyz_SpuPullSamples(samples, FRAMES);
    assert(samples[0] == 0 && samples[FRAMES * 2 - 1] == 0);
}

static unsigned seq_ticks;

static void count_seq_tick(void) {
    ++seq_ticks;
}

static void check_seq_sample_clock(void) {
    enum { TICK_FRAMES = PSYZ_SPU_SAMPLE_RATE / VANILLABTN_SEQ_TICK_HZ };
    short samples[TICK_FRAMES * 4];
    vanillabtn_spu_set_seq_tick(count_seq_tick);
    Psyz_SpuPullSamples(samples, TICK_FRAMES - 1);
    assert(seq_ticks == 0);
    Psyz_SpuPullSamples(samples, 1);
    assert(seq_ticks == 1);
    Psyz_SpuPullSamples(samples, TICK_FRAMES * 2);
    assert(seq_ticks == 3);
    vanillabtn_spu_set_seq_tick(NULL);
    Psyz_SpuPullSamples(samples, TICK_FRAMES);
    assert(seq_ticks == 3);
}

static void check_xa_handoff(int first_sector) {
    enum { FRAMES = 32, XA_SAMPLE_SCALE = 4096, TAIL_FRAMES = 4096 };
    short samples[TAIL_FRAMES * 2];
    CdlLOC start;
    unsigned char mode = CdlModeRT | CdlModeSF;
    unsigned char filter[] = {1, 0};
    assert(Psyz_AudioInit() == 0);
    Psyz_AudioPause();
    CdIntToPos(first_sector, &start);
    assert(CdControlB(CdlSetmode, &mode, NULL) == 1);
    assert(CdControlB(CdlSetfilter, filter, NULL) == 1);
    assert(CdControl(CdlReadS, (unsigned char *)&start, NULL) == 1);
    assert(Psyz_CdPullSamples(samples, FRAMES) == FRAMES);
    assert(samples[FRAMES * 2 - 1] == 3 * XA_SAMPLE_SCALE);
    check_xa_location(first_sector);

    assert(CdStandby() == 1);
    assert(Psyz_CdPullSamples(samples, FRAMES) == 0);

    filter[1] = 1;
    assert(CdControlB(CdlSetfilter, filter, NULL) == 1);
    assert(CdControl(CdlReadS, (unsigned char *)&start, NULL) == 1);
    assert(Psyz_CdPullSamples(samples, FRAMES) == FRAMES);
    assert(samples[FRAMES * 2 - 1] == XA_SAMPLE_SCALE);
    check_xa_location(first_sector + 1);
    unsigned char status[8];
    memset(status, 0xa5, sizeof(status));
    assert(CdControlB(CdlSetfilter, filter, status) == 1);
    assert(status[1] == 0xa5);
    const size_t tail = Psyz_CdPullSamples(samples, TAIL_FRAMES);
    assert(tail > FRAMES && tail < TAIL_FRAMES);
    assert(samples[(tail - FRAMES) * 2] == XA_SAMPLE_SCALE);
    assert(Psyz_CdPullSamples(samples, FRAMES) == 0);
    assert(CdStandby() == 1);
    check_xa_mixer_handoff(&start);
    check_seq_sample_clock();
    Psyz_AudioDestroy();
}

int main(int argc, char **argv) {
    enum { RAW_SECTOR_SIZE = 2352, MODE1_PAYLOAD_OFFSET = 16 };
    enum { OLD_SECTOR = 1, NEW_SECTOR = 4, FIRST_XA_SECTOR = 6, SECTOR_COUNT = 9 };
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
    for (int i = 0; i < FIRST_XA_SECTOR; ++i) {
        memset(sector + MODE1_PAYLOAD_OFFSET, i, DISC_SECTOR_SIZE);
        assert(fwrite(sector, 1, sizeof(sector), image) == sizeof(sector));
    }
    write_xa_sector(image, 0, 0x33);
    write_xa_sector(image, 1, 0x11);
    write_xa_sector(image, 1, 0x55);
    assert(fclose(image) == 0);
    FILE *cue;
    assert(fopen_s(&cue, cue_path, "w") == 0);
    assert(fputs("FILE \"archive-test.bin\" BINARY\n"
                 "  TRACK 01 MODE1/2352\n"
                 "    INDEX 01 00:00:00\n",
                 cue) >= 0);
    assert(fclose(cue) == 0);
    assert(Psyz_CdSetDiskPath(cue_path) == 0);

    ResetGraph(0);
    frame_buffers_layout();
    assert(current_frame->primSize == NATIVE_FRAME_PRIM_SIZE);
    POLY_F3 *triangle = ot_insert_prim(0, sizeof(*triangle));
    SetPolyF3(triangle);
    setRGB0(triangle, 0x12, 0x34, 0x56);
    buffer = STAGING_BUFFER;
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
    assert(nextPrim(&current_frame->ot[0]) == triangle);
    assert(triangle->r0 == 0x12 && triangle->g0 == 0x34 && triangle->b0 == 0x56);

    assert(afile_read_bytes(0, OLD_SECTOR * DISC_SECTOR_SIZE, OLD_SIZE, buffer, 1, 1) == NULL);
    assert(afile_read_bytes(0, OLD_SECTOR * DISC_SECTOR_SIZE, OLD_SIZE, other_buffer, 1, 0) == NULL);
    assert(afile_read_bytes(0, OLD_SECTOR * DISC_SECTOR_SIZE, OLD_SIZE, other_buffer, 1, 0) ==
           other_buffer);
    assert(other_buffer[0] == OLD_SECTOR && other_buffer[OLD_SIZE - 1] == OLD_SECTOR);

    check_xa_handoff(FIRST_XA_SECTOR);
    assert(Psyz_CdSetDiskPath(NULL) == 0);
    assert(_spawnl(_P_WAIT, argv[0], argv[0], "--short-read", (char *)NULL) == EXIT_FAILURE);
    assert(_spawnl(_P_WAIT, argv[0], argv[0], "--missing-archive", (char *)NULL) == EXIT_FAILURE);
    assert(remove(cue_path) == 0);
    assert(remove(image_path) == 0);
    return 0;
}
