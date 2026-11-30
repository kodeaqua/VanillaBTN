# Apply Windows disc fixes to the pinned PsyZ implementation.
set(psyz_cd_dir "${VANILLABTN_PSYZ_SOURCE_DIR}/psyz/src/psyz")
set(psyz_cd_source "${psyz_cd_dir}/libcd.c")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${psyz_cd_source}")
file(READ "${psyz_cd_source}" cd_source)

function(patch_psyz_cd expected replacement description)
    string(FIND "${cd_source}" "${expected}" first_match)
    string(FIND "${cd_source}" "${expected}" last_match REVERSE)
    if(first_match LESS 0 OR NOT first_match EQUAL last_match)
        message(FATAL_ERROR "Expected one PsyZ CD patch location for ${description}.")
    endif()
    string(REPLACE "${expected}" "${replacement}" patched "${cd_source}")
    set(cd_source "${patched}" PARENT_SCOPE)
endfunction()

# A synchronous CdRead succeeds only after copying every requested sector.
set(cd_short_read [=[        if (fseek(track_file, (sector + i) * SECTOR_SIZE, SEEK_SET) != 0) {
            break;
        }
        unsigned char sector_raw[SECTOR_SIZE];
        if (fread(sector_raw, 1, SECTOR_SIZE, track_file) != SECTOR_SIZE) {
            break;
        }]=])
set(cd_report_failure [=[        unsigned char sector_raw[SECTOR_SIZE];
        if (fseek(track_file, (sector + i) * SECTOR_SIZE, SEEK_SET) != 0 ||
            fread(sector_raw, 1, SECTOR_SIZE, track_file) != SECTOR_SIZE) {
            Psyz_AudioUnlock();
            return 0;
        }]=])
patch_psyz_cd("${cd_short_read}" "${cd_report_failure}" "the synchronous sector read")

# The game sends Standby when it stops XA playback.
patch_psyz_cd("    case CdlPause:\n        psyz_pause();"
    "    case CdlStandby:\n    case CdlPause:\n        psyz_pause();" "XA stop")
patch_psyz_cd([=[static void psyz_pause() {
    Psyz_AudioLock();]=] [=[static void psyz_pause() {
    Psyz_AudioLock();
    if (CD_mode & CdlModeRT) {
        vanillabtn_spu_drop_cd_samples();
    }]=] "XA pause clears the SPU CD buffer")
patch_psyz_cd([=[static void psyz_stop() {
    need_cdda_rewind = 1;
    Psyz_AudioLock();]=] [=[static void psyz_stop() {
    need_cdda_rewind = 1;
    Psyz_AudioLock();
    vanillabtn_spu_drop_cd_samples();]=] "CD stop clears the SPU CD buffer")

# The callback must see the new decoder state and track cursor together.
patch_psyz_cd([=[    if (open_track_at_cd_pos()) {
        return;
    }
    Psyz_AudioLock();
    xa_reset_stream();]=] [=[    Psyz_AudioLock();
    vanillabtn_spu_drop_cd_samples();
    if (open_track_at_cd_pos()) {
        is_playing = 0;
        xa.active = 0;
        Psyz_AudioUnlock();
        return;
    }
    xa_reset_stream();]=] "XA stream handoff")
patch_psyz_cd([=[        xa.filter_file = param[0];
        xa.filter_channel = param[1];]=] [=[        Psyz_AudioLock();
        xa.filter_file = param[0];
        xa.filter_channel = param[1];
        Psyz_AudioUnlock();]=] "XA filter update")

# Drain the selected stream at its EOF before looking at the next sector.
patch_psyz_cd("int stream_ended;   // filtered file/channel ran out, emit silence"
    "int stream_ended;   // reading, EOF pending, or resampler drained" "XA end state field")
patch_psyz_cd([=[static int xa_read_and_decode_sector(void) {]=] [=[
enum { XA_STREAM_READING, XA_STREAM_END, XA_STREAM_DRAINED };

static int xa_read_and_decode_sector(void) {
    enum { XA_SUBMODE_EOF = 0x80, XA_RESAMPLER_TAIL = 2 };]=] "XA end states")
patch_psyz_cd("while (!xa.stream_ended)" "while (xa.stream_ended == XA_STREAM_READING)"
    "XA sector scan limit")
patch_psyz_cd("            return 0; // EOF or short read"
    "            xa.stream_ended = XA_STREAM_END;\n            break;" "XA physical EOF")
patch_psyz_cd("                xa.stream_ended = 1;"
    "                xa.stream_ended = XA_STREAM_END;" "XA exhausted sector scan")
patch_psyz_cd([=[        xa.decoded_pos = 0;
        return 1;
    }
    memset(xa.decoded, 0, sizeof(xa.decoded));
    xa.decoded_count = XA_DECODED_MAX_FRAMES / 2;
    xa.decoded_pos = 0;
    return 1;]=] [=[        xa.decoded_pos = 0;
        if (submode & XA_SUBMODE_EOF) {
            xa.stream_ended = XA_STREAM_END;
        }
        return 1;
    }
    if (xa.stream_ended == XA_STREAM_DRAINED || xa.decoded_count == 0) {
        return 0;
    }
    /* Feed the Hermite lookahead once so the final samples can play out. */
    xa.stream_ended = XA_STREAM_DRAINED;
    xa.decoded_count = XA_RESAMPLER_TAIL;
    xa.decoded_pos = 0;
    memset(xa.decoded, 0, XA_RESAMPLER_TAIL * 2 * sizeof(*xa.decoded));
    return 1;]=] "XA final sector and resampler tail")

# Give CdLastCom and CdSync the response for this command, including short status replies.
patch_psyz_cd([=[    CD_sync(0, 0);
    switch (com) {]=] [=[    CD_sync(0, 0);
    CD_com = com;
    const u_char status = (u_char)CD_status;
    cache_last_result(&status, sizeof(status), CdlComplete);
    switch (com) {]=] "CD command completion")

# GetlocP returns track-relative and absolute MSF in BCD.
patch_psyz_cd([=[    case CdlGetlocP:
        LOG_ONCE("com %s not implemented", CD_comstr[com]);
        break;]=] [=[    case CdlGetlocP: {
        Psyz_AudioLock();
        const int current = xa.active ? xa.cur_abs_sector : CdPosToInt(&CD_pos);
        Psyz_AudioUnlock();
        const int sector = current < 0 ? 0 : current;
        const TrackEntry *track = find_track_for_sector(sector);
        if (shell_is_open || !track) {
            const u_char error[] = {(u_char)(CD_status | CdlStatError), 0x80};
            if (result) {
                memcpy(result, error, sizeof(error));
            }
            cache_last_result(error, sizeof(error), CdlDiskError);
            return -1;
        }
        enum { LEAD_IN_SECTORS = 150 };
        CdlLOC relative, absolute;
        CdIntToPos(sector - track->abs_sector - LEAD_IN_SECTORS, &relative);
        CdIntToPos(sector, &absolute);
        const u_char location[] = {itob(track->track_num), 1,
                                  relative.minute, relative.second, relative.sector,
                                  absolute.minute, absolute.second, absolute.sector};
        if (result) {
            memcpy(result, location, sizeof(location));
        }
        cache_last_result(location, sizeof(location), CdlComplete);
        break;
    }]=] "XA physical position")

get_target_property(psyz_sources psyz SOURCES)
if(NOT "src/psyz/libcd.c" IN_LIST psyz_sources OR NOT "src/psyz/psyz_spu.c" IN_LIST psyz_sources)
    message(FATAL_ERROR "Could not replace the PsyZ CD and SPU sources.")
endif()
set(cd_patched "${CMAKE_CURRENT_BINARY_DIR}/psyz-win-cd/libcd.c")
file(CONFIGURE OUTPUT "${cd_patched}"
    CONTENT "void vanillabtn_spu_drop_cd_samples(void);\n#line 1 \"psyz/src/psyz/libcd.c\"\n${cd_source}" @ONLY)
set(spu_patched "${CMAKE_CURRENT_BINARY_DIR}/psyz-win-cd/psyz_spu.c")
file(CONFIGURE OUTPUT "${spu_patched}" CONTENT [=[
#define Psyz_SpuPullSamples psyz_spu_mix_samples
#define Psyz_SpuRead psyz_spu_read
#define Psyz_SpuWrite psyz_spu_write
#include "@psyz_cd_dir@/psyz_spu.c"
#undef Psyz_SpuPullSamples
#undef Psyz_SpuRead
#undef Psyz_SpuWrite
#include <psyz/audio.h>
#include "seq_player.h"

enum { SAMPLES_PER_SEQ_TICK = PSYZ_SPU_SAMPLE_RATE / VANILLABTN_SEQ_TICK_HZ };
_Static_assert(PSYZ_SPU_SAMPLE_RATE % VANILLABTN_SEQ_TICK_HZ == 0, "whole SPU samples per SEQ tick");
static int samples_to_seq_tick;
static void (*seq_tick)(void);

void vanillabtn_spu_set_seq_tick(void (*tick)(void)) {
    Psyz_AudioLock();
    seq_tick = tick;
    samples_to_seq_tick = SAMPLES_PER_SEQ_TICK;
    Psyz_AudioUnlock();
}

void Psyz_SpuPullSamples(short *out, int frames) {
    Psyz_AudioLock();
    while (seq_tick && frames >= samples_to_seq_tick) {
        int batch = samples_to_seq_tick;
        psyz_spu_mix_samples(out, batch);
        out += batch * N_CHANNELS;
        frames -= batch;
        samples_to_seq_tick = SAMPLES_PER_SEQ_TICK;
        seq_tick();
    }
    psyz_spu_mix_samples(out, frames);
    if (seq_tick) {
        samples_to_seq_tick -= frames;
    }
    Psyz_AudioUnlock();
}

unsigned short Psyz_SpuRead(unsigned int offset) {
    Psyz_AudioLock();
    unsigned short value = psyz_spu_read(offset);
    Psyz_AudioUnlock();
    return value;
}

void Psyz_SpuWrite(unsigned int offset, unsigned short value) {
    Psyz_AudioLock();
    psyz_spu_write(offset, value);
    Psyz_AudioUnlock();
}

/* The CD commands already hold the audio lock. */
void vanillabtn_spu_drop_cd_samples(void) {
    spu.cd_ring_read = 0;
    spu.cd_ring_count = 0;
}
]=] @ONLY)
list(REMOVE_ITEM psyz_sources "src/psyz/libcd.c" "src/psyz/psyz_spu.c")
set_property(TARGET psyz PROPERTY SOURCES "${psyz_sources};${cd_patched};${spu_patched}")
set_property(SOURCE "${cd_patched}" TARGET_DIRECTORY psyz APPEND PROPERTY
    INCLUDE_DIRECTORIES "${psyz_cd_dir}")
set_property(SOURCE "${spu_patched}" TARGET_DIRECTORY psyz APPEND PROPERTY
    INCLUDE_DIRECTORIES "${CMAKE_CURRENT_LIST_DIR}")
