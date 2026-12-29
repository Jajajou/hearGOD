# Times the drawing of single parts of the window. Opens no window and no audio device.
# Built by check.sh paint. HG = the checkout to measure, JUCE_SRC = JUCE sources that are already on disk.
cmake_minimum_required(VERSION 3.20)
project(heargod_paint VERSION 1.0 LANGUAGES C CXX OBJCXX)
set(CMAKE_CXX_STANDARD 20)
add_subdirectory(${JUCE_SRC} juce)
juce_add_console_app(paint_bench PRODUCT_NAME paint_bench)
target_sources(paint_bench PRIVATE paint_bench.cpp ${HG}/src/gui/EQGraph.cpp ${HG}/src/gui/MultiChannelMeter.cpp
    ${HG}/src/eq/peq_parser.cpp ${HG}/src/eq/biquad_chain.cpp)
target_include_directories(paint_bench PRIVATE ${HG}/include ${HG}/src/gui)
target_compile_definitions(paint_bench PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_MODAL_LOOPS_PERMITTED=1)
target_compile_options(paint_bench PRIVATE -O3 -ffast-math -march=native -w)
target_link_libraries(paint_bench PRIVATE juce::juce_gui_extra juce::juce_audio_basics "-framework Accelerate")
