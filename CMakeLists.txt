cmake_minimum_required(VERSION 3.5)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(Ls400_Lights)

# Build a SPIFFS image from the "spiffs" folder and flash it automatically
spiffs_create_partition_image(spiffs spiffs FLASH_IN_PROJECT)