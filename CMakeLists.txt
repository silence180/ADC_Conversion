cmake_minimum_required(VERSION 3.20.0)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})

project(eval_prep_day03_adc)

target_sources(app PRIVATE src/main.cpp)