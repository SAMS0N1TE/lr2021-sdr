cmake_minimum_required(VERSION 3.18)
set(PROJECT_VER "0.1.0")
set(COMPONENTS main)
# LR2021 SDR bridge for the LilyGO T-Beam 1W2 (ESP32-S3 + LR2021), receive only.
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(lr2021-sdr-tbeam1w2)
