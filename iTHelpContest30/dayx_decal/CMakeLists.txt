cmake_minimum_required(VERSION 3.25)
project(DayX_Decal LANGUAGES CXX)

add_executable(DayX_Decal WIN32 main.cpp)
target_compile_features(DayX_Decal PRIVATE cxx_std_20)
target_link_libraries(DayX_Decal PRIVATE MyDXEngineSDK::MyDXEngineSDK)
copy_runtime_dependencies(DayX_Decal)
set_property(TARGET DayX_Decal APPEND PROPERTY LINK_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/../assets/fbx/Plane.fbx"
    "${CMAKE_CURRENT_SOURCE_DIR}/../assets/shaders/decal_receiver.hlsl"
    "${CMAKE_SOURCE_DIR}/MyDXEngineSDK/shaders/post/decal.hlsl")

add_custom_command(TARGET DayX_Decal POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:DayX_Decal>/assets/fbx"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/../assets/fbx/Plane.fbx" "$<TARGET_FILE_DIR:DayX_Decal>/assets/fbx/Plane.fbx"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/../assets/shaders/decal_receiver.hlsl"
        "$<TARGET_FILE_DIR:DayX_Decal>/assets/shaders/decal_receiver.hlsl"
    VERBATIM)
