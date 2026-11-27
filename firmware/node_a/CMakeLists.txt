cmake_minimum_required(VERSION 3.16)
# Общие компоненты прошивок (дальномеры и т.д.) лежат в firmware/components
set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/../components")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(arcanum_node_a)
