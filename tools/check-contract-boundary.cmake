# Verifies the combat / campaign separation:
#   * src/combat is generic: it must not mention campaigns or contracts, nor include
#     campaign/ headers.
#   * src/campaign/campaign.h (the interface) must not mention a specific variant.
#   * Variants (src/campaign/<variant>/) are included from outside only at the seams
#     listed below.
#   cmake -P tools/check-contract-boundary.cmake
get_filename_component(ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(SEAMS
    src/server/main.cpp
    src/main.cpp
    src/gamestate/game.cpp
    src/client/localcontractsession.cpp
    src/gamestate/gameplay/gameplay.h
    src/gamestate/gameplay/gameplay.cpp
    src/gamestate/gameplay/gameplayscene.cpp
    src/ui/uiscript.cpp)

file(GLOB combat_sources RELATIVE "${ROOT}" "${ROOT}/src/combat/*")
foreach(file IN LISTS combat_sources)
    file(STRINGS "${ROOT}/${file}" hits REGEX "[Cc]ontract|[Cc]ampaign|[Cc]onquest")
    if(hits)
        message(FATAL_ERROR "${file} mentions a campaign; the combat layer must stay generic.")
    endif()
endforeach()
file(STRINGS "${ROOT}/src/campaign/campaign.h" generic_hits REGEX "[Cc]ontracts?[A-Z ]|[Cc]onquest")
foreach(hit IN LISTS generic_hits)
    if(NOT hit MATCHES "^ \\*|^//|^#")
        message(FATAL_ERROR "campaign.h must stay variant neutral: ${hit}")
    endif()
endforeach()

file(GLOB_RECURSE sources RELATIVE "${ROOT}" "${ROOT}/src/*.h" "${ROOT}/src/*.cpp")
set(violations "")
foreach(file IN LISTS sources)
    if(file MATCHES "^src/campaign/" OR file IN_LIST SEAMS)
        continue()
    endif()
    file(STRINGS "${ROOT}/${file}" hits REGEX "#include \"campaign/[a-z]+/")
    if(hits)
        list(APPEND violations "${file}")
    endif()
endforeach()
if(violations)
    string(REPLACE ";" "\n  " text "${violations}")
    message(FATAL_ERROR "Combat code must not include campaign/ headers:\n  ${text}\n"
        "Route it through an existing seam or extend the SEAMS list deliberately.")
endif()
message(STATUS "campaign boundary ok")
