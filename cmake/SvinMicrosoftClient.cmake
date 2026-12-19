# Svin has no upstream/fallback application ID. Supply only our registered,
# approved public-client Application ID. Never supply a client secret.
set(SVIN_MSA_CLIENT_ID "$ENV{SVIN_MSA_CLIENT_ID}" CACHE STRING "Svin Microsoft application (client) ID; blank leaves owner setup to Settings > API")
# A reused Prism CMakeCache.txt can contain a foreign Launcher_MSA_CLIENT_ID.
# Shadow that cache key instead of importing it into a Svin installation.
set(Launcher_MSA_CLIENT_ID "${SVIN_MSA_CLIENT_ID}")
if(NOT Launcher_MSA_CLIENT_ID STREQUAL "")
    string(REPLACE "-" ";" _msa_parts "${Launcher_MSA_CLIENT_ID}")
    list(LENGTH _msa_parts _msa_count)
    if(NOT _msa_count EQUAL 5 OR NOT Launcher_MSA_CLIENT_ID MATCHES "^[0-9A-Fa-f-]+$" OR
       Launcher_MSA_CLIENT_ID STREQUAL "00000000-0000-0000-0000-000000000000")
        message(FATAL_ERROR "SVIN_MSA_CLIENT_ID must be a nonzero application GUID or empty")
    endif()
    set(_msa_lengths 8 4 4 4 12)
    foreach(_part _length IN ZIP_LISTS _msa_parts _msa_lengths)
        string(LENGTH "${_part}" _size)
        if(NOT _size EQUAL _length)
            message(FATAL_ERROR "Invalid SVIN_MSA_CLIENT_ID group length")
        endif()
    endforeach()
endif()
