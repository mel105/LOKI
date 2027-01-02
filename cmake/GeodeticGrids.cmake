# cmake/GeodeticGrids.cmake
# -----------------------------------------------------------------------------
# Official grids for S-JTSK and the Baltic (Bpv) and EVRF2007 heights.
#
# Source: PROJ-data 1.24.0 (OSGeo). (c) GKU Bratislava and CUZK, CC BY 4.0,
# http://creativecommons.org/licenses/by/4.0/
#
# The files are downloaded once to data/grids (not committed) and checked by
# their SHA-256. Without them only the conversions that need them fail.
#
# GPT3 (usual pressure and temperature, loki_tropo): grid of 5 degrees from the
# VMF Data Server of TU Wien, doi 10.17616/R3RD2H, CC BY 4.0. The server is
# replaced by the unchanged copy in the tests of Orekit 13.0.
# -----------------------------------------------------------------------------

set(LOKI_GRID_DIR "${PROJECT_SOURCE_DIR}/data/grids")
set(LOKI_GRID_URL "https://raw.githubusercontent.com/OSGeo/PROJ-data/1.24.0")

# loki_fetch_grid(<path> <sha256> [<root url> <what is lost without the file>])
function(loki_fetch_grid path sha256)
    set(root "${LOKI_GRID_URL}")
    set(lost "loki_transform will not convert S-JTSK or national heights that need it.")
    if(ARGC EQUAL 4)
        set(root "${ARGV2}")
        set(lost "${ARGV3}")
    endif()
    get_filename_component(name "${path}" NAME)
    set(target "${LOKI_GRID_DIR}/${name}")
    if(EXISTS "${target}")
        file(SHA256 "${target}" actual)
        if(actual STREQUAL sha256)
            return()
        endif()
    endif()
    message(STATUS "Downloading grid ${name}")
    file(DOWNLOAD "${root}/${path}" "${target}.part" STATUS status TIMEOUT 60 TLS_VERIFY ON)
    list(GET status 0 code)
    if(code EQUAL 0)
        file(SHA256 "${target}.part" actual)
        if(actual STREQUAL sha256)
            file(RENAME "${target}.part" "${target}")
            return()
        endif()
        set(status "wrong checksum")
    endif()
    file(REMOVE "${target}.part")
    message(WARNING "Grid ${name} was not downloaded (${status}). ${lost} "
                    "Run cmake again when online.")
endfunction()

loki_fetch_grid(sk_gku/sk_gku_JTSK03_to_JTSK.tif
    e51fea1de2103b80cb843a01b168e4613f9ec0165d4aecbb93c389db6946078e)
loki_fetch_grid(sk_gku/sk_gku_Slovakia_ETRS89h_to_Baltic1957.tif
    d280e6f7f6c84714d4c060519cf2213a43c0f9064f2cd3de23265a2671c7e865)
loki_fetch_grid(sk_gku/sk_gku_Slovakia_ETRS89h_to_EVRF2007.tif
    5aaa74996dbf0aab2d2eed82679541e735817f7cb5163500b4e350bde7ecc3e5)
loki_fetch_grid(cz_cuzk/cz_cuzk_table_-y-x_3_v1710.tif
    9f7b519e8928ec9663b916c07708d956821d09a0e25b61c742e31995d183148c)
loki_fetch_grid(cz_cuzk/cz_cuzk_CR-2005.tif
    2fba4e5bcd3e48f737b3655d5a7c196de1c56e199967f7e12311710646d4f0a1)
loki_fetch_grid(gpt3_5.grd
    082debad99e240ef434d6b14ee93bac981ee30d99caebaadbbaa7ab3c3e492d9
    "https://raw.githubusercontent.com/CS-SI/Orekit/13.0/src/test/resources/gpt-grid"
    "loki_tropo will start from the standard atmosphere.")
