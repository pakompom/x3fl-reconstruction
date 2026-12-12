cmake_minimum_required(VERSION 3.20)
project(x3 LANGUAGES CXX)

find_package(ZLIB REQUIRED)
find_package(libdeflate CONFIG QUIET)
find_package(LibXml2 REQUIRED)
include(cmake/OpenALSoft.cmake)

add_library(x3 STATIC
    src/audio/music.cpp
    src/audio/openal_output.cpp
    src/audio/samples.cpp
    src/audio/scene_sound.cpp
    src/audio/sound_commands.cpp
    src/audio/sound_system.cpp

    src/client/client_commands.cpp
    src/client/client_state.cpp
    src/client/exit.cpp
    src/client/galaxy_import.cpp
    src/client/game.cpp
    src/client/game_loop.cpp
    src/client/loading_screen.cpp
    src/client/scene_commands.cpp
    src/client/screenshot.cpp
    src/client/startup.cpp
    src/client/input/control_matrix.cpp
    src/client/input/flight_input.cpp
    src/client/input/key_names.cpp
    src/client/input/player_input.cpp

    src/effects/definitions.cpp
    src/effects/effect_system.cpp
    src/effects/elements.cpp
    src/effects/object_effects.cpp
    src/effects/particle_buffer.cpp
    src/effects/particles.cpp
    src/effects/vertices.cpp

    src/engine3d/fixed_math.cpp
    src/engine3d/float_matrix.cpp
    src/engine3d/projection.cpp
    src/engine3d/assets/body_store.cpp
    src/engine3d/assets/component_scan.cpp
    src/engine3d/assets/cut_motion.cpp
    src/engine3d/assets/cut_reader.cpp
    src/engine3d/assets/load_workspace.cpp
    src/engine3d/assets/model_geometry.cpp
    src/engine3d/assets/model_material.cpp
    src/engine3d/assets/model_reader.cpp
    src/engine3d/assets/model_text.cpp
    src/engine3d/assets/model_writer.cpp
    src/engine3d/assets/render_definitions.cpp
    src/engine3d/assets/resource_catalog.cpp
    src/engine3d/assets/shader_parameter.cpp
    src/engine3d/assets/skins.cpp
    src/engine3d/assets/table_scenes.cpp
    src/engine3d/assets/tracked_files.cpp
    src/engine3d/assets/xbox_texture_export.cpp
    src/engine3d/collision/collision.cpp
    src/engine3d/collision/collision_tree.cpp
    src/engine3d/collision/model_collision.cpp
    src/engine3d/render/render_material.cpp
    src/engine3d/render/render_matrices.cpp
    src/engine3d/render/render_mesh.cpp
    src/engine3d/render/render_visibility.cpp
    src/engine3d/render/scene_buffers.cpp
    src/engine3d/render/scene_renderer.cpp
    src/engine3d/render/shadows.cpp
    src/engine3d/scene/animation_takes.cpp
    src/engine3d/scene/body_textures.cpp
    src/engine3d/scene/device_lights.cpp
    src/engine3d/scene/icons.cpp
    src/engine3d/scene/lensflares.cpp
    src/engine3d/scene/scene_graph.cpp
    src/engine3d/scene/scene_jobs.cpp
    src/engine3d/scene/texture_animations.cpp

    src/game/data.cpp

    src/movie/media_file.cpp
    src/movie/movie_commands.cpp
    src/movie/movie_system.cpp
    src/movie/voices.cpp

    src/presentation/galaxy_map.cpp
    src/presentation/cockpit/cockpit_commands.cpp
    src/presentation/cockpit/cockpit_display.cpp
    src/presentation/cockpit/cockpit_motion.cpp
    src/presentation/cockpit/cockpit_view.cpp
    src/presentation/cockpit/cockpits.cpp
    src/presentation/cockpit/instrument_bodies.cpp
    src/presentation/cockpit/instrument_scene.cpp
    src/presentation/hud/flight_hud.cpp
    src/presentation/hud/hud_pointers.cpp
    src/presentation/hud/icon_types.cpp
    src/presentation/hud/radar.cpp
    src/presentation/hud/target_overlay.cpp
    src/presentation/hud/targeting.cpp

    src/recording/capture.cpp
    src/recording/recorder.cpp
    src/recording/replay.cpp
    src/recording/texture_commands.cpp

    src/save/game_save.cpp
    src/save/instruments.cpp
    src/save/scene_state.cpp
    src/save/sections.cpp
    src/save/sector_state.cpp
    src/save/story_state.cpp
    src/save/stream.cpp
    src/save/live/game_assets.cpp
    src/save/live/live_scene.cpp
    src/save/live/live_sector.cpp
    src/save/live/live_slots.cpp

    src/sector/factory_complex.cpp
    src/sector/galaxy_routes.cpp
    src/sector/object_detail.cpp
    src/sector/object_init.cpp
    src/sector/object_scene.cpp
    src/sector/placement.cpp
    src/sector/sector_update.cpp
    src/sector/sector_world.cpp
    src/sector/video_screens.cpp
    src/sector/combat/beam.cpp
    src/sector/combat/collision_pairs.cpp
    src/sector/combat/collision_response.cpp
    src/sector/combat/combat.cpp
    src/sector/combat/laser_fire.cpp
    src/sector/combat/missile_guidance.cpp
    src/sector/combat/tractor.cpp
    src/sector/combat/turret_aim.cpp
    src/sector/combat/turrets.cpp
    src/sector/combat/weapons.cpp
    src/sector/commands/actor_commands.cpp
    src/sector/commands/course_commands.cpp
    src/sector/commands/sector_commands.cpp
    src/sector/commands/world_commands.cpp
    src/sector/cutscenes/cut_queries.cpp
    src/sector/cutscenes/cutscene_takes.cpp
    src/sector/cutscenes/in_game_scenes.cpp
    src/sector/flight/combat_courses.cpp
    src/sector/flight/dock_courses.cpp
    src/sector/flight/dock_guides.cpp
    src/sector/flight/docking.cpp
    src/sector/flight/flight.cpp
    src/sector/flight/navigation.cpp
    src/sector/flight/ship_courses.cpp
    src/sector/flight/ship_engines.cpp

    src/steam/api_context.cpp
    src/steam/game_stats.cpp

    src/story/bytecode.cpp
    src/story/diagnostics.cpp
    src/story/expression.cpp
    src/story/program.cpp
    src/story/runtime.cpp
    src/story/saved_runtime.cpp
    src/story/signatures.cpp
    src/story/value.cpp
    src/story/commands/asset_commands.cpp
    src/story/commands/collection_commands.cpp
    src/story/commands/file_commands.cpp
    src/story/commands/job_commands.cpp
    src/story/commands/math_commands.cpp
    src/story/commands/regexp.cpp
    src/story/commands/string_commands.cpp
    src/story/commands/xml_commands.cpp
    src/story/native/game_natives.cpp
    src/story/native/native_groups.cpp

    src/system/game_clock.cpp
    src/system/hardware.cpp
    src/system/native_memory.cpp
    src/system/platform_config.cpp
    src/system/random.cpp
    src/system/settings.cpp
    src/system/timers.cpp

    src/text/text_database.cpp
    src/text/xml.cpp

    src/types/ego_reader.cpp
    src/types/ego_writer.cpp
    src/types/load_tables.cpp
    src/types/name_tables.cpp
    src/types/object_types.cpp
    src/types/type_commands.cpp
    src/types/type_queries.cpp

    src/vfs/asset_input.cpp
    src/vfs/asset_store.cpp

    src/video/dirty_rectangles.cpp
    src/video/display.cpp
    src/video/ebm.cpp
    src/video/ebm_display.cpp
    src/video/fonts.cpp
    src/video/pixel_format.cpp
    src/video/pixel_transfer.cpp
    src/video/raster.cpp
    src/video/raster_shapes.cpp
    src/video/scancodes.cpp
    src/video/texture_blit.cpp
    src/video/texture_cache.cpp
    src/video/texture_canvas.cpp
    src/video/texture_loader.cpp
    src/video/codecs/bmp.cpp
    src/video/codecs/dds.cpp
    src/video/codecs/jpeg.cpp
    src/video/codecs/tga.cpp
)
target_compile_features(x3 PUBLIC cxx_std_20)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_compile_definitions(x3 PUBLIC _FILE_OFFSET_BITS=64)
endif()
target_include_directories(x3 PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(x3 PRIVATE ZLIB::ZLIB LibXml2::LibXml2 ${CMAKE_DL_LIBS} OpenAL::OpenAL)
if(TARGET libdeflate::libdeflate_static OR TARGET libdeflate::libdeflate_shared)
    if(TARGET libdeflate::libdeflate_static)
        target_link_libraries(x3 PRIVATE libdeflate::libdeflate_static)
    else()
        target_link_libraries(x3 PRIVATE libdeflate::libdeflate_shared)
    endif()
    target_compile_definitions(x3 PRIVATE X3_HAVE_LIBDEFLATE)
endif()
if(WIN32)
    option(X3_D3D9 "Use the legacy Direct3D 9 renderer and Win32 launcher" OFF)
    target_sources(x3 PRIVATE
        src/movie/directshow_audio.cpp
        src/movie/directshow_movie.cpp
        src/movie/windows_frame.cpp
    )
    target_link_libraries(x3 PRIVATE advapi32 shell32 windowscodecs ole32 dxguid
                                       amstrmid strmiids dmoguids oleaut32 wbemuuid)
else()
    target_sources(x3 PRIVATE src/movie/ffmpeg_movie.cpp)
    find_package(OpenSSL REQUIRED COMPONENTS Crypto)
    target_link_libraries(x3 PRIVATE OpenSSL::Crypto)
    find_path(LIBYAML_INCLUDE_DIR yaml.h REQUIRED)
    find_library(LIBYAML_LIBRARY NAMES yaml REQUIRED)
    target_include_directories(x3 PRIVATE ${LIBYAML_INCLUDE_DIR})
    target_link_libraries(x3 PRIVATE ${LIBYAML_LIBRARY})
    if(ANDROID)
        # Link only target libraries. pkg-config may otherwise import desktop codecs.
        foreach(codec avformat avcodec swscale swresample avutil vorbisfile vorbis ogg)
            find_library(X3_${codec}_LIBRARY NAMES ${codec} REQUIRED)
            target_link_libraries(x3 PRIVATE "${X3_${codec}_LIBRARY}")
        endforeach()
        target_compile_definitions(x3 PRIVATE X3_HAVE_MOVIE_CODECS)
    else()
        find_package(PkgConfig QUIET)
        if(PkgConfig_FOUND)
            pkg_check_modules(MOVIE_CODECS QUIET IMPORTED_TARGET libavformat libavcodec libavutil libswscale libswresample vorbisfile)
            if(MOVIE_CODECS_FOUND)
                target_link_libraries(x3 PRIVATE PkgConfig::MOVIE_CODECS)
                target_compile_definitions(x3 PRIVATE X3_HAVE_MOVIE_CODECS)
            endif()
        endif()
    endif()
    find_package(JPEG REQUIRED)
    target_link_libraries(x3 PRIVATE JPEG::JPEG)
endif()

if(WIN32 AND X3_D3D9)
    target_compile_definitions(x3 PUBLIC X3_D3D9)
    target_sources(x3 PRIVATE
        src/engine3d/render/d3d9/d3d_renderer.cpp
        src/engine3d/render/d3d9/d3d_state_manager.cpp
        src/video/win32/win_adapter_catalog.cpp
        src/video/win32/win_display.cpp
        src/video/win32/win_head_tracking.cpp
        src/video/win32/win_joystick.cpp
        src/video/win32/win_texture_image.cpp
        src/video/win32/win_video_mode.cpp
    )
    target_link_libraries(x3 PRIVATE d3d9 dinput8)
else()
    find_package(SDL3 3.2 CONFIG REQUIRED)
    target_sources(x3 PRIVATE
        src/engine3d/render/sdl_gpu/gpu_renderer.cpp
        src/engine3d/render/sdl_gpu/gpu_resources.cpp
        src/video/sdl/sdl_display.cpp
        src/video/sdl/sdl_input.cpp
    )
    target_link_libraries(x3 PRIVATE SDL3::SDL3)
    if(ANDROID)
        target_sources(x3 PRIVATE
            src/video/touch/controls.cpp
            src/video/touch/layout.cpp
            src/video/touch/draw.cpp
            src/video/sdl/sdl_touch.cpp
        )
    endif()
    include(cmake/Shaders.cmake)
endif()

# The original routines round at explicit multiply/add boundaries.
if(MSVC)
    target_compile_options(x3 PRIVATE /fp:strict)
else()
    target_compile_options(x3 PRIVATE -ffp-contract=off)
    if(CMAKE_SIZEOF_VOID_P EQUAL 4 AND CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang|AppleClang)$")
        include(CheckCXXSourceCompiles)
        check_cxx_source_compiles("
            #ifndef __i386__
            #error This target does not generate 32-bit x86 code.
            #endif
            int main() { return 0; }
        " X3_TARGET_I386)
        if(X3_TARGET_I386)
            # Match the scalar SSE precision used by the original game simulation.
            target_compile_options(x3 PRIVATE -msse2 -mfpmath=sse)
        endif()
    endif()
endif()

set(X3_AOT_ASSETS "" CACHE PATH "Game installation roots for Story AOT compilation")
set(X3_AOT_COMPILER "" CACHE FILEPATH "Host x3_storyc executable for cross compilation")

# Keep the host tool buildable on its own, without an asset installation or a link to the game.
add_executable(x3_storyc EXCLUDE_FROM_ALL
    src/story/bytecode.cpp
    src/story/program.cpp
    src/story/aot/compiler.cpp
    src/story/aot/digest.cpp
    src/story/aot/expressions.cpp
    src/story/aot/input.cpp
    src/story/aot/loops.cpp
    src/story/aot/sharing.cpp
    src/story/native/native_groups.cpp

    src/system/game_clock.cpp
    src/system/native_memory.cpp

    src/vfs/asset_input.cpp
    src/vfs/asset_store.cpp
)
target_compile_features(x3_storyc PRIVATE cxx_std_20)
target_include_directories(x3_storyc PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(x3_storyc PRIVATE ZLIB::ZLIB)
if(WIN32)
    target_link_libraries(x3_storyc PRIVATE advapi32)
else()
    target_link_libraries(x3_storyc PRIVATE OpenSSL::Crypto)
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_compile_definitions(x3_storyc PRIVATE _FILE_OFFSET_BITS=64)
endif()

if(X3_AOT_ASSETS)
    if(X3_AOT_COMPILER)
        set(story_compiler "${X3_AOT_COMPILER}")
    elseif(CMAKE_CROSSCOMPILING AND NOT CMAKE_CROSSCOMPILING_EMULATOR)
        message(FATAL_ERROR "Set X3_AOT_COMPILER to x3_storyc built for the host")
    else()
        set(story_compiler x3_storyc)
    endif()

    # A new numbered catalogue or loose object can change the winning VFS entry.
    set(story_roots ${X3_AOT_ASSETS})
    set(story_inputs)
    foreach(root IN LISTS story_roots)
        foreach(dir IN ITEMS "${root}" "${root}/addon" "${root}/addon2")
            file(GLOB inputs CONFIGURE_DEPENDS "${dir}/[0-9]*.cat" "${dir}/[0-9]*.dat" "${dir}/L/*.obj")
            list(APPEND story_inputs ${inputs})
        endforeach()
    endforeach()
    list(POP_FRONT story_roots story_first_root)
    set(story_dir "${CMAKE_CURRENT_BINARY_DIR}/story-aot/$<CONFIG>")
    set(story_sources "${story_dir}/image.cpp" "${story_dir}/fused.cpp" "${story_dir}/fused.hpp")
    set(story_part_count 64)
    math(EXPR story_last_part "${story_part_count} - 1")
    foreach(part RANGE ${story_last_part})
        list(APPEND story_sources "${story_dir}/part${part}.cpp")
    endforeach()
    add_custom_command(
        OUTPUT ${story_sources}
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${story_dir}"
        COMMAND "${story_compiler}" "${story_first_root}" "${story_dir}" ${story_part_count} ${story_roots}
        DEPENDS "${story_compiler}" ${story_inputs}
        COMMENT "Compiling Story programs"
        VERBATIM
    )
    target_sources(x3 PRIVATE src/story/aot/digest.cpp ${story_sources})
    if(MSVC)
        set(story_size_option "/O1")
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        set(story_size_option "-Oz")
    else()
        set(story_size_option "-Os")
    endif()
    # Source properties need the expanded directory even on multi-config generators.
    # The first eight partitions contain scalar methods and loops.
    foreach(part RANGE 8 ${story_last_part})
        set_property(SOURCE "${CMAKE_CURRENT_BINARY_DIR}/story-aot/Release/part${part}.cpp"
                     APPEND PROPERTY COMPILE_OPTIONS "${story_size_option}")
    endforeach()
    target_compile_definitions(x3 PRIVATE X3_STORY_AOT)

    add_executable(x3_story_bench EXCLUDE_FROM_ALL src/story/aot/bench.cpp src/story/aot/input.cpp)
    target_link_libraries(x3_story_bench PRIVATE x3)
endif()

if(ANDROID)
    add_library(x3_game SHARED src/client/main.cpp)
    set_target_properties(x3_game PROPERTIES OUTPUT_NAME main)
    # Keep FFmpeg's NEON tables and other archive internals local to libmain.
    target_link_options(x3_game PRIVATE "LINKER:--exclude-libs,ALL")
    target_link_libraries(x3_game PRIVATE SDL3::SDL3 log android)
else()
    add_executable(x3_game src/client/main.cpp)
endif()
if(WIN32)
    target_sources(x3_game PRIVATE src/client/win_main.cpp)
    if(openal_sdk_dll)
        # Both import libraries request OpenAL32.dll, including the 64-bit build.
        add_custom_command(TARGET x3_game POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${openal_sdk_dll}"
                    "$<TARGET_FILE_DIR:x3_game>/OpenAL32.dll"
            VERBATIM)
    endif()
    if(X3_D3D9)
        enable_language(RC)
        target_sources(x3_game PRIVATE
            src/client/launcher/launcher.cpp
            src/client/launcher/controller.cpp
            src/client/launcher/files.cpp
            src/client/launcher/graphics.cpp
            src/client/launcher/launcher.rc
        )
    endif()
    set_target_properties(x3_game PROPERTIES WIN32_EXECUTABLE ON)
    if(CMAKE_SIZEOF_VOID_P EQUAL 4)
        # The shipped X3FL.exe can use addresses above 2 GiB when loading a sector.
        if(MSVC)
            target_link_options(x3_game PRIVATE /LARGEADDRESSAWARE)
        else()
            target_link_options(x3_game PRIVATE "LINKER:--large-address-aware")
        endif()
    endif()
endif()
target_link_libraries(x3_game PRIVATE x3)
if(X3_AOT_ASSETS AND NOT MSVC)
    # Generated local symbols account for several MiB in a release executable.
    if(APPLE)
        target_link_options(x3_game PRIVATE "$<$<CONFIG:Release>:LINKER:-x>")
    else()
        target_link_options(x3_game PRIVATE "$<$<CONFIG:Release>:LINKER:--strip-all>")
    endif()
endif()
