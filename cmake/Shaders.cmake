# Compile on the build host. The runtime needs only SDL and the embedded shader data.
find_package(Python3 3.8 REQUIRED COMPONENTS Interpreter)
if(WIN32)
    find_program(X3FL_DXC dxc REQUIRED)
    set(shader_options --dxc "${X3FL_DXC}")
else()
    find_program(X3FL_GLSLC glslc REQUIRED)
    set(shader_options --glslc "${X3FL_GLSLC}")
    if(APPLE)
        find_program(X3FL_SPIRV_CROSS spirv-cross REQUIRED)
        list(APPEND shader_options --spirv-cross "${X3FL_SPIRV_CROSS}")
    endif()
endif()

set(shader_dir "${CMAKE_CURRENT_SOURCE_DIR}/src/engine3d/shaders")
set(shader_source "${CMAKE_CURRENT_BINARY_DIR}/gpu_shaders.cpp")
add_custom_command(
    OUTPUT "${shader_source}"
    COMMAND Python3::Interpreter "${shader_dir}/compile.py" ${shader_options} "${shader_source}"
    DEPENDS "${shader_dir}/compile.py" "${shader_dir}/draw.hlsli"
            "${shader_dir}/vertex.hlsl" "${shader_dir}/fragment.hlsl"
    COMMENT "Compiling GPU shaders"
    VERBATIM
)
target_sources(x3fl PRIVATE "${shader_source}")
