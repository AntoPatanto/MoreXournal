cmake_minimum_required(VERSION 3.13)
cmake_policy(VERSION 3.13)

# Todo: add to target by generator expression


##############################
# xoj default option target
##############################

add_library(defaults INTERFACE)
target_include_directories(defaults INTERFACE ${PROJECT_BINARY_DIR}/src)
add_library(xoj::defaults ALIAS defaults)
if (MSVC) # clang-cl.exe, cl.exe
  target_compile_definitions(defaults INTERFACE NOMINMAX WIN32_LEAN_AND_MEAN)
  target_compile_options(defaults INTERFACE -utf-8)
else(MSVC) # gnu clang with gnu driver, 
  target_compile_options(defaults INTERFACE -Wall -Wreturn-type -Wuninitialized -Wunused-value -Wunused-variable -Wconversion)
endif ()
# Todo (support-v3.10): guard this variable with cmake_dependent_option for CMake 3.10, and NOT(GCC)
# then downgrade cmake_minimum_required to CMake 3.10
if (DEV_ENABLE_GCOV)
  target_compile_options(defaults INTERFACE --coverage)
  target_link_options(defaults INTERFACE --coverage) #cmake v3.13
endif (DEV_ENABLE_GCOV)

##############################
# util
##############################

add_subdirectory(util)

##############################
# xournalpp-core
##############################

add_subdirectory(core)

##############################
# morexournal-wrapper: catches crashes
##############################

# The crash dialog's ui file is stored as gresource to make sure the wrapper is standalone
find_program(GLIB_COMPILE_RESOURCES NAMES glib-compile-resources REQUIRED)

set(XOURNAL_WRAPPER_GRESOURCE_C   xournalpp-wrapper.gresource.c)
set(XOURNAL_WRAPPER_GRESOURCE_XML exe/xournalpp-wrapper.gresource.xml)

add_custom_command(
    OUTPUT ${XOURNAL_WRAPPER_GRESOURCE_C}
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    COMMAND ${GLIB_COMPILE_RESOURCES}
    ARGS
        --generate-source
        --sourcedir=${CMAKE_SOURCE_DIR}
        --target=${CMAKE_CURRENT_BINARY_DIR}/${XOURNAL_WRAPPER_GRESOURCE_C}
        ${XOURNAL_WRAPPER_GRESOURCE_XML}
    VERBATIM
    MAIN_DEPENDENCY ${XOURNAL_WRAPPER_GRESOURCE_XML}
    DEPENDS
        ${CMAKE_SOURCE_DIR}/ui/crashDialog.glade
)

add_custom_target(
    xournalpp-wrapper-resource
    DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/${XOURNAL_WRAPPER_GRESOURCE_C}
)

add_executable(morexournal-wrapper exe/Xournalpp-wrapper.cpp ${CMAKE_CURRENT_BINARY_DIR}/${XOURNAL_WRAPPER_GRESOURCE_C})
set_source_files_properties(
    ${CMAKE_CURRENT_BINARY_DIR}/${XOURNAL_WRAPPER_GRESOURCE_C}
    PROPERTIES GENERATED TRUE
)

add_dependencies(morexournal-wrapper xournalpp-wrapper-resource)
target_link_libraries(morexournal-wrapper
        PUBLIC xoj::defaults xoj::util xoj::external_modules)
set_target_properties(morexournal-wrapper PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
        MACOSX_BUNDLE $<IF:$<PLATFORM_ID:Darwin>,TRUE,${CMAKE_MACOSX_BUNDLE}>
        WIN32_EXECUTABLE $<IF:$<PLATFORM_ID:Windows>,TRUE,${CMAKE_WIN32_EXECUTABLE}>
        )
target_include_directories(morexournal-wrapper PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")


##############################
# xournalpp main program
##############################

add_executable(morexournal exe/Xournalpp.cpp)
target_link_libraries(morexournal PRIVATE xoj::core xoj::util)
set_target_properties(morexournal PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
        MACOSX_BUNDLE $<IF:$<PLATFORM_ID:Darwin>,TRUE,${CMAKE_MACOSX_BUNDLE}>
        WIN32_EXECUTABLE $<IF:$<PLATFORM_ID:Windows>,TRUE,${CMAKE_WIN32_EXECUTABLE}>
        )
if (WIN32)
  # Make sure Windows executable has all symbols
  target_link_options(morexournal PRIVATE "-Wl,--export-all-symbols")
endif()

###############################
# Generate icons
# Todo(fabian): move this into an own windows specific cmake script
# e.g. exe/win32/CMakeLists.txt
###############################

###############################
# Add MacOS specific files
# Todo(Roland): consider moving this into an own MacOS specific cmake script
# e.g. exe/macos/CMakeLists.txt
##############################

if (APPLE)
  # MacOS specific source files
  file (GLOB xournalpp-sources-osx exe/osx/*.cpp exe/osx/*.h)
  target_sources(morexournal PRIVATE ${xournalpp-sources-osx})
  target_include_directories(morexournal PRIVATE exe)

  # Reserve Mach-O header padding so gtk-mac-bundler's install_name_tool can
  # rewrite absolute and @rpath library paths into @executable_path/...
  target_link_options(morexournal PRIVATE "-Wl,-headerpad_max_install_names")
  target_link_options(morexournal-wrapper PRIVATE "-Wl,-headerpad_max_install_names")
endif()

if (WIN32)
  # generate .ico files from the .svg sources: the app icon and the .xopp and
  # .xopt document icons, which xpp.rc embeds as icon indices 0, 1 and 2
  find_package(ImageMagick REQUIRED COMPONENTS magick)
  set (ICON_SIZES 16 32 48 256)
  set (WIN32_ICONS)
  foreach (ICON IN ITEMS "io.github.antopatanto.morexournal:xournalpp"
                         "application-x-xopp:morexournal-xopp"
                         "application-x-xopt:morexournal-xopt")
    string (REPLACE ":" ";" ICON ${ICON})
    list (GET ICON 0 ICON_SVG)
    list (GET ICON 1 ICON_NAME)
    set (ICON_DEPS)
    foreach (SIZE IN LISTS ICON_SIZES)
      set (RESIZED_ICON ${PROJECT_BINARY_DIR}/${ICON_NAME}-icon-${SIZE}.png)
      add_custom_command (
        OUTPUT ${RESIZED_ICON}
        COMMAND rsvg-convert ${PROJECT_SOURCE_DIR}/ui/pixmaps/${ICON_SVG}.svg --width=${SIZE} --height=${SIZE} -o ${RESIZED_ICON}
        DEPENDS ${PROJECT_SOURCE_DIR}/ui/pixmaps/${ICON_SVG}.svg
      )
      list (APPEND ICON_DEPS ${RESIZED_ICON})
    endforeach()
    set (ICO_FILE ${CMAKE_CURRENT_BINARY_DIR}/win32/${ICON_NAME}.ico)
    add_custom_command (
      OUTPUT ${ICO_FILE}
      # The icons are all gray, so ImageMagick warns that the 256 px PNG frame
      # can't keep a grayscale color type. The frame is written as RGBA anyway;
      # -quiet keeps newer ImageMagick releases from failing on that warning.
      COMMAND magick -quiet ${ICON_DEPS} ${ICO_FILE}
      DEPENDS ${ICON_DEPS}
    )
    list (APPEND WIN32_ICONS ${ICO_FILE})
  endforeach()
  unset(ICON)
  unset(ICON_SVG)
  unset(ICON_NAME)
  unset(ICON_SIZES)
  unset(ICON_DEPS)
  unset(RESIZED_ICON)
  unset(ICO_FILE)
  add_custom_target(xournalpp_icon DEPENDS ${WIN32_ICONS})
  unset(WIN32_ICONS)
  add_dependencies(morexournal xournalpp_icon)
  add_dependencies(morexournal-wrapper xournalpp_icon)
  
  # windows specific source files
  target_sources(morexournal PRIVATE exe/win32/console.cpp)
  target_sources(morexournal-wrapper PRIVATE exe/win32/console.cpp)
  if (MSVC)
    target_sources(morexournal PRIVATE exe/win32/gui_main.cpp)
    target_sources(morexournal-wrapper PRIVATE exe/win32/gui_main.cpp)
  endif()
  
  # windows specific appinfo
  if(NOT MSVC)
    set(CMAKE_RC_COMPILE_OBJECT "<CMAKE_RC_COMPILER> -O coff -i <SOURCE> -o <OBJECT>")
    set(CMAKE_RC_COMPILER_INIT windres)
  endif()
  enable_language(RC)

  configure_file(exe/win32/xpp.rc.in ${CMAKE_CURRENT_BINARY_DIR}/win32/xpp.rc)
  target_sources(morexournal PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/win32/xpp.rc)
  target_sources(morexournal-wrapper PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/win32/xpp.rc)
endif ()
# Until here
################################

install(TARGETS morexournal-wrapper
        RUNTIME DESTINATION bin
        COMPONENT morexournal-wrapper
        )
install(TARGETS morexournal
        RUNTIME DESTINATION bin
        COMPONENT morexournal
        )

add_subdirectory(xoj-preview-extractor)
add_subdirectory(mcp-bridge)
