# This file is part of MZGram,
# a fork of Telegram Desktop.
#
# For license and copyright information please follow this link:
# https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
#
# Headless unit tests for MZGram's own logic that has no session/history/
# network dependency: the Zalgo filter, the English and Ukrainian string
# table, the protected content switch, the archive rules and the records
# another launch passes to the running app. Deliberately not a
# GUI app like test_text below it: no QApplication, prints PASS/FAIL lines
# and exits non-zero on the first failure, so it can be run in CI with
# nothing more than the built binary.
#
# Built only with -D DESKTOP_APP_TEST_APPS=ON, same as test_text.

add_executable(mzgram_tests)
init_target(mzgram_tests "(tests)")

target_include_directories(mzgram_tests PRIVATE ${src_loc})

nice_target_sources(mzgram_tests ${src_loc}
PRIVATE
    mzgram/mzgram_ai_rules.cpp
    mzgram/mzgram_ai_rules.h
    mzgram/mzgram_archive_rules.cpp
    mzgram/mzgram_archive_rules.h
    mzgram/mzgram_archive_wipe.cpp
    mzgram/mzgram_archive_wipe.h
    mzgram/mzgram_branding_rules.cpp
    mzgram/mzgram_branding_rules.h
    mzgram/mzgram_ipc_rules.cpp
    mzgram/mzgram_ipc_rules.h
    mzgram/mzgram_lang.h
    mzgram/mzgram_lang_table.cpp
    mzgram/mzgram_lang_translations.cpp
    mzgram/mzgram_local_pins_rules.cpp
    mzgram/mzgram_local_pins_rules.h
    mzgram/mzgram_material_rules.cpp
    mzgram/mzgram_material_rules.h
    mzgram/mzgram_player_ffmpeg.cpp
    mzgram/mzgram_player_ffmpeg.h
    mzgram/mzgram_player_library_rules.cpp
    mzgram/mzgram_player_library_rules.h
    mzgram/mzgram_player_lyrics.cpp
    mzgram/mzgram_player_lyrics.h
    mzgram/mzgram_player_queue_rules.cpp
    mzgram/mzgram_player_queue_rules.h
    mzgram/mzgram_player_rules.cpp
    mzgram/mzgram_player_rules.h
    mzgram/mzgram_player_scheme.cpp
    mzgram/mzgram_player_scheme.h
    mzgram/mzgram_player_search_rules.cpp
    mzgram/mzgram_player_search_rules.h
    mzgram/mzgram_player_stats_rules.cpp
    mzgram/mzgram_player_stats_rules.h
    mzgram/mzgram_player_tags.cpp
    mzgram/mzgram_player_tags.h
    mzgram/mzgram_player_upscale.cpp
    mzgram/mzgram_player_upscale.h
    mzgram/mzgram_player_youtube_rules.cpp
    mzgram/mzgram_player_youtube_rules.h
    mzgram/mzgram_presence_rules.cpp
    mzgram/mzgram_peer_id.cpp
    mzgram/mzgram_peer_id.h
    mzgram/mzgram_presence_rules.h
    mzgram/mzgram_protected_content.cpp
    mzgram/mzgram_protected_content.h
    mzgram/mzgram_text_filters.cpp
    mzgram/mzgram_text_filters.h
    mzgram/mzgram_self_update_rules.cpp
    mzgram/mzgram_self_update_rules.h
    mzgram/mzgram_settings_rows.cpp
    mzgram/mzgram_settings_rows.h
    mzgram/mzgram_unblock.cpp
    mzgram/mzgram_unblock.h
    mzgram/mzgram_update_install.h
    mzgram/mzgram_update_rules.cpp
    mzgram/mzgram_update_rules.h
    mzgram/mzgram_url_scheme.cpp
    mzgram/mzgram_url_scheme.h
    mzgram/tests/mzgram_tests_main.cpp
)

# The string table test checks every key the sources use.
target_compile_definitions(mzgram_tests
PRIVATE
    MZGRAM_SOURCE_DIR="${src_loc}"
)

target_link_libraries(mzgram_tests
PRIVATE
    desktop-app::lib_base
    desktop-app::external_qt_static_plugins
    desktop-app::external_qt
    desktop-app::external_ffmpeg
)

set_target_properties(mzgram_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

add_dependencies(Telegram mzgram_tests)
