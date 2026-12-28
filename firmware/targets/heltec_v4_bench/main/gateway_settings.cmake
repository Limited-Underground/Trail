# Gateway build (D-374, D-385): the build's Wi-Fi network and Trail-Server
# address, read from a local settings file outside the checkout and written to
# a generated header in the build folder. The file is never committed; the
# build refuses one inside the checkout.
#
# The file has one setting per line, `key=value`; `#` starts a comment line:
#   wifi_ssid=<network name, 1 to 32 bytes>
#   wifi_password=<8 to 63 bytes, or empty for an open network>
#   server_host=<host name or IPv4 address of the Trail-Server>
#   server_port=<optional, default 80, or 8443 with server_cert>
#   name=<optional gateway name shown by the server, 1 to 32 bytes>
#   region=us915   (optional, ThinkNode G3 only: stored at a start that finds no
#                   region; without the line the G3 never transmits. A Heltec
#                   gets its region from its paired phone and ignores the line.)
# The secure link (D-465), both lines or neither:
#   server_cert=<PEM file with the server's certificate, and optionally its next
#                one; with forward slashes; a relative path starts at the folder
#                of the settings file>
#   gateway_key=<this gateway's key, 64 hex characters>
# No message says the key or the certificate's path.
# The one or two certificates of a PEM file as the inside of a C string, one
# line, and how many there are. Anything else in the file refuses the build, a
# private key first of all, also one that is labelled as a certificate.
function(opentrail_gateway_certificates file text_out count_out)
    file(READ "${file}" content)
    if(content MATCHES "PRIVATE KEY")
        message(FATAL_ERROR "Gateway settings: the server_cert file holds a private key. It belongs on the server only")
    endif()
    string(REPLACE "\r\n" "\n" content "${content}")
    if(NOT content MATCHES "^[A-Za-z0-9+/=\n -]+$")
        message(FATAL_ERROR "Gateway settings: the server_cert file must hold PEM certificates and nothing else")
    endif()
    set(begin "-----BEGIN CERTIFICATE-----")
    set(end "-----END CERTIFICATE-----")
    set(text "")
    set(count 0)
    string(STRIP "${content}" content)
    while(NOT content STREQUAL "")
        # A certificate starts as two nested DER sequences; no key does.
        if(NOT content MATCHES "^${begin}\n(MII[A-Za-z0-9+/][A-Za-z0-9+/][DTjz]C[BC][A-Za-z0-9+/=\n]+)\n${end}")
            message(FATAL_ERROR "Gateway settings: the server_cert file must hold PEM certificates and nothing else")
        endif()
        set(body "${CMAKE_MATCH_1}")
        string(LENGTH "${CMAKE_MATCH_0}" used)
        string(SUBSTRING "${content}" ${used} -1 content)
        string(STRIP "${content}" content)
        string(REPLACE "\n" "\\n" body "${body}")
        string(APPEND text "${begin}\\n${body}\\n${end}\\n")
        math(EXPR count "${count} + 1")
    endwhile()
    if(count LESS 1 OR count GREATER 2)
        message(FATAL_ERROR "Gateway settings: the server_cert file must hold one or two certificates")
    endif()
    set(${text_out} "${text}" PARENT_SCOPE)
    set(${count_out} "${count}" PARENT_SCOPE)
endfunction()

function(opentrail_gateway_settings_header settings_file checkout_root output board)
    if(NOT settings_file)
        message(FATAL_ERROR "The gateway build needs -DOPENTRAIL_GATEWAY_SETTINGS=<file outside the checkout>")
    endif()
    get_filename_component(settings_real "${settings_file}" REALPATH)
    get_filename_component(checkout_real "${checkout_root}" REALPATH)
    if(NOT EXISTS "${settings_real}")
        message(FATAL_ERROR "Gateway settings file not found: ${settings_file}")
    endif()
    string(TOLOWER "${settings_real}" settings_lower)
    string(TOLOWER "${checkout_real}/" checkout_lower)
    string(FIND "${settings_lower}" "${checkout_lower}" inside)
    if(inside EQUAL 0)
        message(FATAL_ERROR "The gateway settings file must be outside the checkout (it holds the Wi-Fi password)")
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${settings_real}")
    set(wifi_ssid "")
    set(wifi_password "")
    set(server_host "")
    set(server_port "")
    set(server_cert "")
    set(gateway_key "")
    set(server_cert_given OFF)
    set(gateway_key_given OFF)
    set(name "MeshTrail gateway")
    set(region_id 0)
    file(STRINGS "${settings_real}" lines)
    foreach(line IN LISTS lines)
        string(STRIP "${line}" line)
        if(line STREQUAL "" OR line MATCHES "^#")
            continue()
        endif()
        if(NOT line MATCHES "^([a-z_]+)=(.*)$")
            message(FATAL_ERROR "Gateway settings: not key=value")
        endif()
        set(key "${CMAKE_MATCH_1}")
        set(value "${CMAKE_MATCH_2}")
        if(NOT key MATCHES "^(wifi_ssid|wifi_password|server_host|server_port|name|region|server_cert|gateway_key)$")
            message(FATAL_ERROR "Gateway settings: unknown key ${key}")
        endif()
        # Printable ASCII without quote or backslash, so it goes into C as is.
        if(value MATCHES "[\"\\\\]" OR NOT value MATCHES "^[ -~]*$")
            message(FATAL_ERROR "Gateway settings: ${key} holds a quote, backslash or non-ASCII byte")
        endif()
        if(key STREQUAL "region")
            if(NOT value STREQUAL "us915")
                message(FATAL_ERROR "Gateway settings: region must be us915, or leave the line out")
            endif()
            set(region_id 1)  # US915 in the region catalog
            continue()
        endif()
        set(${key} "${value}")
        set(${key}_given ON)
    endforeach()
    set(secure 0)
    set(certificate_text "")
    set(certificates 0)
    if(NOT server_cert_given STREQUAL gateway_key_given)
        message(FATAL_ERROR "Gateway settings: server_cert and gateway_key go together; one of them is missing")
    endif()
    if(server_cert_given)
        set(secure 1)
        string(TOLOWER "${gateway_key}" gateway_key)
        string(LENGTH "${gateway_key}" key_characters)
        if(NOT key_characters EQUAL 64 OR NOT gateway_key MATCHES "^[0-9a-f]+$")
            message(FATAL_ERROR "Gateway settings: gateway_key must be 64 hex characters")
        endif()
        if(gateway_key STREQUAL "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f")
            message(FATAL_ERROR "Gateway settings: gateway_key is the public example key; use the one the server gave")
        endif()
        get_filename_component(settings_folder "${settings_real}" DIRECTORY)
        get_filename_component(certificate_file "${server_cert}" ABSOLUTE BASE_DIR "${settings_folder}")
        if(server_cert STREQUAL "" OR NOT EXISTS "${certificate_file}" OR IS_DIRECTORY "${certificate_file}")
            message(FATAL_ERROR "Gateway settings: the server_cert file was not found")
        endif()
        if(server_port STREQUAL "80")
            message(WARNING "Gateway settings: server_port=80 is the server's plain port; the secure link needs its TLS port")
        endif()
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${certificate_file}")
        opentrail_gateway_certificates("${certificate_file}" certificate_text certificates)
    endif()
    if(server_port STREQUAL "")
        set(server_port "80")
        if(secure)
            set(server_port "8443")
        endif()
    endif()
    string(LENGTH "${wifi_ssid}" ssid_bytes)
    string(LENGTH "${wifi_password}" password_bytes)
    string(LENGTH "${name}" name_bytes)
    if(ssid_bytes LESS 1 OR ssid_bytes GREATER 32)
        message(FATAL_ERROR "Gateway settings: wifi_ssid must be 1 to 32 bytes")
    endif()
    if(NOT password_bytes EQUAL 0 AND (password_bytes LESS 8 OR password_bytes GREATER 63))
        message(FATAL_ERROR "Gateway settings: wifi_password must be empty or 8 to 63 bytes")
    endif()
    if(NOT server_host MATCHES "^[A-Za-z0-9.-]+$")
        message(FATAL_ERROR "Gateway settings: server_host must be a host name or IPv4 address")
    endif()
    if(NOT server_port MATCHES "^[1-9][0-9]?[0-9]?[0-9]?[0-9]?$" OR server_port GREATER 65535)
        message(FATAL_ERROR "Gateway settings: server_port must be 1 to 65535")
    endif()
    if(name_bytes LESS 1 OR name_bytes GREATER 32)
        message(FATAL_ERROR "Gateway settings: name must be 1 to 32 bytes")
    endif()
    if(board STREQUAL "thinknode_g3")
        if(region_id EQUAL 0)
            message(STATUS "Gateway build: no region line, so this board will not transmit")
        endif()
    elseif(NOT region_id EQUAL 0)
        message(STATUS "Gateway build: the region line is for the ThinkNode G3 only; ignored")
        set(region_id 0)
    endif()
    file(CONFIGURE OUTPUT "${output}" CONTENT "#pragma once
// Generated from the gateway settings file outside the checkout. Never commit.
#define OPENTRAIL_GATEWAY_WIFI_SSID \"${wifi_ssid}\"
#define OPENTRAIL_GATEWAY_WIFI_PASSWORD \"${wifi_password}\"
#define OPENTRAIL_GATEWAY_SERVER_HOST \"${server_host}\"
#define OPENTRAIL_GATEWAY_SERVER_PORT ${server_port}
#define OPENTRAIL_GATEWAY_NAME \"${name}\"
#define OPENTRAIL_GATEWAY_REGION_ID ${region_id}
#define OPENTRAIL_GATEWAY_SECURE ${secure}
#define OPENTRAIL_GATEWAY_SERVER_CERT \"${certificate_text}\"
#define OPENTRAIL_GATEWAY_KEY \"${gateway_key}\"
" @ONLY)
    message(STATUS "Gateway build: server ${server_host}:${server_port}, name ${name}")
    if(secure)
        message(STATUS "Gateway build: secure link, ${certificates} server certificate(s)")
    else()
        message(STATUS "Gateway build: plain link, for development only")
    endif()
endfunction()
