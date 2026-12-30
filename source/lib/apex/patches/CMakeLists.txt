cmake_minimum_required(VERSION 3.20)

set(basename "apex_patches")
project(${basename} CXX)

aniketos_module_prologue(CXX_STANDARD 20)
set(D_CWD "${PROJECT_SOURCE_DIR}")

add_library(${PROJECT_NAME} STATIC
  source/patch_xml.cpp
  source/patch_lines.cpp
  source/patch_registry.cpp
  source/patch_plan.cpp
  source/patch_store.cpp
)
set_target_properties(${PROJECT_NAME} PROPERTIES OUTPUT_NAME "${PROJECT_NAME}")

set(CMAKE_CXX_FLAGS "${ANIKETOS_PS5_TARGET_FLAGS_MARCH} ")
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fPIC -fstack-protector-all -O2 -Wall -Wextra -Werror -pedantic-errors -fno-exceptions")

target_include_directories(${PROJECT_NAME}
  PUBLIC "${D_CWD}/include"
)
