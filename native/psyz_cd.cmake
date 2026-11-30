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

# The callback must see the new decoder state and track cursor together.
patch_psyz_cd([=[    if (open_track_at_cd_pos()) {
        return;
    }
    Psyz_AudioLock();
    xa_reset_stream();]=] [=[    Psyz_AudioLock();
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
if(NOT "src/psyz/libcd.c" IN_LIST psyz_sources)
    message(FATAL_ERROR "Could not replace the PsyZ CD source.")
endif()
set(cd_patched "${CMAKE_CURRENT_BINARY_DIR}/psyz-win-cd/libcd.c")
file(CONFIGURE OUTPUT "${cd_patched}"
    CONTENT "#line 1 \"psyz/src/psyz/libcd.c\"\n${cd_source}" @ONLY)
list(REMOVE_ITEM psyz_sources "src/psyz/libcd.c")
set_property(TARGET psyz PROPERTY SOURCES "${psyz_sources};${cd_patched}")
set_property(SOURCE "${cd_patched}" TARGET_DIRECTORY psyz APPEND PROPERTY
    INCLUDE_DIRECTORIES "${psyz_cd_dir}")
