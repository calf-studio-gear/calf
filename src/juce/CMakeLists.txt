#
# LV2 user interface based on JUCE (an alternative to the GTK+ 2 one)
#

if(JUCE_SOURCE_DIR)
    set(CALF_JUCE_DIR "${JUCE_SOURCE_DIR}")
else()
    include(FetchContent)
    FetchContent_Declare(juce_source
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 9.0.7
        GIT_SHALLOW TRUE
        SOURCE_SUBDIR do-not-add)
    FetchContent_MakeAvailable(juce_source)
    set(CALF_JUCE_DIR "${juce_source_SOURCE_DIR}")
endif()

# just the modules, without tools needed for building plugins and applications in the JUCE way
set(JUCE_MODULES_ONLY ON)
add_subdirectory("${CALF_JUCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/JUCE" EXCLUDE_FROM_ALL)

add_library(${PROJECT_NAME}juceui MODULE
    containers.cpp controls.cpp drawing.cpp graphs.cpp gui.cpp lv2_ui.cpp style.cpp
    ../giface.cpp ../metadata.cpp ../osctl.cpp ../utils.cpp)
target_include_directories(${PROJECT_NAME}juceui PRIVATE ${CMAKE_SOURCE_DIR}/src ${EXPAT_INCLUDE_DIRS} ${FluidSynth_INCLUDE_DIRS} ${LV2_INCLUDE_DIRS})
target_compile_definitions(${PROJECT_NAME}juceui PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_STANDALONE_APPLICATION=0
    JUCE_MODAL_LOOPS_PERMITTED=0)
# graphs use infinity for missing data, and JUCE doesn't expect fast-math either
target_compile_options(${PROJECT_NAME}juceui PRIVATE -fno-fast-math)
set_target_properties(${PROJECT_NAME}juceui PROPERTIES
    CXX_STANDARD 17
    CXX_VISIBILITY_PRESET hidden
    C_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)
target_link_libraries(${PROJECT_NAME}juceui PRIVATE juce::juce_gui_basics PkgConfig::JUCE_GUI_DEPS Threads::Threads ${EXPAT_LIBRARIES} fluidsynth)

target_link_options(${PROJECT_NAME}juceui PRIVATE "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/exports.map")
set_target_properties(${PROJECT_NAME}juceui PROPERTIES LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/exports.map")
check_linker_flag(CXX -Wl,-z,nodelete LINKER_SUPPORTS_NODELETE)
if(LINKER_SUPPORTS_NODELETE)
    target_link_options(${PROJECT_NAME}juceui PRIVATE -Wl,-z,nodelete)
endif()

install(TARGETS ${PROJECT_NAME}juceui DESTINATION ${CMAKE_INSTALL_LIBDIR}/${PROJECT_NAME})
