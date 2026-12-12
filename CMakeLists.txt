cmake_minimum_required(VERSION 3.20)
project(x3fl LANGUAGES CXX)

find_package(ZLIB REQUIRED)
find_package(libdeflate CONFIG QUIET)
find_package(LibXml2 REQUIRED)

add_library(x3fl STATIC
    audio/commands.cpp
    audio/music.cpp
    audio/samples.cpp
    audio/scene_sound.cpp
    audio/sound_system.cpp
    client/client_state.cpp
    client/exit.cpp
    client/galaxy_import.cpp
    client/flight_input.cpp
    client/player_input.cpp
    client/game.cpp
    client/game_loop.cpp
    client/input.cpp
    client/key_names.cpp
    client/loading_screen.cpp
    client/native_commands.cpp
    client/scene_commands.cpp
    client/screenshot.cpp
    client/startup.cpp
    effects/definitions.cpp
    effects/effect_system.cpp
    effects/elements.cpp
    effects/particles.cpp
    effects/particle_buffer.cpp
    effects/object_effects.cpp
    effects/vertices.cpp
    engine3d/body_textures.cpp
    engine3d/body_store.cpp
    engine3d/collision.cpp
    engine3d/collision_tree.cpp
    engine3d/components.cpp
    engine3d/cut_motion.cpp
    engine3d/cut_reader.cpp
    engine3d/device_lights.cpp
    engine3d/load_workspace.cpp
    engine3d/fixed_math.cpp
    engine3d/float_matrix.cpp
    engine3d/icons.cpp
    engine3d/lensflares.cpp
    engine3d/memory.cpp
    engine3d/model_collision.cpp
    engine3d/model_geometry.cpp
    engine3d/model_material.cpp
    engine3d/model_writer.cpp
    engine3d/model_reader.cpp
    engine3d/model_text.cpp
    engine3d/render_definitions.cpp
    engine3d/projection.cpp
    engine3d/render_matrices.cpp
    engine3d/render_visibility.cpp
    engine3d/render_material.cpp
    engine3d/render_mesh.cpp
    engine3d/resource_catalog.cpp
    engine3d/scene_buffers.cpp
    engine3d/scene_graph.cpp
    engine3d/scene_jobs.cpp
    engine3d/scene_renderer.cpp
    engine3d/shader_parameter.cpp
    engine3d/shadows.cpp
    engine3d/skins.cpp
    engine3d/table_scenes.cpp
    engine3d/xbox_resources.cpp
    engine3d/tracked_files.cpp
    engine3d/takes.cpp
    engine3d/texture_animations.cpp
    game_data.cpp
    movie/commands.cpp
    movie/media_file.cpp
    movie/movie_system.cpp
    movie/voices.cpp
    presentation/hud_pointers.cpp
    presentation/flight_hud.cpp
    presentation/cockpit_commands.cpp
    presentation/cockpit_display.cpp
    presentation/cockpit_motion.cpp
    presentation/cockpit_view.cpp
    presentation/cockpits.cpp
    presentation/galaxy_map.cpp
    presentation/icon_types.cpp
    presentation/instrument_bodies.cpp
    presentation/instrument_scene.cpp
    presentation/radar.cpp
    presentation/target_overlay.cpp
    presentation/targeting.cpp
    recording/capture.cpp
    recording/recorder.cpp
    recording/replay.cpp
    recording/texture_commands.cpp
    save/game_assets.cpp
    save/game_save.cpp
    save/instruments.cpp
    save/live_scene.cpp
    save/live_sector.cpp
    save/live_slots.cpp
    save/scene_state.cpp
    save/sections.cpp
    save/sector_state.cpp
    save/story_state.cpp
    save/stream.cpp
    save/timers.cpp
    sector/actor_commands.cpp
    sector/beam.cpp
    sector/collision.cpp
    sector/combat.cpp
    sector/course_commands.cpp
    sector/cut_queries.cpp
    sector/cutscene_takes.cpp
    sector/combat_courses.cpp
    sector/ship_engines.cpp
    sector/ship_courses.cpp
    sector/dock_guides.cpp
    sector/dock_courses.cpp
    sector/detail.cpp
    sector/docking.cpp
    sector/in_game_scenes.cpp
    sector/factory_complex.cpp
    sector/flight.cpp
    sector/galaxy.cpp
    sector/laser_fire.cpp
    sector/missile_guidance.cpp
    sector/native_commands.cpp
    sector/navigation.cpp
    sector/object_init.cpp
    sector/object_scene.cpp
    sector/pair_scan.cpp
    sector/placement.cpp
    sector/sector_update.cpp
    sector/sector_world.cpp
    sector/tractor.cpp
    sector/turret_aim.cpp
    sector/turrets.cpp
    sector/video.cpp
    sector/weapons.cpp
    sector/world_commands.cpp
    steam/api_context.cpp
    steam/game_stats.cpp
    story/asset_commands.cpp
    story/bytecode.cpp
    story/collection_commands.cpp
    story/diagnostics.cpp
    story/expression.cpp
    story/file_commands.cpp
    story/game_natives.cpp
    story/job_commands.cpp
    story/math_commands.cpp
    story/native_groups.cpp
    story/program.cpp
    story/regexp.cpp
    story/runtime.cpp
    story/saved_runtime.cpp
    story/signatures.cpp
    story/string_commands.cpp
    story/value.cpp
    story/xml_commands.cpp
    system/hardware.cpp
    system/native_memory.cpp
    system/game_clock.cpp
    system/platform_config.cpp
    system/random.cpp
    system/settings.cpp
    text/xml.cpp
    text/text_database.cpp
    types/ego_writer.cpp
    types/ego_reader.cpp
    types/load_tables.cpp
    types/names.cpp
    types/native_commands.cpp
    types/object_types.cpp
    types/type_queries.cpp
    vfs/asset_input.cpp
    vfs/asset_store.cpp
    video/bmp.cpp
    video/ebm.cpp
    video/ebm_display.cpp
    video/dds.cpp
    video/dirty_rectangles.cpp
    video/display.cpp
    video/fonts.cpp
    video/jpeg.cpp
    video/pixel_format.cpp
    video/pixel_transfer.cpp
    video/raster.cpp
    video/raster_shapes.cpp
    video/scancodes.cpp
    video/texture_blit.cpp
    video/texture_canvas.cpp
    video/texture_cache.cpp
    video/texture_loader.cpp
    video/tga.cpp
)
target_compile_features(x3fl PUBLIC cxx_std_20)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_compile_definitions(x3fl PUBLIC _FILE_OFFSET_BITS=64)
endif()
target_include_directories(x3fl PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(x3fl PRIVATE ZLIB::ZLIB LibXml2::LibXml2 ${CMAKE_DL_LIBS})
if(TARGET libdeflate::libdeflate_static OR TARGET libdeflate::libdeflate_shared)
    if(TARGET libdeflate::libdeflate_static)
        target_link_libraries(x3fl PRIVATE libdeflate::libdeflate_static)
    else()
        target_link_libraries(x3fl PRIVATE libdeflate::libdeflate_shared)
    endif()
    target_compile_definitions(x3fl PRIVATE X3FL_HAVE_LIBDEFLATE)
endif()
if(WIN32)
    option(X3FL_D3D9 "Use the legacy Direct3D 9 renderer and Win32 launcher" OFF)
    target_sources(x3fl PRIVATE audio/directsound_output.cpp movie/windows_frame.cpp
                                movie/directshow_audio.cpp movie/directshow_movie.cpp)
    target_link_libraries(x3fl PRIVATE advapi32 shell32 windowscodecs ole32 dsound dxguid
                                       amstrmid strmiids dmoguids oleaut32 wbemuuid)
else()
    target_sources(x3fl PRIVATE audio/openal_output.cpp movie/ffmpeg_movie.cpp)
    find_package(OpenSSL REQUIRED COMPONENTS Crypto)
    target_link_libraries(x3fl PRIVATE OpenSSL::Crypto)
    find_path(LIBYAML_INCLUDE_DIR yaml.h REQUIRED)
    find_library(LIBYAML_LIBRARY NAMES yaml REQUIRED)
    target_include_directories(x3fl PRIVATE ${LIBYAML_INCLUDE_DIR})
    target_link_libraries(x3fl PRIVATE ${LIBYAML_LIBRARY})
    find_package(OpenAL REQUIRED)
    if(TARGET OpenAL::OpenAL)
        target_link_libraries(x3fl PRIVATE OpenAL::OpenAL)
    else()
        # FindOpenAL first provided the imported target in CMake 3.25.
        target_include_directories(x3fl PRIVATE ${OPENAL_INCLUDE_DIR})
        target_link_libraries(x3fl PRIVATE ${OPENAL_LIBRARY})
    endif()
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(MOVIE_CODECS QUIET IMPORTED_TARGET libavformat libavcodec libavutil libswscale libswresample vorbisfile)
        if(MOVIE_CODECS_FOUND)
            target_link_libraries(x3fl PRIVATE PkgConfig::MOVIE_CODECS)
            target_compile_definitions(x3fl PRIVATE X3FL_HAVE_MOVIE_CODECS)
        endif()
    endif()
    find_package(JPEG REQUIRED)
    target_link_libraries(x3fl PRIVATE JPEG::JPEG)
endif()

if(WIN32 AND X3FL_D3D9)
    target_compile_definitions(x3fl PUBLIC X3FL_D3D9)
    target_sources(x3fl PRIVATE engine3d/d3d_renderer.cpp engine3d/d3d_state_manager.cpp
                                video/win_display.cpp video/win_adapter_catalog.cpp video/win_head_tracking.cpp
                                video/win_joystick.cpp video/win_video_mode.cpp video/win_texture_image.cpp)
    target_link_libraries(x3fl PRIVATE d3d9 dinput8)
else()
    find_package(SDL3 3.2 CONFIG REQUIRED)
    target_sources(x3fl PRIVATE engine3d/gpu_renderer.cpp engine3d/gpu_resources.cpp
                                video/sdl_display.cpp video/sdl_input.cpp)
    target_link_libraries(x3fl PRIVATE SDL3::SDL3)
    include(cmake/Shaders.cmake)
endif()

# The original routines round at explicit multiply/add boundaries.
if(MSVC)
    target_compile_options(x3fl PRIVATE /fp:strict)
else()
    target_compile_options(x3fl PRIVATE -ffp-contract=off)
    if(CMAKE_SIZEOF_VOID_P EQUAL 4 AND CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang|AppleClang)$")
        include(CheckCXXSourceCompiles)
        check_cxx_source_compiles("
            #ifndef __i386__
            #error This target does not generate 32-bit x86 code.
            #endif
            int main() { return 0; }
        " X3FL_TARGET_I386)
        if(X3FL_TARGET_I386)
            # Match the scalar SSE precision used by the original game simulation.
            target_compile_options(x3fl PRIVATE -msse2 -mfpmath=sse)
        endif()
    endif()
endif()

set(X3FL_AOT_ASSETS "" CACHE PATH "Game installation roots for Story AOT compilation")
set(X3FL_AOT_COMPILER "" CACHE FILEPATH "Host x3fl_storyc executable for cross compilation")

# Keep the host tool buildable on its own, without an asset installation or a link to the game.
add_executable(x3fl_storyc EXCLUDE_FROM_ALL
    story/aot/compiler.cpp
    story/aot/sharing.cpp
    story/aot/digest.cpp
    story/aot/expressions.cpp
    story/aot/loops.cpp
    story/aot/input.cpp
    story/bytecode.cpp
    story/native_groups.cpp
    story/program.cpp
    system/game_clock.cpp
    system/native_memory.cpp
    vfs/asset_input.cpp
    vfs/asset_store.cpp
)
target_compile_features(x3fl_storyc PRIVATE cxx_std_20)
target_include_directories(x3fl_storyc PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(x3fl_storyc PRIVATE ZLIB::ZLIB)
if(WIN32)
    target_link_libraries(x3fl_storyc PRIVATE advapi32)
else()
    target_link_libraries(x3fl_storyc PRIVATE OpenSSL::Crypto)
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_compile_definitions(x3fl_storyc PRIVATE _FILE_OFFSET_BITS=64)
endif()

if(X3FL_AOT_ASSETS)
    if(X3FL_AOT_COMPILER)
        set(story_compiler "${X3FL_AOT_COMPILER}")
    elseif(CMAKE_CROSSCOMPILING AND NOT CMAKE_CROSSCOMPILING_EMULATOR)
        message(FATAL_ERROR "Set X3FL_AOT_COMPILER to x3fl_storyc built for the host")
    else()
        set(story_compiler x3fl_storyc)
    endif()

    # A new numbered catalogue or loose object can change the winning VFS entry.
    set(story_roots ${X3FL_AOT_ASSETS})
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
    target_sources(x3fl PRIVATE story/aot/digest.cpp ${story_sources})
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
    target_compile_definitions(x3fl PRIVATE X3FL_STORY_AOT)

    add_executable(x3fl_story_bench EXCLUDE_FROM_ALL story/aot/bench.cpp story/aot/input.cpp)
    target_link_libraries(x3fl_story_bench PRIVATE x3fl)
endif()

add_executable(x3fl_game client/main.cpp)
if(WIN32)
    target_sources(x3fl_game PRIVATE client/win_main.cpp)
    if(X3FL_D3D9)
        enable_language(RC)
        target_sources(x3fl_game PRIVATE
            client/launcher/launcher.cpp
            client/launcher/controller.cpp
            client/launcher/files.cpp
            client/launcher/graphics.cpp
            client/launcher/launcher.rc
        )
    endif()
    set_target_properties(x3fl_game PROPERTIES WIN32_EXECUTABLE ON)
    if(CMAKE_SIZEOF_VOID_P EQUAL 4)
        # The shipped X3FL.exe can use addresses above 2 GiB when loading a sector.
        if(MSVC)
            target_link_options(x3fl_game PRIVATE /LARGEADDRESSAWARE)
        else()
            target_link_options(x3fl_game PRIVATE "LINKER:--large-address-aware")
        endif()
    endif()
endif()
target_link_libraries(x3fl_game PRIVATE x3fl)
if(X3FL_AOT_ASSETS AND NOT MSVC)
    # Generated local symbols account for several MiB in a release executable.
    if(APPLE)
        target_link_options(x3fl_game PRIVATE "$<$<CONFIG:Release>:LINKER:-x>")
    else()
        target_link_options(x3fl_game PRIVATE "$<$<CONFIG:Release>:LINKER:--strip-all>")
    endif()
endif()
