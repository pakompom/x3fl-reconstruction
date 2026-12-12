set(OpenAL_ROOT "" CACHE PATH "OpenAL Soft installation prefix or extracted Windows binary distribution")

# The Windows binary distribution has no package config and ships both architectures.
math(EXPR openal_bits "${CMAKE_SIZEOF_VOID_P} * 8")
if(WIN32 AND OpenAL_ROOT AND EXISTS "${OpenAL_ROOT}/bin/Win${openal_bits}/soft_oal.dll")
    set(openal_sdk_dll "${OpenAL_ROOT}/bin/Win${openal_bits}/soft_oal.dll")
    if(MINGW)
        set(openal_implib libOpenAL32.dll.a)
    else()
        set(openal_implib OpenAL32.lib)
    endif()
    add_library(OpenAL::OpenAL SHARED IMPORTED)
    set_target_properties(OpenAL::OpenAL PROPERTIES
        IMPORTED_LOCATION "${openal_sdk_dll}"
        IMPORTED_IMPLIB "${OpenAL_ROOT}/libs/Win${openal_bits}/${openal_implib}"
        INTERFACE_INCLUDE_DIRECTORIES "${OpenAL_ROOT}/include")
elseif(WIN32)
    find_package(OpenAL CONFIG REQUIRED)
else()
    # CMake's FindOpenAL module prefers Apple's legacy framework on macOS.
    find_package(OpenAL CONFIG QUIET)
    if(NOT TARGET OpenAL::OpenAL)
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(OPENAL_SOFT REQUIRED IMPORTED_TARGET openal)
        add_library(OpenAL::OpenAL ALIAS PkgConfig::OPENAL_SOFT)
    endif()
endif()
