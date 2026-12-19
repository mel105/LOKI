# cmake/CompilerOptions.cmake
# ─────────────────────────────────────────────────────────────────────────────
# Centralised compiler flags for all LOKI targets.
# Usage: call loki_set_compiler_options(<target>) on every library/app target.
# ─────────────────────────────────────────────────────────────────────────────

option(LOKI_ENABLE_SANITIZERS "Enable AddressSanitizer + UndefinedBehaviourSanitizer" OFF)

# Interface library that carries flags — targets link against it privately.
add_library(loki_compiler_options INTERFACE)

if(MSVC)
    target_compile_options(loki_compiler_options INTERFACE
        /W4
        /WX               # treat warnings as errors
        /permissive-
        /utf-8
        /EHsc
        /bigobj
    )
else()
    target_compile_options(loki_compiler_options INTERFACE
        -Wall
        -Wextra
        -Wpedantic
        -Werror           # treat warnings as errors
        -Wshadow
        -Wnon-virtual-dtor
        -Wold-style-cast
        -Wcast-align
        -Wunused
        -Woverloaded-virtual
        -Wconversion
        -Wsign-conversion
        -Wmisleading-indentation
        -Wnull-dereference
        -Wdouble-promotion
        -Wformat=2
    )
    # GCC-only warnings (not recognised by Clang).
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        target_compile_options(loki_compiler_options INTERFACE
            -Wduplicated-cond
            -Wduplicated-branches
            -Wlogical-op
        )
    endif()
endif()

if(LOKI_ENABLE_SANITIZERS AND NOT MSVC)
    target_compile_options(loki_compiler_options INTERFACE
        -fsanitize=address,undefined
        -fno-omit-frame-pointer
    )
    target_link_options(loki_compiler_options INTERFACE
        -fsanitize=address,undefined
    )
endif()

# Convenience function — call once per target instead of repeating link lines.
function(loki_set_compiler_options target)
    target_link_libraries(${target} PRIVATE loki_compiler_options)
endfunction()
