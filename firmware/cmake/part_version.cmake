# The version of one MeshTrail image, from versions.json at the top of the
# repository. That file is the only place the numbers are set.
#
#   release (generation 1 or more, clean checkout)   1.0.0
#   any other build                                  1.0.0-dev-6f8c8704
#   with changes that are not committed              1.0.0-dev-6f8c8704-dirty
#
# Only letters, digits, '.' and '-': the board screen has no '+'. At most 31
# characters fit the ESP-IDF app description.

# role: firmware (the phone's board), gateway or repeater. force_dev: never a release.
function(opentrail_part_version root role board generation force_dev out)
    set(file "${root}/versions.json")
    file(READ "${file}" text)
    string(JSON number ERROR_VARIABLE missing GET "${text}" "${role}" "${board}")
    if(missing)
        message(FATAL_ERROR "versions.json has no ${role} version for ${board}: ${missing}")
    endif()
    set(part "(0|[1-9][0-9]*)")
    if(NOT number MATCHES "^${part}\\.${part}\\.${part}$")
        message(FATAL_ERROR "versions.json: ${role} ${board} must be like 1.0.0, not '${number}'")
    endif()

    find_program(OPENTRAIL_GIT git)
    set(commit "")
    set(changes "")
    set(failed 1)
    if(OPENTRAIL_GIT)
        execute_process(COMMAND "${OPENTRAIL_GIT}" -C "${root}" rev-parse HEAD
            RESULT_VARIABLE failed OUTPUT_VARIABLE commit ERROR_QUIET OUTPUT_STRIP_TRAILING_WHITESPACE)
    endif()
    if(failed EQUAL 0 AND commit MATCHES "^[0-9a-f]+$")
        string(SUBSTRING "${commit}" 0 8 commit)
        execute_process(COMMAND "${OPENTRAIL_GIT}" -C "${root}" status --porcelain --untracked-files=no
            RESULT_VARIABLE failed OUTPUT_VARIABLE changes ERROR_QUIET OUTPUT_STRIP_TRAILING_WHITESPACE)
        if(NOT failed EQUAL 0 OR NOT changes STREQUAL "")
            string(APPEND commit "-dirty")
        endif()
    else()
        set(commit "unknown")
    endif()

    if(generation GREATER 0 AND NOT force_dev AND commit MATCHES "^[0-9a-f]+$")
        set(version "${number}")
    else()
        set(version "${number}-dev-${commit}")
    endif()
    string(LENGTH "${version}" length)
    if(length GREATER 31)
        message(FATAL_ERROR "The version '${version}' is longer than 31 characters")
    endif()

    # A new commit or a new number configures an existing build folder again.
    if(NOT CMAKE_SCRIPT_MODE_FILE)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${file}")
        if(OPENTRAIL_GIT)
            execute_process(COMMAND "${OPENTRAIL_GIT}" -C "${root}" rev-parse --git-path logs/HEAD
                OUTPUT_VARIABLE log ERROR_QUIET OUTPUT_STRIP_TRAILING_WHITESPACE)
            get_filename_component(log "${log}" ABSOLUTE BASE_DIR "${root}")
            if(EXISTS "${log}" AND NOT IS_DIRECTORY "${log}")
                set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${log}")
            endif()
        endif()
    endif()
    set(${out} "${version}" PARENT_SCOPE)
endfunction()
