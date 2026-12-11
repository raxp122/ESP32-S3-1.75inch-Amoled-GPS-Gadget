cmake_minimum_required(VERSION 3.16)
# version: version.txt written by the CI (0.1.<build>); locally "0.1.0-dev"
if(NOT EXISTS "${CMAKE_SOURCE_DIR}/version.txt")
    set(PROJECT_VER "0.1.0-dev")
endif()
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# the dice firmware: only the dice app, from the same code (idf.py -B build-dice -DAMULET_DICE=1).
# Its own project name: an OTA update never puts one firmware over the other.
if(AMULET_DICE)
    idf_build_set_property(COMPILE_DEFINITIONS "AMULET_DICE=1" APPEND)
    project(amuletdice)
else()
    project(amuletos)
endif()
