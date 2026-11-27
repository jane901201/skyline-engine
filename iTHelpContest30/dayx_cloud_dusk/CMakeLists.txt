cmake_minimum_required(VERSION 3.25)

project(DayX_CloudDusk LANGUAGES CXX)

add_executable(DayX_CloudDusk WIN32
        main.cpp
)

target_compile_features(DayX_CloudDusk PRIVATE cxx_std_20)

target_link_libraries(DayX_CloudDusk PRIVATE
        MyDXEngineSDK::MyDXEngineSDK
)

copy_runtime_dependencies(DayX_CloudDusk)

set_target_properties(DayX_CloudDusk PROPERTIES
        VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
)

add_custom_command(TARGET DayX_CloudDusk POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/../assets"
        "$<TARGET_FILE_DIR:DayX_CloudDusk>/assets"
)
