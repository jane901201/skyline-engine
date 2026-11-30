cmake_minimum_required(VERSION 3.25)
project(DayX_FbxOutline LANGUAGES CXX)
add_executable(DayX_FbxOutline WIN32 main.cpp)
target_compile_features(DayX_FbxOutline PRIVATE cxx_std_20)
target_link_libraries(DayX_FbxOutline PRIVATE MyDXEngineSDK::MyDXEngineSDK)
copy_runtime_dependencies(DayX_FbxOutline)
set_target_properties(DayX_FbxOutline PROPERTIES VS_DEBUGGER_WORKING_DIRECTORY "$<TARGET_FILE_DIR:DayX_FbxOutline>")
add_custom_command(TARGET DayX_FbxOutline POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
    "${CMAKE_CURRENT_SOURCE_DIR}/../assets"
    "$<TARGET_FILE_DIR:DayX_FbxOutline>/assets")
