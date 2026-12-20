add_library(sintra_test_config INTERFACE)
target_compile_definitions(sintra_test_config INTERFACE
    "SINTRA_DEBUG_PAUSE_ON_EXIT=(::std::getenv(\"SINTRA_DEBUG_PAUSE_ON_EXIT\") && ::std::getenv(\"SINTRA_DEBUG_PAUSE_ON_EXIT\")[0] != '0')"
    "SINTRA_PRESERVE_SCRATCH=(::std::getenv(\"SINTRA_PRESERVE_SCRATCH\") && ::std::getenv(\"SINTRA_PRESERVE_SCRATCH\")[0] != '0')"
    "SINTRA_TEST_ROOT=::std::getenv(\"SINTRA_TEST_ROOT\")"
    "SINTRA_ENABLE_TEST_HOOKS=1"
)

if(MSVC)
    target_compile_options(sintra_test_config INTERFACE
        /FS
        /bigobj
        $<$<CONFIG:Debug>:/UNDEBUG>
        $<$<AND:$<CONFIG:Release>,$<BOOL:${SINTRA_RELEASE_WITH_DEBUG_SYMBOLS}>>:/Z7>
        $<$<CONFIG:Release>:/DNDEBUG>
    )
    target_link_options(sintra_test_config INTERFACE
        $<$<CONFIG:Debug>:/DEBUG:FULL>
        $<$<AND:$<CONFIG:Release>,$<BOOL:${SINTRA_RELEASE_WITH_DEBUG_SYMBOLS}>>:/DEBUG:FULL>
    )
else()
    target_compile_options(sintra_test_config INTERFACE
        $<$<CONFIG:Debug>:-O0>
        $<$<CONFIG:Debug>:-UNDEBUG>
        $<$<AND:$<CONFIG:Release>,$<BOOL:${SINTRA_RELEASE_WITH_DEBUG_SYMBOLS}>>:-g>
        $<$<CONFIG:Release>:-DNDEBUG>
    )
endif()

if(MINGW)
    target_compile_options(sintra_test_config INTERFACE -Wa,-mbig-obj)
endif()

if(SINTRA_ENABLE_COVERAGE AND NOT MSVC)
    target_compile_options(sintra_test_config INTERFACE $<$<CONFIG:Debug>:--coverage>)
    target_link_options(sintra_test_config INTERFACE $<$<CONFIG:Debug>:--coverage>)
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "Clang" AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(sintra_test_config INTERFACE atomic)
endif()

target_link_libraries(sintra_test_core PRIVATE sintra_test_config)

add_library(sintra_for_tests INTERFACE)
target_link_libraries(sintra_for_tests INTERFACE
    sintra_test_core
    sintra_test_config
)

file(GLOB TEST_FILES CONFIGURE_DEPENDS "*.cpp")
if(NOT TEST_FILES)
    message(WARNING "No tests found")
    return()
endif()

list(SORT TEST_FILES)

if(SINTRA_BUILD_ACTIVE_TESTS_ONLY)
    set(SINTRA_ACTIVE_TESTS_FILE "${CMAKE_CURRENT_SOURCE_DIR}/active_tests.txt")
    if(NOT EXISTS "${SINTRA_ACTIVE_TESTS_FILE}")
        message(FATAL_ERROR "SINTRA_BUILD_ACTIVE_TESTS_ONLY is ON but active_tests.txt was not found")
    endif()

    file(STRINGS "${SINTRA_ACTIVE_TESTS_FILE}" SINTRA_ACTIVE_TEST_LINES)
    set(SINTRA_ACTIVE_TEST_NAMES)
    foreach(SINTRA_ACTIVE_TEST_LINE IN LISTS SINTRA_ACTIVE_TEST_LINES)
        string(REGEX REPLACE "#.*$" "" SINTRA_ACTIVE_TEST_LINE "${SINTRA_ACTIVE_TEST_LINE}")
        string(STRIP "${SINTRA_ACTIVE_TEST_LINE}" SINTRA_ACTIVE_TEST_LINE)
        if(SINTRA_ACTIVE_TEST_LINE STREQUAL "")
            continue()
        endif()

        string(REGEX MATCH "^[^ \t]+" SINTRA_ACTIVE_TEST_NAME "${SINTRA_ACTIVE_TEST_LINE}")
        if(SINTRA_ACTIVE_TEST_NAME MATCHES "^manual/")
            continue()
        endif()

        string(REGEX REPLACE "^sintra_" "" SINTRA_ACTIVE_TEST_NAME "${SINTRA_ACTIVE_TEST_NAME}")
        string(REGEX REPLACE ":.*$" "" SINTRA_ACTIVE_TEST_NAME "${SINTRA_ACTIVE_TEST_NAME}")
        list(APPEND SINTRA_ACTIVE_TEST_NAMES "${SINTRA_ACTIVE_TEST_NAME}")
    endforeach()
    list(REMOVE_DUPLICATES SINTRA_ACTIVE_TEST_NAMES)

    set(SINTRA_FILTERED_TEST_FILES)
    set(SINTRA_MISSING_ACTIVE_TESTS ${SINTRA_ACTIVE_TEST_NAMES})
    foreach(FULL_TEST_PATH IN LISTS TEST_FILES)
        get_filename_component(TEST_NAME "${FULL_TEST_PATH}" NAME_WE)
        if(TEST_NAME IN_LIST SINTRA_ACTIVE_TEST_NAMES)
            list(APPEND SINTRA_FILTERED_TEST_FILES "${FULL_TEST_PATH}")
            list(REMOVE_ITEM SINTRA_MISSING_ACTIVE_TESTS "${TEST_NAME}")
        endif()
    endforeach()

    if(SINTRA_MISSING_ACTIVE_TESTS)
        message(FATAL_ERROR "active_tests.txt lists tests without matching .cpp files: ${SINTRA_MISSING_ACTIVE_TESTS}")
    endif()

    set(TEST_FILES ${SINTRA_FILTERED_TEST_FILES})
endif()

list(LENGTH TEST_FILES TEST_COUNT)
if(SINTRA_BUILD_ACTIVE_TESTS_ONLY)
    message(STATUS "Building ${TEST_COUNT} active tests for CMake configurations")
else()
    message(STATUS "Building ${TEST_COUNT} tests for CMake configurations")
endif()

foreach(FULL_TEST_PATH IN LISTS TEST_FILES)
    get_filename_component(TEST_FILE "${FULL_TEST_PATH}" NAME)
    get_filename_component(TEST_NAME "${FULL_TEST_PATH}" NAME_WE)
    set(TARGET_NAME sintra_${TEST_NAME})

    add_executable(${TARGET_NAME} ${TEST_FILE})
    if(TEST_NAME STREQUAL "lifecycle_header_only_test" OR
       TEST_NAME STREQUAL "fixed_rpc_registration_header_only_test" OR
       TEST_NAME STREQUAL "receive_owned_header_only_test" OR
       TEST_NAME STREQUAL "spinlock_guard_test" OR
       TEST_NAME STREQUAL "spinlocked_caller_site_test" OR
       TEST_NAME STREQUAL "spinlocked_caller_site_no_source_location_test" OR
       TEST_NAME STREQUAL "lifeline_ownership_test" OR
       TEST_NAME STREQUAL "copying_mark_no_eviction_test")
        target_link_libraries(${TARGET_NAME} PRIVATE sintra sintra_test_config)
    else()
        target_link_libraries(${TARGET_NAME} PRIVATE sintra_for_tests)
    endif()
    if(TEST_NAME STREQUAL "process_instance_cache_test" AND
       CMAKE_SYSTEM_NAME MATCHES "^(Linux|FreeBSD)$")
        target_compile_definitions(${TARGET_NAME} PRIVATE SINTRA_TEST_WRAP_GETPID=1)
        target_link_options(${TARGET_NAME} PRIVATE "LINKER:--wrap=getpid")
        if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
            target_compile_definitions(${TARGET_NAME} PRIVATE SINTRA_TEST_WRAP_MADVISE=1)
            target_link_options(${TARGET_NAME} PRIVATE "LINKER:--wrap=madvise")
        endif()
    endif()
    if(TEST_NAME STREQUAL "spinlock_guard_test")
        # A second copy of the header implementation, as in a separate DLL.
        add_library(spinlock_guard_peer SHARED support/spinlock_guard_peer.cpp)
        target_link_libraries(spinlock_guard_peer PRIVATE sintra sintra_test_config)
        set_target_properties(spinlock_guard_peer PROPERTIES
            CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN YES)
        target_link_libraries(${TARGET_NAME} PRIVATE spinlock_guard_peer)
        # CI tests the build tree after downloading it as an artifact.
        set_target_properties(${TARGET_NAME} PROPERTIES BUILD_RPATH_USE_ORIGIN YES)
        if(APPLE)
            set_target_properties(${TARGET_NAME} PROPERTIES BUILD_RPATH "@loader_path")
        endif()
    endif()
    if(MINGW AND TEST_NAME STREQUAL "lifecycle_reaper_exit_admission_test")
        target_link_libraries(${TARGET_NAME} PRIVATE dbghelp)
    endif()
    if(TEST_NAME STREQUAL "copying_mark_no_eviction_test")
        target_compile_definitions(${TARGET_NAME} PRIVATE SINTRA_ENABLE_SLOW_READER_EVICTION=0)
    endif()
    if(TEST_NAME STREQUAL "lifecycle_header_only_test" OR
       TEST_NAME STREQUAL "lifecycle_compiled_test")
        target_sources(${TARGET_NAME} PRIVATE support/lifecycle_state_peer.cpp)
    endif()
    if(TEST_NAME STREQUAL "fixed_rpc_registration_test" OR
       TEST_NAME STREQUAL "fixed_rpc_registration_header_only_test")
        target_sources(${TARGET_NAME} PRIVATE support/fixed_rpc_registration_peer.cpp)
    endif()

    if(APPLE)
        if(NOT DEFINED SINTRA_DSYMUTIL_EXECUTABLE)
            find_program(SINTRA_DSYMUTIL_EXECUTABLE dsymutil)
            if(NOT SINTRA_DSYMUTIL_EXECUTABLE)
                message(FATAL_ERROR "dsymutil is required to generate debug symbols on macOS")
            endif()
        endif()

        add_custom_command(TARGET ${TARGET_NAME}
            POST_BUILD
            COMMAND "${SINTRA_DSYMUTIL_EXECUTABLE}" "$<TARGET_FILE:${TARGET_NAME}>"
            COMMENT "Generating dSYM for $<TARGET_FILE_NAME:${TARGET_NAME}>"
            VERBATIM
        )
        if(TEST_NAME STREQUAL "managed_child_native_peer_contract_test" OR
           TEST_NAME STREQUAL "darwin_executable_auth_contract_test")
            add_custom_command(TARGET ${TARGET_NAME}
                POST_BUILD
                COMMAND /usr/bin/codesign --force --sign - "$<TARGET_FILE:${TARGET_NAME}>"
                COMMENT "Signing native executable authentication fixture"
                VERBATIM
            )
        endif()
    endif()
endforeach()

if(SINTRA_BUILD_MANUAL_TESTS)
    add_subdirectory(manual)
endif()
