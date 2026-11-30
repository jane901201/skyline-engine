cmake_minimum_required(VERSION 3.25)
project(DayX_Deferred LANGUAGES CXX)

add_executable(DayX_Deferred WIN32 main.cpp)
target_compile_features(DayX_Deferred PRIVATE cxx_std_20)
target_link_libraries(DayX_Deferred PRIVATE MyDXEngineSDK::MyDXEngineSDK)
copy_runtime_dependencies(DayX_Deferred)
