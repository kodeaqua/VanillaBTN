# A synchronous CdRead succeeds only after copying every requested sector.
set(psyz_cd_dir "${VANILLABTN_PSYZ_SOURCE_DIR}/psyz/src/psyz")
set(psyz_cd_source "${psyz_cd_dir}/libcd.c")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${psyz_cd_source}")
file(READ "${psyz_cd_source}" cd_source)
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
string(FIND "${cd_source}" "${cd_short_read}" first_match)
string(FIND "${cd_source}" "${cd_short_read}" last_match REVERSE)
get_target_property(psyz_sources psyz SOURCES)
if(first_match LESS 0 OR NOT first_match EQUAL last_match OR
   NOT "src/psyz/libcd.c" IN_LIST psyz_sources)
    message(FATAL_ERROR "Could not patch the PsyZ sector read.")
endif()
string(REPLACE "${cd_short_read}" "${cd_report_failure}" cd_source "${cd_source}")
set(cd_patched "${CMAKE_CURRENT_BINARY_DIR}/psyz-win-cd/libcd.c")
file(CONFIGURE OUTPUT "${cd_patched}"
    CONTENT "#line 1 \"psyz/src/psyz/libcd.c\"\n${cd_source}" @ONLY)
list(REMOVE_ITEM psyz_sources "src/psyz/libcd.c")
set_property(TARGET psyz PROPERTY SOURCES "${psyz_sources};${cd_patched}")
set_property(SOURCE "${cd_patched}" TARGET_DIRECTORY psyz APPEND PROPERTY
    INCLUDE_DIRECTORIES "${psyz_cd_dir}")
