cmake_minimum_required(VERSION 3.22)
project(trm_physics_hook LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")

include(FetchContent)
FetchContent_Declare(
  minhook
  GIT_REPOSITORY https://github.com/TsudaKageyu/minhook.git
  GIT_TAG        v1.3.4
  GIT_SHALLOW    TRUE
  SOURCE_SUBDIR  cmake-not-used
)
FetchContent_MakeAvailable(minhook)

add_library(minhook STATIC
  "${minhook_SOURCE_DIR}/src/buffer.c"
  "${minhook_SOURCE_DIR}/src/hook.c"
  "${minhook_SOURCE_DIR}/src/trampoline.c"
  "${minhook_SOURCE_DIR}/src/hde/hde64.c"
)
target_include_directories(minhook PUBLIC "${minhook_SOURCE_DIR}/include")

add_library(xinput1_3 SHARED
  xinput1_3.def
  src/xinput_proxy.cpp
  src/gl_hook.cpp
  src/dllmain.cpp
)

target_include_directories(xinput1_3 PRIVATE src)
target_link_libraries(xinput1_3 PRIVATE minhook opengl32)
target_compile_definitions(xinput1_3 PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)

set_target_properties(xinput1_3 PROPERTIES
  PREFIX ""
  OUTPUT_NAME "xinput1_3"
)
